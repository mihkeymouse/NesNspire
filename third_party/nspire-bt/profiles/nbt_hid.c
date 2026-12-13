/* nspire-bt profiles: pads on BTstack. Classic HID through hid_host.c (the
 * pad's report descriptor from SDP), BLE pads through HID over GATT
 * (hids_host.c, the Report Map). Each connection owns a struct nbt_pad
 * (nbt_pad.c: decoding and set-up, pure) and, once it is a pad, one of the
 * NSPIRE_BT_PADS player slots gpSP reads as struct usbpad_state.
 *
 * hid_host.c facts this file works around (BTstack 1.8.3):
 *   - hid_host_send_report() keeps a pointer to the report until the
 *     interrupt channel can send: each connection has its own output
 *     buffer, rewritten only by the next output (latest wins).
 *   - one operation at a time per connection: a send_report while a
 *     GET_REPORT waits for its answer overwrites the state and the answer
 *     is lost. GET_REPORT is serialised here (ctl_busy, cleared by the
 *     answer or after 1.5 s) and no output goes while it waits.
 *   - an incoming connection sends SET_PROTOCOL after the descriptor
 *     (:695-701); a GET_REPORT before its answer takes the handshake as its
 *     own answer, and an output waiting then is dropped (:837-840): the
 *     pad's set-up waits for HID_SUBEVENT_SET_PROTOCOL_RESPONSE (1 s at
 *     most).
 *   - its SDP query registration is one static item (:966-970,
 *     1202-1224): a 2nd connection that needs SDP while it is queued is
 *     never served, its slot would wait forever and that pad's reconnects
 *     be declined (:886-889). So nothing waits for ever here: not a pad
 *     8 s after it began, a connection is dropped (CONNECT_FAILED); asked
 *     to leave and not closed in 3 s, it is freed; a connection hid_host
 *     opens that this file no longer knows is closed.
 *   - descriptor storage is one shared buffer, descriptors back to back.
 * Incoming connections (a paired pad turned on) are accepted in report mode
 * while a player slot is free; a third pad is turned away (PAD_REFUSED).
 *
 * hids_host.c (LE): reports come as HCI_EVENT_GATTSERVICE_META packets,
 * the report id already in front of the value (:672-699, report_len =
 * value + 1): passed on as they are for a Report Map with report ids, from
 * the value for one without. */
#include <stdio.h>
#include <string.h>
#include "btstack.h"
#include "nbt_internal.h"

#define NCONN 3                     /* = MAX_NR_HID_HOST_CONNECTIONS */
#define CTL_TIMEOUT_MS 1500
#define LE_CONNECT_TIMEOUT_MS 20000 /* an LE connect the pad never answers */
#define READY_MS 8000               /* begun but not a pad yet: dropped. (2026-12-02) Our own connect's runs from
                                       its link up (nbt_hid_link_up), no longer from its page: the Switch Pro's page
                                       took 5.74 s on Nov 24 (CX II, 246.224 -> 251.965), leaving its SDP, pairing
                                       and channels (2.4 s in r16) 2.3 s; that try never became a pad. Still under
                                       BTstack's own 10 s for an SDP that never answers. */
#define READY_PAGE_MS 10000         /* (2026-12-02) our own connect before its link: the page timeout (2026-12-05:
                                       NBT_PAGE_TIMEOUT, 7.68 s; was 20 s beside BTstack's 15.36) ends a page with
                                       no answer first; this only for one that never ends (the DualSense's on Dec 5,
                                       a wedged dongle: 20 s of nothing, then the watchdog) */
/* Let SMP report its own 30 s timeout. HID discovery then gets a separate
 * budget: each GATT procedure has its own timeout, and a responsive Ultimate
 * 2 Wireless can space successive replies 900 ms apart (15 ms, latency 59).
 * Keep an outer bound if a library callback never arrives. */
#define LE_SECURITY_MS 35000
#define LE_HIDS_MS 90000
#define LEAVE_MS 3000               /* asked to leave, never closed: freed */
#define STOP_LEAVE_MS 10000         /* a stopped one hid_host still holds (its SDP query queued behind
                                       another's: nbt_core.c's stop cancels its page when it comes) */
#define HOLD_MS 1000                /* incoming: hid_host's SET_PROTOCOL answered */
/* A pad that streams (its full reports: Switch Pro 0x30 ~60/s, DualSense
 * 0x31 ~250/s, DS4 0x11 ~125/s) and sends nothing this long is lost: its
 * slot freed (PAD_DISCONNECTED), its link dropped. Its buttons were let go
 * at NBT_STALE_MS; the link's supervision (2 s) would have ended it if the
 * dongle still answered (the port's watchdog sees to a dongle that does
 * not). It connects again by itself when it is back. */
#define LOST_MS 4000
#define LOST_TICKS 20               /* ... and as many polls with nothing (a long gap of MAIN's, then one
                                       poll before its reports are in, is not silence) */
#define RATE_LOG_MS 10000           /* a pad's report rate in the log (2026-12-11: 10 s, was 60: a hardware run's
                                       rates with one pad and with two, told apart) */
/* (2026-12-11) A Classic pad's poll interval. The dongle (central of every pad link) polls each pad, which may
 * send only when polled, at its own pace: the Realtek's ~25 ms (Core's default Tpoll, 40 slots) is the 36
 * reports a second the DualSense sent alone (Nov 24) and 21 beside the Switch Pro (Dec 11), not its ~250.
 * HCI QoS Setup asks for a latency the controller polls within (Tpoll <= latency); its answer, the latency
 * granted, goes to the log. Guaranteed service; best effort if that is refused. */
#define QOS_LATENCY_US 7500u        /* 12 slots: ~133 polls a second, the LE pads' 7.5 ms. (Not 3.75: a DualSense
                                       report is a 3-slot packet after a 1-slot poll, 2.5 ms of air a poll; two
                                       pads at 3.75 ms would leave the headphones none) */

enum { C_FREE, C_CONNECTING, C_SECURING, C_OPEN, C_LIVE, C_LEAVING };

struct conn {
    uint8_t  phase, le, addr_type, outgoing;
    uint8_t  stopped;               /* given up on before it was a pad (a stop, the watchdog): its links
                                       are let go under hid_host (nbt_stop_links); freed when it lets go */
    uint8_t  addr[6];
    uint16_t cid;                   /* hid_cid, or hids_cid (LE) */
    uint16_t con_handle;
    int8_t   slot;                  /* player slot, -1 none */
    uint8_t  ctl_busy, hold;
    uint8_t  bonded_now;            /* LE: paired in this connection (its first reports go to the log) */
    uint8_t  probing, probe_found;  /* LE: a device not known to be a pad: its HID service looked for first */
    uint8_t  secured_early, early_paired;   /* (its own pairing done while it was looked at) */
    uint8_t  lost_while_reencrypting;
    uint8_t  repairing;             /* LE: its stored key refused by the pad (it has none for us): paired again */
    uint8_t  linked;                /* Classic, our own connect: its link is up (READY_MS from then) */
    uint8_t  le_refusals;           /* LE: our connects the dongle refused 0x0C (one of its own ran): retried */
    uint8_t  log_reports;           /* reports still to log, hex (a newly bonded LE pad's first 6) */
    uint8_t  qos;                   /* Classic: 0 QoS Setup to send, 1 guaranteed sent, 2 best effort sent,
                                       3 done (answered or given up), 4 best effort to send */
    uint8_t  snf;                   /* (2026-12-12) Classic, the pad's own sniff: 0 none, 1 link policy to write,
                                       2 exit to send, 3 exit sent, 4 active again, 5 given up */
    uint32_t snf_at;                /* when it went active again (a drop soon after: its sniff kept) */
    uint32_t ctl_at, started_at, phase_at, rate_at, rate_reports;
    uint32_t quiet_seen;            /* pad.reports at the last tick */
    uint16_t quiet_ticks;           /* ticks since a report */
    uint8_t  out[80];               /* output report: [id, data...]; hid_host keeps a pointer */
    char     name[32];
    struct nbt_pad pad;
    struct nbt_publish_held held;
    /* (r19-lat) where its input reports come, learnt from the packet that
     * brought one through a poll (nspire_bt_poll_input): the HID interrupt
     * channel's cid (Classic), the handles that notify and their report ids (LE) */
    uint16_t in_cid;
    uint16_t in_att[4];
    uint8_t  in_id[4];
};

