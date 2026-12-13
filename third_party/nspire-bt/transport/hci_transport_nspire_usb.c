/* nspire-bt: BTstack's H2 USB transport on the TI-Nspire (see the header).
 * Runs on the main loop only. */
#include "hci_transport_nspire_usb.h"
#include "nspire_usb_hci.h"

#include <string.h>

#include "btstack_config.h"
#include "btstack_debug.h"
#include "btstack_defines.h"
#include "btstack_run_loop.h"
#include "btstack_util.h"
#include "hci.h"

#ifndef HCI_INCOMING_PRE_BUFFER_SIZE
#define HCI_INCOMING_PRE_BUFFER_SIZE 0
#endif

/* Packets handed to BTstack per run loop pass, at most (a poll stays short
 * even after a long absence; the rest comes next pass). */
#define DELIVER_MAX 24

static void (*packet_handler)(uint8_t packet_type, uint8_t *packet, uint16_t size);
static btstack_data_source_t ds;
static uint32_t bound;
static unsigned sent_pending;
static uint8_t usb_info_pending;
static uint32_t delivered, oversized;
/* (r19-lat) the packet being handed to BTstack now (hci_transport_nspire_usb_rx_now) */
static const uint8_t *now_pkt;
static unsigned now_len;
static uint8_t now_type;
/* commands: the gate (closed: none goes out), this poll's budget, a
 * refusal by the budget to make up for, a failed command's Command Status */
static unsigned cmd_budget = ~0u;
static uint8_t cmd_gate, cmd_kick, cs_pending;
static uint8_t cs_event[6];
static uint32_t fail_run;
static int fail_last;
/* BTstack may write in front of an incoming packet (its pre-buffer) */
static uint8_t rx[HCI_INCOMING_PRE_BUFFER_SIZE + HCI_INCOMING_PACKET_BUFFER_SIZE] __attribute__((aligned(4)));

/* The interrupt and bulk endpoints have independent schedules. The UB500
 * can send the first ACL fragments on bulk before Connection Complete has
 * finished on interrupt. Keep those fragments briefly. Established handles
 * and events continue through the normal receive queue while we wait. */
#define EARLY_ACL_LIMIT 4
#define EARLY_ACL_MS 100u
static struct {
    uint32_t at;
    uint16_t handle, size;
    uint8_t data[HCI_ACL_BUFFER_SIZE];
} early_acl[EARLY_ACL_LIMIT];
static unsigned early_count;
static uint32_t early_recovered, early_discarded;
/* Bulk from a disconnected peer can also arrive late. During this window
 * treat unregistered packets on its handle as stale, even if the controller
 * is about to reuse the number. Once the new link is up it runs normally. */
static struct { uint32_t at; uint16_t handle; } closed_acl[MAX_NR_HCI_CONNECTIONS];
static unsigned next_closed;

static void remove_early(unsigned i)
{
    early_count--;
    memmove(early_acl + i, early_acl + i + 1, (early_count - i) * sizeof early_acl[0]);
}

static void discard_early(void)
{
    early_discarded += early_count;
    early_count = 0;
}

/* Copy into rx so BTstack has its normal aligned, writable pre-buffer.
 * Preserve fragment order per handle, including when two links are opening. */
static int next_early(uint8_t *pkt)
{
    unsigned i = 0;
    uint32_t now = btstack_run_loop_get_time_ms();
    while (i < early_count) {
        if (now - early_acl[i].at >= EARLY_ACL_MS) {
            early_discarded++;
            remove_early(i);
        } else if (hci_connection_for_handle(early_acl[i].handle)) {
            int size = early_acl[i].size;
            memcpy(pkt, early_acl[i].data, size);
            remove_early(i);
            early_recovered++;
            return size;
        } else {
            i++;
        }
    }
    return 0;
}

static void acl_closed(uint16_t handle)
{
    unsigned i = 0;
    while (i < early_count) {
        if (early_acl[i].handle == handle) {
            early_discarded++;
            remove_early(i);
        } else {
            i++;
        }
    }
    for (i = 0; i < MAX_NR_HCI_CONNECTIONS; i++)
        if (closed_acl[i].handle == handle)
            break;
    if (i == MAX_NR_HCI_CONNECTIONS) {
        i = next_closed;
        next_closed = (next_closed + 1) % MAX_NR_HCI_CONNECTIONS;
    }
    closed_acl[i].handle = handle;
    closed_acl[i].at = btstack_run_loop_get_time_ms();
}