static struct conn conns[NCONN];
static struct usbpad_state states[NSPIRE_BT_PADS];
static int8_t slot_conn[NSPIRE_BT_PADS] = { -1, -1 };
static struct usbpad_config cfg = { 1, 50, 35 };
/* (descriptors back to back, for every connection: DS4 ~360 bytes over
 * Bluetooth, DualSense ~280, Switch Pro 170, Xbox's Report Map ~300) */
static uint8_t hid_desc_storage[2048];
#ifdef NBT_LE_CONNECT
static uint8_t hids_desc_storage[1536];
static void hids_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size);
static void le_probe_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size);
struct conn;
static void le_not_pad(struct conn *c, const char *why);
#endif
static uint32_t n_refused, n_not_pad, n_out_busy, n_ctl_timeouts, n_watchdog, n_lost;

static const char *who(const struct conn *c)
{
    return bd_addr_to_str(c->addr);
}

static struct conn *by_cid(uint16_t cid, int le)
{
    unsigned i;
    for (i = 0; i < NCONN; i++)
        if (conns[i].phase != C_FREE && conns[i].le == le && conns[i].cid == cid)
            return &conns[i];
    return NULL;
}

static struct conn *by_addr(const uint8_t *addr)
{
    unsigned i;
    for (i = 0; i < NCONN; i++)
        if (conns[i].phase != C_FREE && memcmp(conns[i].addr, addr, 6) == 0)
            return &conns[i];
    return NULL;
}

static struct conn *by_handle(uint16_t h)
{
    unsigned i;
    for (i = 0; i < NCONN; i++)
        if (conns[i].phase != C_FREE && conns[i].con_handle == h)
            return &conns[i];
    return NULL;
}

static void set_phase(struct conn *c, int phase)
{
    c->phase = (uint8_t) phase;
    c->phase_at = nbt_now();
}

#define SNIFF_AFTER_MS   1500u
#define SNIFF_REPORTS    20u
#define SNIFF_DROP_MS    5000u
#define SNIFF_KEPT       4
static uint8_t sniff_kept[SNIFF_KEPT][6];
static unsigned n_sniff_kept;

static int sniff_is_kept(const uint8_t *addr)
{
    unsigned i;
    for (i = 0; i < n_sniff_kept && i < SNIFF_KEPT; i++)
        if (!memcmp(sniff_kept[i], addr, 6))
            return 1;
    return 0;
}

static struct conn *alloc_conn(const uint8_t *addr, int le)
{
    unsigned i;
    for (i = 0; i < NCONN; i++)
        if (conns[i].phase == C_FREE) {
            struct conn *c = &conns[i];
            memset(c, 0, sizeof *c);
            memcpy(c->addr, addr, 6);
            c->le = (uint8_t) le;
            c->slot = -1;
            c->con_handle = HCI_CON_HANDLE_INVALID;
            c->started_at = nbt_now();
            snprintf(c->name, sizeof c->name, "%s", nbt_name_for(addr));
            return c;
        }
    return NULL;
}

/* (2026-12-02) The ACL of our own Classic connect is up: its READY_MS runs from here (the page is behind it). */
void nbt_hid_link_up(const uint8_t *addr)
{
    unsigned i;
    for (i = 0; i < NCONN; i++) {
        struct conn *c = &conns[i];
        if (c->phase != C_FREE && !c->le && c->outgoing && !c->linked && !memcmp(c->addr, addr, 6) && c->slot < 0) {
            c->linked = 1;
            c->started_at = nbt_now();
        }
    }
}

static int free_slot(void)
{
    int i;
    for (i = 0; i < NSPIRE_BT_PADS; i++)
        if (slot_conn[i] < 0)
            return i;
    return -1;
}

static int live_count(void)
{
    int i, n = 0;
    for (i = 0; i < NSPIRE_BT_PADS; i++)
        n += slot_conn[i] >= 0;
    return n;
}

/* The pad is gone for gpSP: its slot empties (buttons released at once). */
static void unslot(struct conn *c)
{
    if (c->slot >= 0) {
        int s = c->slot;
        memset(&states[s], 0, sizeof states[s]);
        slot_conn[s] = -1;
        nbt_post(NSPIRE_BT_EV_PAD_DISCONNECTED, s, c->pad.kind, NSPIRE_BT_DEV_PAD, c->addr, c->name, 0);
        NBT_LOG("P%d %s: disconnected after %lu reports", s + 1, who(c), (unsigned long) c->pad.reports);
    }
    c->slot = -1;
}

/* The connection is gone. */
static void release(struct conn *c)
{
    if (c->snf == 4 && nbt_now() - c->snf_at < SNIFF_DROP_MS && !sniff_is_kept(c->addr)) {
        NBT_LOG("HID %s: gone %lu ms after leaving its sniff: its sniff kept from now on", who(c),
                (unsigned long) (nbt_now() - c->snf_at));
        memcpy(sniff_kept[n_sniff_kept % SNIFF_KEPT], c->addr, 6);
        n_sniff_kept++;
    }
    unslot(c);
    c->phase = C_FREE;
}

static void drop(struct conn *c)
{
    if (c->le) {
#ifdef NBT_LE_CONNECT
        if (c->cid)
            hids_host_disconnect(c->cid);
        if (c->con_handle != HCI_CON_HANDLE_INVALID)
            gap_disconnect(c->con_handle);
        else if (c->phase == C_CONNECTING)
            nbt_gap_connect_cancel_le();
#endif
    } else if (c->phase >= C_OPEN) {
        hid_host_disconnect(c->cid);        /* (its channels are open: they close) */
    } else {
        /* Not open yet: hid_host may still be at its SDP query (where its
         * disconnect does nothing: hid_host.c:1291-1310, the r19 log's
         * "never got ready", the connection left to decline the pad's own
         * call later) or opening a channel over a page. The link goes
         * under it (a page cancelled, an ACL dropped): its query or channel
         * fails, hid_host lets go, the OPENED failure frees this. */
        c->stopped = 1;
        nbt_stop_links(c->addr, 1);
    }
    unslot(c);
    set_phase(c, C_LEAVING);
}

/* ---- the pad's I/O ------------------------------------------------------------ */

static int io_output(void *ctx, const uint8_t *r, unsigned len)
{
    struct conn *c = ctx;
    if (c->le || c->ctl_busy || len < 1 || len > sizeof c->out) {
        n_out_busy++;
        return -1;
    }
    memcpy(c->out, r, len);
    if (hid_host_send_report(c->cid, c->out[0], c->out + 1, (uint16_t) (len - 1)) != ERROR_CODE_SUCCESS) {
        n_out_busy++;
        return -1;
    }
    return 0;
}

static int io_feature(void *ctx, uint8_t id)
{
    struct conn *c = ctx;
    if (c->le || c->ctl_busy)
        return -1;
    if (hid_host_send_get_report(c->cid, HID_REPORT_TYPE_FEATURE, id) != ERROR_CODE_SUCCESS)
        return -1;
    c->ctl_busy = 1;
    c->ctl_at = nbt_now();
    return 0;
}

/* ---- a connection becomes a pad ------------------------------------------------- */

static void publish(struct conn *c)
{
    struct usbpad_state *s;
    if (c->slot < 0)
        return;
    s = &states[c->slot];
    nbt_publish(&c->pad.in, &cfg, &c->held, s);
    s->connected = 1;
    s->kind = c->pad.kind;
    s->vid = c->pad.vid;
    s->pid = c->pad.pid;
    s->reports = c->pad.reports;
}

static void go_live(struct conn *c, const uint8_t *desc, unsigned len)
{
    uint8_t edge;
    int proto = nbt_pad_detect(0, 0, desc, len, c->name, &edge), slot;

    if (nbt_pad_init(&c->pad, proto, edge, 0, 0, desc, len, c->name) < 0) {
        /* a HID device, but no gamepad in its report descriptor */
        n_not_pad++;
        NBT_LOG("HID %s: no gamepad in its %u B descriptor", who(c), len);
        nbt_post(NSPIRE_BT_EV_NOT_SUPPORTED, -1, 0, NSPIRE_BT_DEV_OTHER, c->addr, c->name, 0);
        drop(c);
        return;
    }
    if ((slot = free_slot()) < 0) {
        n_refused++;
        NBT_LOG("HID %s: 2 pads already, refused", who(c));
        nbt_post(NSPIRE_BT_EV_PAD_REFUSED, -1, c->pad.kind, NSPIRE_BT_DEV_PAD, c->addr, c->name, 0);
        drop(c);
        return;
    }
    nbt_att_stage(c->addr, NBT_AS_PAD);
    c->slot = (int8_t) slot;
    slot_conn[slot] = (int8_t) (c - conns);
    c->pad.player = (uint8_t) (slot + 1);
    set_phase(c, C_LIVE);
    c->rate_at = c->phase_at;
    memset(&c->held, 0, sizeof c->held);
    publish(c);
    NBT_LOG("P%d %s: %s, %s, desc %u B, \"%s\"", slot + 1, who(c), nspire_bt_kind_name(c->pad.kind),
            c->le ? "LE" : "BR", len, c->name);
    if (c->le && desc && len) {
        /* (the Report Map as this pad sent it: its CRC says at once whether it is the one the tables assume.
         * r19-le: an Xbox pad's View is button 11 and its Xbox button 13 in the BLE map of firmware 5.x
         * (public dumps of the 1914 pad, 283 bytes); AC Back and AC Home are the Classic firmware 4.x
         * layout's. The table maps both.) */
        NBT_LOG("P%d LE map %u B crc %08lX%s", slot + 1, len, (unsigned long) ~nbt_crc32(~0u, desc, len),
                c->pad.kind != USBPAD_KIND_GIP ? "" :
                nbt_hid_layout_has(&c->pad.hid, 0x0C, 0x224) ? ", Xbox map: View as AC Back" :
                ", Xbox map: View as button 11");
        c->log_reports = c->bonded_now ? 6 : 0;
        /* (2026-12-04, later) the owner: "8bitdo got way too much latency, reduce all latency". A pad now: its
         * link every 7.5 ms, nothing skipped, 3 s to time out (the 8BitDo Ultimate 2 Wireless asks for 15 ms and
         * 59 events skipped). Asked once; a pad that refuses keeps its own (nbt_core logs either). Not beside
         * headphones streaming (their packets want the air time). */
        if (c->con_handle != HCI_CON_HANDLE_INVALID && !nbt_a2dp_streaming()) {
            int r = gap_update_connection_parameters(c->con_handle, 6, 6, 0, 300);
            NBT_LOG("P%d LE: asked for 7.5 ms, none skipped%s", slot + 1, r ? " (refused by BTstack)" : "");
        }
    }
#ifdef NBT_CAPTURE
    /* (the PC harness's capture, pc/le_capture.sh: the whole descriptor in hex, and the first 120 reports) */
    if (desc && len) {
        char hex[3 * 32 + 1];
        unsigned off, i;
        for (off = 0; off < len; off += 32) {
            for (i = 0; i < 32 && off + i < len; i++)
                snprintf(hex + 3 * i, 4, " %02X", desc[off + i]);
            hex[3 * i] = 0;
            NBT_LOG("P%d desc %03u:%s", slot + 1, off, hex);
        }
    }
    c->log_reports = 120;
#endif
    nbt_record_pad(c->addr, c->pad.kind, c->name, c->le, c->addr_type);
    nbt_post(NSPIRE_BT_EV_PAD_CONNECTED, slot, c->pad.kind, NSPIRE_BT_DEV_PAD, c->addr,
             c->name[0] ? c->name : nspire_bt_kind_name(c->pad.kind), 0);
    if (!c->name[0] && !c->le)
        nbt_pad_request_name(c->addr);
}

/* (r19-lat) the packet that brought this report (bt_port_rx_now): a single
 * packet's whole L2CAP PDU on this link; its channel (Classic), its handle
 * and the report id hids_host gave it (LE) kept for nspire_bt_poll_input */
static const uint8_t *pdu_of(const struct conn *c, unsigned *cid, unsigned *len)
{
    unsigned n, l2;
    uint8_t type = 0;
    const uint8_t *p = bt_port_rx_now(&n, &type);
    uint16_t h;
    if (!p || type != HCI_ACL_DATA_PACKET || n < 9)
        return NULL;
    h = little_endian_read_16(p, 0);
    l2 = little_endian_read_16(p, 4);
    if ((h & 0x0FFF) != c->con_handle || (h >> 12 & 3) != 2 || l2 + 8u > n || l2 < 2)
        return NULL;
    *cid = little_endian_read_16(p, 6);
    *len = l2;
    return p + 8;
}

static void learn(struct conn *c, uint8_t id)
{
    unsigned cid, len, k, att;
    const uint8_t *d = pdu_of(c, &cid, &len);
    if (!d)
        return;
    if (!c->le) {
        if (d[0] == 0xA1)                   /* DATA | Input */
            c->in_cid = (uint16_t) cid;
        return;
    }
    if (cid != 4 || len < 4 || d[0] != 0x1B)   /* ATT, Handle Value Notification */
        return;
    att = little_endian_read_16(d, 1);
    for (k = 0; k < 4 && c->in_att[k] && c->in_att[k] != att; k++)
        ;
    if (k == 4)
        k = 3;                              /* (a fifth input report: the last place's) */
    c->in_att[k] = (uint16_t) att;
    c->in_id[k] = id;
}

static void input(struct conn *c, const uint8_t *r, unsigned len)
{
    if (c->phase != C_LIVE)
        return;
    if (c->log_reports) {                   /* a newly bonded LE pad's first reports, as they came */
        char hex[3 * 24 + 1];
        unsigned i, n = len < 24 ? len : 24;
        for (i = 0; i < n; i++)
            snprintf(hex + 3 * i, 4, " %02X", r[i]);
        hex[3 * n] = 0;
        NBT_LOG("P%d report %u B:%s", c->slot + 1, len, hex);
        c->log_reports--;
    }
    if (nbt_pad_input(&c->pad, r, len, nbt_now()))
        publish(c);
}

/* ---- Classic: hid_host events ---------------------------------------------------- */