static int defer_acl(const uint8_t *pkt, unsigned size)
{
    uint16_t handle = little_endian_read_16(pkt, 0) & 0x0fff;
    unsigned i;
    uint32_t now;
    if (cmd_gate || hci_get_state() != HCI_STATE_WORKING || hci_connection_for_handle(handle))
        return 0;
    now = btstack_run_loop_get_time_ms();
    for (i = 0; i < MAX_NR_HCI_CONNECTIONS; i++)
        if (closed_acl[i].handle == handle && now - closed_acl[i].at < EARLY_ACL_MS) {
            early_discarded++;
            return 1;
        }
    if (early_count == EARLY_ACL_LIMIT || size > sizeof early_acl[0].data) {
        early_discarded++;
        return 1;
    }
    early_acl[early_count].at = now;
    early_acl[early_count].handle = handle;
    early_acl[early_count].size = (uint16_t) size;
    memcpy(early_acl[early_count].data, pkt, size);
    early_count++;
    return 1;
}

static void dummy_handler(uint8_t packet_type, uint8_t *packet, uint16_t size)
{
    UNUSED(packet_type);
    UNUSED(packet);
    UNUSED(size);
}

static void emit_usb_info(void)
{
    const struct nusb_hci_info *i = nusb_hci_info();
    uint8_t ev[9];
    ev[0] = HCI_EVENT_TRANSPORT_USB_INFO;
    ev[1] = 7;
    little_endian_store_16(ev, 2, i->vid);
    little_endian_store_16(ev, 4, i->pid);
    ev[6] = 0;                      /* bus */
    ev[7] = 1;                      /* path: the hub port */
    ev[8] = i->port;
    packet_handler(HCI_EVENT_PACKET, ev, sizeof ev);
}

static void ds_process(btstack_data_source_t *s, btstack_data_source_callback_type_t type)
{
    unsigned n;
    UNUSED(s);
    UNUSED(type);
    if (!bound)
        return;
    if (usb_info_pending) {
        usb_info_pending = 0;
        emit_usb_info();
    }
    if (cs_pending && bound) {
        /* a command whose request failed: hci.c took its credit when it
         * sent it and no event of the controller's will give it back */
        cs_pending = 0;
        packet_handler(HCI_EVENT_PACKET, cs_event, sizeof cs_event);
    }
    if (cmd_kick && cmd_budget && !sent_pending && bound) {
        /* the last poll's budget held a command back: hci.c runs again */
        cmd_kick = 0;
        sent_pending = 1;
    }
    while (sent_pending && bound) {
        static const uint8_t sent[] = { HCI_EVENT_TRANSPORT_PACKET_SENT, 0 };
        sent_pending--;
        packet_handler(HCI_EVENT_PACKET, (uint8_t *) sent, sizeof sent);
    }
    for (n = 0; n < DELIVER_MAX && bound && bound == nusb_hci_generation(); n++) {
        uint8_t *pkt = rx + HCI_INCOMING_PRE_BUFFER_SIZE, t = NUSB_ACL;
        int len = early_count ? next_early(pkt) : 0;
        if (!len)
            len = nusb_hci_next(bound, &t, pkt, HCI_INCOMING_PACKET_BUFFER_SIZE);
        if (len == 0)
            break;
        if (len < 0) {
            oversized++;
            log_error("nspire usb: a received packet longer than %u bytes dropped",
                      (unsigned) HCI_INCOMING_PACKET_BUFFER_SIZE);
            continue;
        }
        if (t == NUSB_ACL && defer_acl(pkt, (unsigned) len))
            continue;
        if (t == NUSB_EVT && len >= 6 && pkt[0] == HCI_EVENT_DISCONNECTION_COMPLETE && !pkt[2])
            acl_closed(little_endian_read_16(pkt, 3));
        delivered++;
        now_pkt = pkt;
        now_len = (unsigned) len;
        now_type = t == NUSB_EVT ? HCI_EVENT_PACKET : HCI_ACL_DATA_PACKET;
        packet_handler(now_type, pkt, (uint16_t) len);
        now_pkt = NULL;
    }
}

static void t_init(const void *config)
{
    UNUSED(config);
}

static int t_open(void)
{
    uint32_t gen = nusb_hci_generation();
    if (!gen || !nusb_hci_ready()) {
        log_error("nspire usb: open: no dongle ready");
        return -1;
    }
    bound = gen;
    discard_early();
    next_closed = 0;
    memset(closed_acl, 0xff, sizeof closed_acl);
    sent_pending = 0;
    cs_pending = cmd_kick = 0;
    fail_run = 0;
    fail_last = 0;
    nusb_hci_flush_rx();            /* what came before the reset is nobody's, */
    nusb_hci_flush_out();           /* nor what the last session left to send */
    usb_info_pending = 1;
    btstack_run_loop_set_data_source_handler(&ds, &ds_process);
    btstack_run_loop_enable_data_source_callbacks(&ds, DATA_SOURCE_CALLBACK_POLL);
    btstack_run_loop_add_data_source(&ds);
    return 0;
}