static void hid_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    struct conn *c;
    bd_addr_t addr;
    uint16_t cid;
    uint8_t st;
    (void) channel; (void) size;

    if (packet_type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_HID_META)
        return;
    switch (hci_event_hid_meta_get_subevent_code(packet)) {
    case HID_SUBEVENT_INCOMING_CONNECTION:
        cid = hid_subevent_incoming_connection_get_hid_cid(packet);
        hid_subevent_incoming_connection_get_address(packet, addr);
        if ((c = by_addr(addr)) != NULL && c->phase == C_LEAVING)
            c->phase = C_FREE;              /* (hid_host has let it go: it offers a new one) */
        if (live_count() >= NSPIRE_BT_PADS || by_addr(addr) || (c = alloc_conn(addr, 0)) == NULL) {
            n_refused++;
            hid_host_decline_connection(cid);
            NBT_LOG("HID %s: incoming, declined", bd_addr_to_str(addr));
            nbt_post(NSPIRE_BT_EV_PAD_REFUSED, -1, 0, NSPIRE_BT_DEV_PAD, addr, nbt_name_for(addr), 0);
            break;
        }
        c->cid = cid;
        c->hold = 1;                        /* hid_host sends SET_PROTOCOL first */
        set_phase(c, C_CONNECTING);
        hid_host_accept_connection(cid, HID_PROTOCOL_MODE_REPORT);
        NBT_LOG("HID %s: incoming, accepted", who(c));
        break;
    case HID_SUBEVENT_CONNECTION_OPENED:
        cid = hid_subevent_connection_opened_get_hid_cid(packet);
        st = hid_subevent_connection_opened_get_status(packet);
        if (!(c = by_cid(cid, 0)) || c->phase == C_LEAVING) {
            if (st == ERROR_CODE_SUCCESS) {     /* given up on here: close it */
                hid_subevent_connection_opened_get_bd_addr(packet, addr);
                NBT_LOG("HID %s: late open, closed", bd_addr_to_str(addr));
                hid_host_disconnect(cid);
            } else if (c) {
                if (c->stopped)                 /* (hid_host has let it go) */
                    NBT_LOG("HID %s: let go (0x%02X)", who(c), st);
                c->phase = C_FREE;
            }
            break;
        }
        if (st != ERROR_CODE_SUCCESS) {
            NBT_LOG("HID %s: channels failed 0x%02X", who(c), st);
            if (c->outgoing)
                nbt_note_connect_failed(c->addr, st);
            c->phase = C_FREE;
            break;
        }
        c->con_handle = hid_subevent_connection_opened_get_con_handle(packet);
        set_phase(c, C_OPEN);
        NBT_LOG("HID %s: channels open, 0x%04X", who(c), c->con_handle);
        break;
    case HID_SUBEVENT_DESCRIPTOR_AVAILABLE:
        cid = hid_subevent_descriptor_available_get_hid_cid(packet);
        if (!(c = by_cid(cid, 0)) || c->phase != C_OPEN)
            break;
        st = hid_subevent_descriptor_available_get_status(packet);
        if (st == ERROR_CODE_SUCCESS) {
            go_live(c, hid_descriptor_storage_get_descriptor_data(cid), hid_descriptor_storage_get_descriptor_len(cid));
        } else {
            NBT_LOG("HID %s: no descriptor 0x%02X", who(c), st);
            go_live(c, NULL, 0);            /* (a known pad goes by its name) */
        }
        break;
    case HID_SUBEVENT_SET_PROTOCOL_RESPONSE:
        if ((c = by_cid(hid_subevent_set_protocol_response_get_hid_cid(packet), 0)) != NULL && c->hold) {
            c->hold = 0;
            NBT_LOG("HID %s: report mode %u", who(c),
                    hid_subevent_set_protocol_response_get_handshake_status(packet));
        }
        break;
    case HID_SUBEVENT_REPORT:
        if ((c = by_cid(hid_subevent_report_get_hid_cid(packet), 0)) != NULL) {
            const uint8_t *r = hid_subevent_report_get_report(packet);
            uint16_t n = hid_subevent_report_get_report_len(packet);
            if (n >= 2 && r[0] == 0xA1) {       /* DATA | Input */
                learn(c, 0);
                input(c, r + 1, n - 1u);
            }
        }
        break;
    case HID_SUBEVENT_GET_REPORT_RESPONSE:
        if ((c = by_cid(hid_subevent_get_report_response_get_hid_cid(packet), 0)) != NULL) {
            c->ctl_busy = 0;
            nbt_pad_feature(&c->pad, hid_subevent_get_report_response_get_handshake_status(packet),
                            hid_subevent_get_report_response_get_report(packet),
                            hid_subevent_get_report_response_get_report_len(packet), nbt_now());
        }
        break;
    case HID_SUBEVENT_SET_REPORT_RESPONSE:
        if ((c = by_cid(hid_subevent_set_report_response_get_hid_cid(packet), 0)) != NULL)
            c->ctl_busy = 0;
        break;
    case HID_SUBEVENT_CONNECTION_CLOSED:
        if ((c = by_cid(hid_subevent_connection_closed_get_hid_cid(packet), 0)) != NULL) {
            NBT_LOG("HID %s: closed", who(c));
            release(c);
        }
        break;
    default:
        break;
    }
}

/* ---- LE: HID over GATT ------------------------------------------------------------ */
#ifdef NBT_LE_CONNECT
int nbt_hid_le_connect(const uint8_t *addr, int addr_type, int probe)
{
    struct conn *c;
    bd_addr_t a;
    unsigned i;
    uint8_t st;
    for (i = 0; i < NCONN; i++)
        if (conns[i].phase == C_CONNECTING && conns[i].le && conns[i].con_handle == HCI_CON_HANDLE_INVALID)
            return NSPIRE_BT_ESTATE;        /* one LE connection attempt at a time */
    if ((c = by_addr(addr)) != NULL)        /* (r19-le: one still leaving is waited for, not taken as done) */
        return c->phase == C_LEAVING ? NSPIRE_BT_ESTATE : 0;
    if (!(c = alloc_conn(addr, 1)))
        return NSPIRE_BT_ENOMEM;
    memcpy(a, addr, 6);
    c->addr_type = (uint8_t) addr_type;
    c->outgoing = 1;
    c->probing = (uint8_t) !!probe;
    nbt_le_direct(addr);                       /* the bonded pads' auto-connect out of the way */
    st = nbt_gap_connect_le(a, addr_type);
    if (st != ERROR_CODE_SUCCESS) {
        NBT_LOG("LE %s: connect refused 0x%02X", who(c), st);
        c->phase = C_FREE;
        nbt_le_direct(NULL);
        return NSPIRE_BT_ESTACK;
    }
    set_phase(c, C_CONNECTING);
    c->le_refusals = 0;
    NBT_LOG(nbt_gap_le_parked() ? "LE %s: connecting once the dongle's last connect has ended" : "LE %s: connecting",
            who(c));
    return 0;
}

/* (2026-12-05) Our LE Create Connection refused 0x0C: the dongle still runs a connect of its own (hci.c has gone
 * idle and dropped ours). That one cancelled, ours again; twice at most. 1: retried. */
#define LE_REFUSALS 2
static int le_refused_retry(struct conn *c, int status)
{
    bd_addr_t a;
    if (status != ERROR_CODE_COMMAND_DISALLOWED || !c->outgoing || c->le_refusals >= LE_REFUSALS)
        return 0;
    c->le_refusals++;
    memcpy(a, c->addr, 6);
    nbt_le_direct(c->addr);
    if (nbt_gap_connect_le_after_refusal(a, c->addr_type) != ERROR_CODE_SUCCESS) {
        nbt_le_direct(NULL);
        return 0;
    }
    c->phase = C_CONNECTING;
    c->con_handle = HCI_CON_HANDLE_INVALID;
    c->started_at = nbt_now();
    NBT_LOG("LE %s: the dongle still had a connect running: it is cancelled, then this one (%u)", who(c),
            (unsigned) c->le_refusals);
    return 1;
}

void nbt_hid_le_connected(const uint8_t *addr, int addr_type, uint16_t handle, int status)
{
    struct conn *c = by_addr(addr);
    if (c && c->phase == C_LEAVING) {       /* given up on while it connected */
        if (!status)
            gap_disconnect(handle);
        c->phase = C_FREE;
        return;
    }
    if (!c) {
        /* a bonded BLE pad back by itself (auto connection) */
        struct nbt_record *r = nbt_record_find(addr);
        if (status || !r || r->type != NSPIRE_BT_DEV_PAD)
            return;
        if (live_count() >= NSPIRE_BT_PADS || !(c = alloc_conn(addr, 1))) {
            NBT_LOG("LE %s: back, no slot", bd_addr_to_str(addr));
            gap_disconnect(handle);
            return;
        }
        c->addr_type = (uint8_t) addr_type;
        NBT_LOG("LE %s: bonded pad back", who(c));
    }
    if (status) {
        if (c->phase == C_CONNECTING && status == ERROR_CODE_COMMAND_DISALLOWED && nbt_gap_le_parked())
            return;                         /* (the refusal of the one before its retry, said again) */
        if (c->phase == C_CONNECTING && le_refused_retry(c, status))
            return;
        if (c->outgoing && !(status == ERROR_CODE_COMMAND_DISALLOWED && nbt_note_le_wedged(c->addr)))
            nbt_note_connect_failed(c->addr, status);
        c->phase = C_FREE;
        return;
    }
    c->con_handle = handle;
    c->started_at = nbt_now();
    set_phase(c, C_SECURING);
    if (!c->probing && live_count() >= NSPIRE_BT_PADS) {
        /* (2026-12-11) both slots filled while it connected: let go now, not after its pairing and services */
        n_refused++;
        NBT_LOG("HID %s: %d pads already, refused at its link", who(c), NSPIRE_BT_PADS);
        nbt_post(NSPIRE_BT_EV_PAD_REFUSED, -1, 0, NSPIRE_BT_DEV_PAD, c->addr, c->name, 0);
        drop(c);
        return;
    }
    if (c->probing) {
        /* (r19-bt: enter tries any device) not paired with before it shows a HID service: a TV, a
         * phone is asked nothing (no pairing request on its screen, no bond kept) */
        NBT_LOG("LE %s: up 0x%04X, its HID service looked for", who(c), handle);
        if (gatt_client_discover_primary_services_by_uuid16(le_probe_handler, handle,
                                                             ORG_BLUETOOTH_SERVICE_HUMAN_INTERFACE_DEVICE)) {
            c->probing = 0;
            le_not_pad(c, "its services can't be read");
        }
        return;
    }
    NBT_LOG("LE %s: up 0x%04X, securing", who(c), handle);
    sm_request_pairing(handle);             /* bonded: re-encrypts with the stored key */
}

static void le_not_pad(struct conn *c, const char *why)
{
    n_not_pad++;
    NBT_LOG("LE %s: %s: not a controller", who(c), why);
    nbt_post(NSPIRE_BT_EV_NOT_SUPPORTED, -1, 0, NSPIRE_BT_DEV_OTHER, c->addr, c->name, 0);
    nbt_le_seen_as(c->addr, NSPIRE_BT_DEV_OTHER);
    drop(c);
}

/* the probe's answer: a HID service (a controller: paired, then used as one) or none (let go) */
static void le_probe_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    struct conn *c;
    (void) packet_type; (void) channel; (void) size;
    switch (hci_event_packet_get_type(packet)) {
    case GATT_EVENT_SERVICE_QUERY_RESULT:
        if ((c = by_handle(gatt_event_service_query_result_get_handle(packet))) != NULL && c->probing)
            c->probe_found = 1;
        break;
    case GATT_EVENT_QUERY_COMPLETE:
        c = by_handle(gatt_event_query_complete_get_handle(packet));
        if (!c || !c->probing || c->phase != C_SECURING)
            break;                          /* (its link gone: nothing more asked of gatt_client) */
        c->probing = 0;
        if (!c->probe_found || gatt_event_query_complete_get_att_status(packet) != ATT_ERROR_SUCCESS) {
            le_not_pad(c, "no HID service");
            break;
        }
        NBT_LOG("LE %s: a HID service: a controller", who(c));
        nbt_le_seen_as(c->addr, NSPIRE_BT_DEV_PAD);
        if (c->secured_early) {
            c->secured_early = 0;
            nbt_hid_le_security(c->con_handle, 0, c->early_paired);
        } else
            sm_request_pairing(c->con_handle);
        break;
    default:
        break;
    }
}

/* LE Create Connection refused by the dongle (its Command Status): hci.c says
 * nothing more, the LE connect under way (one at a time) ends here. */
void nbt_hid_le_refused(int status)
{
    unsigned i;
    for (i = 0; i < NCONN; i++) {
        struct conn *c = &conns[i];
        if (c->phase != C_CONNECTING || !c->le || c->con_handle != HCI_CON_HANDLE_INVALID)
            continue;
        if (nbt_gap_le_parked() || le_refused_retry(c, status))
            return;                         /* (its retry: the refusal was of the one before it) */
        if (c->outgoing && !(status == ERROR_CODE_COMMAND_DISALLOWED && nbt_note_le_wedged(c->addr)))
            nbt_note_connect_failed(c->addr, status);
        c->phase = C_FREE;
        nbt_le_direct(NULL);
        return;
    }
}

void nbt_hid_le_security(uint16_t handle, int status, int paired)
{
    struct conn *c = by_handle(handle);
    if (!c || c->phase != C_SECURING)
        return;
    if (status == ERROR_CODE_REMOTE_USER_TERMINATED_CONNECTION) {
        hci_connection_t *link = hci_connection_for_handle(handle);
        if (link && link->state == RECEIVED_DISCONNECTION_COMPLETE) {
            /* SM reports 0x13 for every link termination. The HCI event follows
             * with the actual reason. Both SM callbacks can precede it. */
            if (!paired)
                c->lost_while_reencrypting = 1;
            return;
        }
    }
    if (c->probing && !status) {            /* (it paired by itself while looked at: kept for the answer) */
        c->secured_early = 1;
        c->early_paired = (uint8_t) (paired != 0);
        return;
    }
    if (status == ERROR_CODE_PIN_OR_KEY_MISSING && c->repairing)
        return;                             /* (the refused re-encryption's own end, said again: paired anew now) */
    if (status == ERROR_CODE_PIN_OR_KEY_MISSING && !paired) {
        /* (r19-le) encryption with the key stored here refused: the pad has no key for this host (paired with
         * another since, or reset). The player's connect: paired again on this link (the pad is in pairing
         * mode: it was found or asked for). Back by itself: let go and not waited for until asked (it may be
         * pairing with another host: no taking it again and again). */
        if (c->outgoing) {
            NBT_LOG("LE %s: no key for this host on the pad: paired again", who(c));
            nbt_att_stage(c->addr, NBT_AS_PAIR_AGAIN);
            c->repairing = 1;
            sm_request_pairing(handle);
            return;
        }
        NBT_LOG("LE %s: no key for this host on the pad: let go", who(c));
        nbt_le_auto_failed(c->addr, 1);
        drop(c);
        return;
    }
    if (status) {
        NBT_LOG("LE %s: security failed 0x%02X", who(c), status);
        if (c->outgoing)
            nbt_note_connect_failed(c->addr, status);
        else
            nbt_le_auto_failed(c->addr, 0);
        drop(c);
        return;
    }
    nbt_le_auto_ok(c->addr);
    nbt_att_stage(c->addr, paired ? NBT_AS_PAIRED : NBT_AS_ENCRYPTED);
    nbt_att_stage(c->addr, NBT_AS_SERVICE);
    NBT_LOG("LE %s: %s, HIDS", who(c), paired ? "paired" : "encrypted");
    c->bonded_now = (uint8_t) (paired != 0);
    set_phase(c, C_OPEN);
    status = hids_host_connect(handle, hids_handler, HID_PROTOCOL_MODE_REPORT, &c->cid);
    if (status != ERROR_CODE_SUCCESS) {
        c->cid = 0;
        NBT_LOG("LE %s: HIDS client refused 0x%02X", who(c), status);
        if (c->outgoing)
            nbt_note_connect_failed(c->addr, status);
        drop(c);
    }
}