static int t_close(void)
{
    if (bound)
        btstack_run_loop_remove_data_source(&ds);
    bound = 0;
    discard_early();
    sent_pending = 0;
    usb_info_pending = 0;
    return 0;
}

static void t_register_packet_handler(void (*handler)(uint8_t packet_type, uint8_t *packet, uint16_t size))
{
    packet_handler = handler ? handler : dummy_handler;
}

static int t_can_send_packet_now(uint8_t packet_type)
{
    if (!bound || bound != nusb_hci_generation())
        return 0;
    switch (packet_type) {
    case HCI_COMMAND_DATA_PACKET:
        if (cmd_gate || cs_pending)
            return 0;
        if (!cmd_budget) {
            cmd_kick = 1;           /* the next poll's pass makes up for it */
            return 0;
        }
        return nusb_hci_ready();
    case HCI_ACL_DATA_PACKET:
        /* the gate closed (a give-up, the watchdog, the stop): no ACL either
         * (a pad's output would go to a dead OUT and be the restart's) */
        if (cmd_gate)
            return 0;
        /* room for the largest packet BTstack may hand over (the controller's
         * ACL length caps what it sends; the config's buffer may be larger) */
        return nusb_hci_acl_room(bound, HCI_ACL_BUFFER_SIZE < NUSB_ACL_MAX ? HCI_ACL_BUFFER_SIZE : NUSB_ACL_MAX);
    default:
        return 0;                   /* no SCO: interface 1 is never opened */
    }
}

static int t_send_packet(uint8_t packet_type, uint8_t *packet, int size)
{
    int r;
    if (!bound || size <= 0)
        return -1;
    switch (packet_type) {
    case HCI_COMMAND_DATA_PACKET:
        if (cmd_gate)
            return -1;
        r = nusb_hci_send_cmd(bound, packet, (unsigned) size);
        if (cmd_budget && cmd_budget != ~0u)
            cmd_budget--;
        if (!r) {
            fail_run = 0;
        } else if (r <= -3 && size >= 2) {
            /* the request failed: a Command Status with an error gives
             * hci.c its command credit back (else BTstack would wait for
             * an event that never comes, for good) */
            fail_run++;
            fail_last = r;
            cs_event[0] = HCI_EVENT_COMMAND_STATUS;
            cs_event[1] = 4;
            cs_event[2] = ERROR_CODE_HARDWARE_FAILURE;
            cs_event[3] = 1;
            cs_event[4] = packet[0];
            cs_event[5] = packet[1];
            cs_pending = 1;
            btstack_run_loop_poll_data_sources_from_irq();
        }
        break;
    case HCI_ACL_DATA_PACKET:
        r = cmd_gate ? -1 : nusb_hci_send_acl(bound, packet, (unsigned) size);
        break;
    default:
        r = -1;
        break;
    }
    if (r)
        return -1;
    sent_pending++;
    btstack_run_loop_poll_data_sources_from_irq();
    return 0;
}

static const hci_transport_t transport = {
    "H2_NSPIRE_USB",
    &t_init,
    &t_open,
    &t_close,
    &t_register_packet_handler,
    &t_can_send_packet_now,
    &t_send_packet,
    NULL,                           /* set_baudrate */
    NULL,                           /* reset_link */
    NULL,                           /* set_sco_config */
};

const hci_transport_t *hci_transport_nspire_usb_instance(void)
{
    if (!packet_handler)
        packet_handler = dummy_handler;
    return &transport;
}

uint32_t hci_transport_nspire_usb_bound(void) { return bound; }
void hci_transport_nspire_usb_gate(int closed)
{
    cmd_gate = (uint8_t) !!closed;
    if (closed)
        discard_early();
}
void hci_transport_nspire_usb_budget(unsigned n) { cmd_budget = n; }
uint32_t hci_transport_nspire_usb_fail_run(int *last)
{
    if (last)
        *last = fail_last;
    return fail_run;
}
uint32_t hci_transport_nspire_usb_delivered(void) { return delivered; }
uint32_t hci_transport_nspire_usb_oversized(void) { return oversized; }
void hci_transport_nspire_usb_early_counts(uint32_t *recovered, uint32_t *discarded)
{
    *recovered = early_recovered;
    *discarded = early_discarded;
}
const uint8_t *hci_transport_nspire_usb_rx_now(unsigned *len, uint8_t *type)
{
    if (now_pkt) {
        *len = now_len;
        *type = now_type;
    }
    return now_pkt;
}