static void hids_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    struct conn *c;
    uint16_t cid;
    uint8_t st;
    (void) packet_type; (void) channel; (void) size;
    /* (reports come with packet type HCI_EVENT_GATTSERVICE_META, the rest
     * with HCI_EVENT_PACKET: the event's own type is what counts) */
    if (hci_event_packet_get_type(packet) != HCI_EVENT_GATTSERVICE_META)
        return;
    switch (hci_event_gattservice_meta_get_subevent_code(packet)) {
    case GATTSERVICE_SUBEVENT_HID_SERVICE_CONNECTED:
        cid = gattservice_subevent_hid_service_connected_get_hids_cid(packet);
        if (!(c = by_cid(cid, 1)))
            break;
        st = gattservice_subevent_hid_service_connected_get_status(packet);
        if (st != ERROR_CODE_SUCCESS) {
            /* hids_host finalizes its client after this callback. Only the
             * underlying link is ours to close on a discovery failure. */
            c->cid = 0;
            if (st == ERROR_CODE_UNSUPPORTED_FEATURE_OR_PARAMETER_VALUE) {
                le_not_pad(c, "no usable HID service");
                break;
            }
            NBT_LOG("LE %s: HID discovery failed 0x%02X", who(c), st);
            if (c->outgoing)
                nbt_note_connect_failed(c->addr, st);
            drop(c);
            break;
        }
        go_live(c, hids_host_descriptor_storage_get_descriptor_data(cid, 0),
                hids_host_descriptor_storage_get_descriptor_len(cid, 0));
        break;
    case GATTSERVICE_SUBEVENT_HID_REPORT:
        cid = gattservice_subevent_hid_report_get_hids_cid(packet);
        if ((c = by_cid(cid, 1)) != NULL && gattservice_subevent_hid_report_get_service_index(packet) == 0) {
            /* [report id, value...]: the id is hids_host's (from the report
             * reference), put in front even for a map without ids */
            const uint8_t *r = gattservice_subevent_hid_report_get_report(packet);
            uint16_t n = gattservice_subevent_hid_report_get_report_len(packet);
            if (n)
                learn(c, r[0]);
            if (c->pad.proto != NBT_PROTO_GENERIC || c->pad.hid.numbered)
                input(c, r, n);
            else if (n > 1)
                input(c, r + 1, n - 1u);
        }
        break;
    case GATTSERVICE_SUBEVENT_HID_SERVICE_DISCONNECTED:
        if ((c = by_cid(gattservice_subevent_hid_service_disconnected_get_hids_cid(packet), 1)) != NULL)
            c->cid = 0;
        break;
    default:
        break;
    }
}
#else
void nbt_hid_le_refused(int status) { (void) status; }
int nbt_hid_le_connect(const uint8_t *addr, int addr_type, int probe) { (void) addr; (void) addr_type; (void) probe; return NSPIRE_BT_EINVAL; }
void nbt_hid_le_connected(const uint8_t *addr, int addr_type, uint16_t handle, int status)
{ (void) addr; (void) addr_type; (void) handle; (void) status; }
void nbt_hid_le_security(uint16_t handle, int status, int paired) { (void) handle; (void) status; (void) paired; }
#endif

void nbt_hid_acl_closed(uint16_t handle, int reason)
{
    struct conn *c = by_handle(handle);
    if (c && c->le && !c->outgoing && c->phase == C_SECURING)
        nbt_le_auto_failed(c->addr, 0);     /* (back by itself, its link gone before it was secured) */
    if (c && c->le) {
#ifdef NBT_LE_CONNECT
        if (c->outgoing && (c->phase == C_SECURING || c->phase == C_OPEN)) {
            if (c->lost_while_reencrypting &&
                (reason == ERROR_CODE_AUTHENTICATION_FAILURE || reason == ERROR_CODE_PIN_OR_KEY_MISSING))
                nbt_le_key_rejected(c->addr);
            nbt_note_connect_failed(c->addr, reason);
        }
        /* (r19-bt, found by test_le) hids_host's own handler of this event runs after gatt_client's, and its
         * finalize asks gatt_client for the dying link's context (hci still lists the link during the event):
         * a new gatt_client for a dead handle, whose can-send-now request then recurses through l2cap without
         * end at the next packet sent (BTstack 1.8.3: a stack overflow, the first time a pad's link drops).
         * Finalized here first (this handler is registered before both), while gatt_client still has it. */
        if (c->cid) {
            hids_host_disconnect(c->cid);
            c->cid = 0;
        }
#endif
        release(c);
    }
}

/* ---- the manager's calls ------------------------------------------------------------- */

void nbt_hid_setup(void)
{
    hid_host_init(hid_desc_storage, sizeof hid_desc_storage);
    hid_host_register_packet_handler(hid_handler);
#ifdef NBT_LE_CONNECT
    hids_host_init(hids_desc_storage, sizeof hids_desc_storage);
#endif
}

void nbt_hid_teardown(void)
{
    hid_host_deinit();
#ifdef NBT_LE_CONNECT
    hids_host_deinit();
#endif
}

void nbt_hid_reset(void)
{
    unsigned i;
    for (i = 0; i < NCONN; i++)
        if (conns[i].phase != C_FREE) {
#ifdef NBT_LE_CONNECT
            /* (r19-bt) an LE pad's HIDS client finalized while gatt_client still has its link: the stop's
             * hci_close ends the link next, with this library's handler gone, and hids_host's own finalize
             * there would make the zombie gatt_client of nbt_hid_acl_closed (the recursion without end) */
            if (conns[i].le && conns[i].cid)
                hids_host_disconnect(conns[i].cid);
            conns[i].cid = 0;
#endif
            release(&conns[i]);
        }
}

int nbt_hid_connect(const uint8_t *addr)
{
    struct conn *c;
    bd_addr_t a;
    uint8_t st;
    unsigned i;
    if ((c = by_addr(addr)) != NULL)        /* (r19-le: one still leaving is waited for, not taken as done) */
        return c->phase == C_LEAVING ? NSPIRE_BT_ESTATE : 0;
    /* one Classic connection being set up at a time: hid_host serves one
     * SDP query registration (see the top) */
    for (i = 0; i < NCONN; i++)
        if (!conns[i].le && conns[i].phase >= C_CONNECTING && conns[i].phase <= C_OPEN)
            return NSPIRE_BT_ESTATE;
    if (!(c = alloc_conn(addr, 0)))
        return NSPIRE_BT_ENOMEM;
    memcpy(a, addr, 6);
    c->outgoing = 1;
    st = hid_host_connect(a, HID_PROTOCOL_MODE_REPORT, &c->cid);
    if (st != ERROR_CODE_SUCCESS) {
        c->phase = C_FREE;
        nbt_note_connect_failed(addr, st);
        return NSPIRE_BT_ESTACK;
    }
    set_phase(c, C_CONNECTING);
    NBT_LOG("HID %s: connecting", who(c));
    return 0;
}

int nbt_hid_disconnect(const uint8_t *addr)
{
    struct conn *c = by_addr(addr);
    if (!c || c->phase == C_LEAVING)
        return NSPIRE_BT_ENOTFOUND;
    NBT_LOG("HID %s: disconnecting", who(c));
    drop(c);
    return 0;
}

void nbt_hid_disconnect_all(void)
{
    unsigned i;
    for (i = 0; i < NCONN; i++)
        if (conns[i].phase != C_FREE && conns[i].phase != C_LEAVING)
            drop(&conns[i]);
}

int nbt_hid_connected(const uint8_t *addr)
{
    struct conn *c = by_addr(addr);
    return c && c->phase == C_LIVE;
}

int nbt_hid_busy(const uint8_t *addr)
{
    unsigned i;
    if (addr)
        return by_addr(addr) != NULL;
    for (i = 0; i < NCONN; i++)
        if (conns[i].phase != C_FREE)
            return 1;
    return 0;
}

/* An outgoing connect (ours: nspire_bt_connect's, a probe's) not a pad yet. */
int nbt_hid_attempting(const uint8_t *addr)
{
    unsigned i;
    for (i = 0; i < NCONN; i++) {
        const struct conn *c = &conns[i];
        if (c->outgoing && c->phase >= C_CONNECTING && c->phase <= C_OPEN && (!addr || !memcmp(c->addr, addr, 6)))
            return 1;
    }
    return 0;
}

/* That connect given up on (nspire_bt_cancel; an automatic one stopped for
 * the player's): no event; nbt_core.c lets its links go. */
int nbt_hid_stop(const uint8_t *addr)
{
    struct conn *c = by_addr(addr);
    if (!c || !c->outgoing || c->phase < C_CONNECTING || c->phase > C_OPEN)
        return 0;
    NBT_LOG("HID %s: stopped (%u)", who(c), c->phase);
    c->stopped = 1;
    c->outgoing = 0;                        /* (no "couldn't connect" for it) */
    drop(c);
    return 1;
}

/* A stopped connect hid_host still holds (its SDP query or channel still to
 * fail): the next attempt waits for it. */
int nbt_hid_letting_go(const uint8_t *addr)
{
    unsigned i;
    for (i = 0; i < NCONN; i++)
        if (conns[i].phase == C_LEAVING && conns[i].stopped && !conns[i].le &&
            (!addr || !memcmp(conns[i].addr, addr, 6)))
            return 1;
    return 0;
}

void nbt_hid_pad_name_known(const uint8_t *addr, const char *name)
{
    struct conn *c = by_addr(addr);
    if (c && name && *name && !c->name[0]) {
        snprintf(c->name, sizeof c->name, "%s", name);
        if (c->phase == C_LIVE)
            nbt_record_pad(c->addr, c->pad.kind, c->name, c->le, c->addr_type);
    }
}

static void qos_send(struct conn *c, uint8_t service)
{
    /* (handle, flags, service type, token rate, peak bandwidth bytes/s, latency us, delay variation us) */
    if (hci_send_cmd(&hci_qos_setup, c->con_handle, 0, service, 8000u, 0u, QOS_LATENCY_US, 0xFFFFFFFFu) ==
        ERROR_CODE_SUCCESS)
        c->qos = service == 0x02 ? 1 : 2;
}

/* (2026-12-12) A Classic pad's own sniff (the Switch Pro asks for 15 ms right after its set-up) paces its reports at
 * the sniff interval whatever QoS granted: 66 a second on the CX II (Dec 12, 226.708). Once the pad is set up and
 * sending (SNIFF_AFTER_MS after it went live, SNIFF_REPORTS reports), its link's policy leaves sniff out (role switch
 * kept) and the link leaves sniff: the dongle then refuses the pad's next sniff request and polls it as QoS asked.
 * The link is allowed sniff from the start (nbt_core.c's default policy): a pad that won't connect without it does.
 * A pad that drops within SNIFF_DROP_MS of going active keeps its sniff from then on (sniff_kept, until gpSP ends). */
static void sniff_pump(struct conn *c, uint32_t now)
{
    if (c->le || c->con_handle == HCI_CON_HANDLE_INVALID || (c->snf != 1 && c->snf != 2) || c->slot < 0 ||
        now - c->phase_at < SNIFF_AFTER_MS || c->pad.reports < SNIFF_REPORTS || !hci_can_send_command_packet_now())
        return;
    if (c->snf == 1) {
        if (hci_send_cmd(&hci_write_link_policy_settings, c->con_handle, LM_LINK_POLICY_ENABLE_ROLE_SWITCH) ==
            ERROR_CODE_SUCCESS)
            c->snf = 2;
    } else if (hci_send_cmd(&hci_exit_sniff_mode, c->con_handle) == ERROR_CODE_SUCCESS) {
        c->snf = 3;
    }
}

/* HCI Mode Change (status, handle, mode 0 active / 2 sniff, interval in slots), from nbt_core.c's handler; and an
 * Exit Sniff Mode the dongle refused (handle 0xFFFF: the one sent, mode 0xFF). */
void nbt_hid_mode_change(uint16_t handle, int status, uint8_t mode, uint16_t slots)
{
    unsigned i;
    for (i = 0; i < NCONN; i++) {
        struct conn *c = &conns[i];
        if (c->phase == C_FREE || c->le || (handle != 0xFFFF && c->con_handle != handle) ||
            (handle == 0xFFFF && c->snf != 3))
            continue;
        if (mode == 2 && !status && c->snf != 5) {
            if (sniff_is_kept(c->addr)) {
                if (c->snf != 4)
                    NBT_LOG("HID %s: its sniff kept (it dropped after leaving it before)", who(c));
                c->snf = 5;
            } else {
                c->snf = 1;                 /* (sniff_pump, once the pad is set up) */
            }
        } else if (c->snf == 3 && mode == 0 && !status) {
            NBT_LOG("P%d %s: left its sniff: polled as asked again (sniff refused from now on)", c->slot + 1, who(c));
            c->snf = 4;
            c->snf_at = nbt_now();
        } else if (c->snf == 3 && status) {
            NBT_LOG("HID %s: leaving its sniff refused 0x%02X: its sniff kept", who(c), status);
            c->snf = 5;
        }
        return;
    }
}

static void qos_pump(struct conn *c)
{
    if (c->le || (c->qos != 0 && c->qos != 4) || c->con_handle == HCI_CON_HANDLE_INVALID ||
        !hci_can_send_command_packet_now())
        return;
    qos_send(c, c->qos == 4 ? 0x01 : 0x02);
}

/* HCI QoS Setup Complete (status, handle, flags, service, token rate, peak, latency, delay variation) and its
 * Command Status refusal (handle 0xFFFF: the one sent); nbt_core.c's HCI handler passes them on. */
void nbt_hid_qos_answer(uint16_t handle, int status, uint8_t service, uint32_t latency_us)
{
    unsigned i;
    for (i = 0; i < NCONN; i++) {
        struct conn *c = &conns[i];
        if (c->le || (c->qos != 1 && c->qos != 2) || (handle != 0xFFFF && c->con_handle != handle))
            continue;
        if (!status) {
            NBT_LOG("P%d %s: polled within %lu us (QoS %s)", c->slot + 1, who(c), (unsigned long) latency_us,
                    service == 0x02 ? "guaranteed" : service == 0x01 ? "best effort" : "no traffic");
            c->qos = 3;
        } else if (c->qos == 1) {
            NBT_LOG("HID %s: QoS guaranteed refused 0x%02X: best effort", who(c), status);
            c->qos = 4;                     /* (sent from the next tick: this event's command slot not yet free) */
        } else {
            NBT_LOG("HID %s: QoS refused 0x%02X: the dongle's own poll", who(c), status);
            c->qos = 3;
        }
        return;
    }
}

void nbt_hid_tick(uint32_t now)
{
    static const struct nbt_pad_io io_tmpl = { NULL, io_output, io_feature };
    unsigned i;
#ifdef NBT_LE_CONNECT
    switch (nbt_le_park_tick()) {
    case 1:
        NBT_LOG("LE: the dongle's last connect or cancel never ended: ours sent anyway");
        break;
    case 2:
        NBT_LOG("LE: a connect's cancel never ended: LE taken as idle again");
        break;
    default:
        break;
    }
#endif
    for (i = 0; i < NCONN; i++) {
        struct conn *c = &conns[i];
        switch (c->phase) {
        case C_LIVE: {
            struct nbt_pad_io io = io_tmpl;
            io.ctx = c;
            if (c->ctl_busy && now - c->ctl_at > CTL_TIMEOUT_MS) {
                c->ctl_busy = 0;            /* no answer: the pad's set-up retries */
                n_ctl_timeouts++;
            }
            if (c->hold && now - c->phase_at > HOLD_MS) {
                c->hold = 0;
                NBT_LOG("HID %s: no SET_PROTOCOL answer", who(c));
            }
            if (!c->hold && nbt_pad_tick(&c->pad, now, &io))
                publish(c);                 /* (a streaming pad gone quiet: released) */
            qos_pump(c);
            sniff_pump(c, now);
            if (c->pad.reports != c->quiet_seen) {
                c->quiet_seen = c->pad.reports;
                c->quiet_ticks = 0;
            } else if (c->quiet_ticks < 0xFFFF) {
                c->quiet_ticks++;
            }
            if (c->pad.full && c->pad.reports && now - c->pad.in_at > LOST_MS && c->quiet_ticks >= LOST_TICKS) {
                n_lost++;
                NBT_LOG("P%d %s: no report in %lu ms: lost", c->slot + 1, who(c),
                        (unsigned long) (now - c->pad.in_at));
                drop(c);
                break;
            }
            if (now - c->rate_at >= RATE_LOG_MS) {
                uint32_t n = c->pad.reports - c->rate_reports;
                if (n || c->pad.crc_errors || c->pad.other)
                    NBT_LOG("P%d: %lu rep/s, crc %lu, other %lu, stalls %lu, out %lu", c->slot + 1,
                            (unsigned long) (n * 1000u / (now - c->rate_at)), (unsigned long) c->pad.crc_errors,
                            (unsigned long) c->pad.other, (unsigned long) c->pad.stalls,
                            (unsigned long) c->pad.outputs);
                c->rate_at = now;
                c->rate_reports = c->pad.reports;
            }
            break;
        }
        case C_CONNECTING:
        case C_SECURING:
        case C_OPEN:
            if (c->le && c->phase == C_CONNECTING && c->con_handle == HCI_CON_HANDLE_INVALID) {
                if (now - c->started_at > LE_CONNECT_TIMEOUT_MS) {
                    NBT_LOG("LE %s: no answer", who(c));
                    c->phase = C_FREE;      /* (before the cancel: its event finds nothing) */
                    if (c->outgoing)
                        nbt_note_connect_failed(c->addr, ERROR_CODE_PAGE_TIMEOUT);
#ifdef NBT_LE_CONNECT
                    nbt_gap_connect_cancel_le();
#endif
                    nbt_le_direct(NULL);
                }
            } else if (c->le ? now - c->phase_at > (c->phase == C_OPEN ? LE_HIDS_MS : LE_SECURITY_MS)
                             : now - c->started_at > (c->outgoing && !c->linked ? READY_PAGE_MS : READY_MS)) {
                n_watchdog++;
                NBT_LOG("HID %s: never got ready (%u)", who(c), c->phase);
                if (!c->le) {
                    /* (2026-12-04, later) the owner's DualSense, in pairing mode: "paging" for 20 s, no answer
                     * and no page timeout (0x04) either; what BTstack had of its link then (the lines before it
                     * were lost) */
                    hci_connection_t *hc = hci_connection_for_bd_addr_and_type(c->addr, BD_ADDR_TYPE_ACL);
                    static const char *const words[] = { "page to send", "page sent", "its call came",
                                                         "its call taken", "up", "to close", "closing",
                                                         "closed", "announced" };
                    NBT_LOG("HID %s: BTstack's link: %s", who(c),
                            !hc ? "none" : hc->state < sizeof words / sizeof words[0] ? words[hc->state] : "?");
                }
                /* (2026-12-04, later) our own page that ended in nothing: once more before it is a failure */
                if (!(!c->le && c->outgoing && !c->linked && nbt_note_page_stuck(c->addr)))
                    nbt_note_connect_failed(c->addr, ERROR_CODE_CONNECTION_ACCEPT_TIMEOUT_EXCEEDED);
                drop(c);                    /* (not open: its links let go under hid_host) */
            }
            break;
        case C_LEAVING:
            if (now - c->phase_at > (c->stopped ? STOP_LEAVE_MS : LEAVE_MS)) {
                NBT_LOG("HID %s: never closed, freed", who(c));
                c->phase = C_FREE;
            }
            break;
        default:
            break;
        }
    }
}

/* ---- r19-lat: the reports waiting in the port, ahead of the next poll ---- */

static struct nbt_pad ahead_pad[NSPIRE_BT_PADS];
static struct nbt_publish_held ahead_held[NSPIRE_BT_PADS];
static struct usbpad_state ahead_state[NSPIRE_BT_PADS];
static uint8_t ahead_on[NSPIRE_BT_PADS];

void nbt_hid_ahead_clear(void)
{
    memset(ahead_on, 0, sizeof ahead_on);
}

int nbt_hid_ahead(void)
{
    unsigned i, n, k, len;
    const uint8_t *p, *r;
    uint8_t buf[1 + 96];
    int taken = 0, slot;

    nbt_hid_ahead_clear();
    for (i = 0; i < NSPIRE_BT_AHEAD_MAX && (p = bt_port_rx_acl(i, &n)) != NULL; i++) {
        struct conn *c;
        unsigned h, l2, cid;
        if (n < 10)
            continue;
        h = little_endian_read_16(p, 0);
        l2 = little_endian_read_16(p, 4);
        cid = little_endian_read_16(p, 6);
        if ((h >> 12 & 3) != 2 || l2 + 8u > n || l2 < 2)
            continue;                       /* (a fragment: the poll puts it together) */
        c = by_handle((uint16_t) (h & 0x0FFF));
        if (!c || c->phase != C_LIVE || c->slot < 0 || !c->pad.reports)
            continue;
        if (!c->le) {
            if (!c->in_cid || cid != c->in_cid || p[8] != 0xA1)
                continue;
            r = p + 9;
            len = l2 - 1u;
        } else {
            unsigned att;
            if (cid != 4 || l2 < 4 || p[8] != 0x1B)
                continue;
            att = little_endian_read_16(p, 9);
            for (k = 0; k < 4 && c->in_att[k] != att; k++)
                ;
            if (k == 4 || !att)
                continue;
            len = l2 - 3u;
            r = p + 11;
            if (c->pad.proto != NBT_PROTO_GENERIC || c->pad.hid.numbered) {
                if (len + 1u > sizeof buf)
                    continue;
                buf[0] = c->in_id[k];       /* [report id, value...] as hids_host gives it */
                memcpy(buf + 1, r, len);
                r = buf;
                len++;
            }
        }
        slot = c->slot;
        if (!ahead_on[slot]) {
            ahead_pad[slot] = c->pad;
            ahead_held[slot] = c->held;
            ahead_state[slot] = states[slot];
            ahead_on[slot] = 1;
        }
        if (nbt_pad_input(&ahead_pad[slot], r, len, nbt_now()))
            taken++;
    }
    for (i = 0; i < NSPIRE_BT_PADS; i++)
        if (ahead_on[i]) {
            nbt_publish(&ahead_pad[i].in, &cfg, &ahead_held[i], &ahead_state[i]);
            ahead_state[i].reports = ahead_pad[i].reports;
        }
    return taken;
}

const struct usbpad_state *nbt_hid_state_ahead(int slot)
{
    if (slot >= 0 && slot < NSPIRE_BT_PADS && ahead_on[slot])
        return &ahead_state[slot];
    return nbt_hid_state(slot);
}

const struct usbpad_state *nbt_hid_state(int slot)
{
    static const struct usbpad_state none;
    return slot >= 0 && slot < NSPIRE_BT_PADS ? &states[slot] : &none;
}

const char *nbt_hid_name(int slot)
{
    if (slot < 0 || slot >= NSPIRE_BT_PADS || slot_conn[slot] < 0)
        return "";
    return conns[slot_conn[slot]].name;
}

int nbt_hid_count(void)
{
    return live_count();
}

/* A pad that streams its reports is connected (the port's watchdog expects
 * a steady flow from the dongle then: bt_port_expect_in). */
int nbt_hid_streaming(void)
{
    unsigned i;
    for (i = 0; i < NCONN; i++)
        if (conns[i].phase == C_LIVE && !conns[i].hold && conns[i].pad.full && conns[i].pad.reports)
            return 1;
    return 0;
}

int nbt_hid_set_player(int slot, int player)
{
    if (slot < 0 || slot >= NSPIRE_BT_PADS || player < 1 || player > 4)
        return NSPIRE_BT_EINVAL;
    if (slot_conn[slot] >= 0)
        conns[slot_conn[slot]].pad.player = (uint8_t) player;
    return 0;
}

int nbt_hid_rumble(int slot, uint8_t strong, uint8_t weak)
{
    if (slot < 0 || slot >= NSPIRE_BT_PADS)
        return NSPIRE_BT_EINVAL;
    if (slot_conn[slot] >= 0) {
        conns[slot_conn[slot]].pad.strong = strong;
        conns[slot_conn[slot]].pad.weak = weak;
    }
    return 0;
}

void nbt_hid_set_config(const struct usbpad_config *c)
{
    cfg = *c;
    cfg.stick_dpad = c->stick_dpad != 0;
}

int nbt_hid_diag(char *buf, unsigned size)
{
    int n = snprintf(buf, size, "hid refused=%lu not_pad=%lu out_busy=%lu ctl_timeouts=%lu watchdog=%lu lost=%lu\n",
                     (unsigned long) n_refused, (unsigned long) n_not_pad, (unsigned long) n_out_busy,
                     (unsigned long) n_ctl_timeouts, (unsigned long) n_watchdog, (unsigned long) n_lost);
    unsigned i;
    for (i = 0; i < NCONN && n >= 0 && (unsigned) n < size; i++) {
        const struct conn *c = &conns[i];
        if (c->phase == C_FREE)
            continue;
        n += snprintf(buf + n, size - (unsigned) n, "hid conn%u %s %s phase=%u slot=%d ",
                      i, who(c), c->le ? "le" : "classic", c->phase, c->slot);
        if ((unsigned) n < size)
            n += nbt_pad_detail(&c->pad, buf + n, size - (unsigned) n);
        if ((unsigned) n < size)
            n += snprintf(buf + n, size - (unsigned) n, "\n");
    }
    return n < 0 ? 0 : n;
}
