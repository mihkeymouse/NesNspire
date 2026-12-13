/* nspire-bt: bt_port.h on the PC (see include/bt_port_host.h). The same
 * life cycle as the calculator port (port/bt_port.c): start sets BTstack's
 * memory, run loop and HCI up and loads the key store; power is the host's
 * wish, BTstack is powered on by the poll, with the chipset and the link-key
 * database set before each power-on; the stop powers off and closes HCI
 * (it writes no file: the host flushes first, as on the calculator; after
 * an assert it calls nothing of BTstack's). No USB of the OS's: the dongle
 * is the transport's. */
#include "bt_port.h"
#include "bt_port_host.h"
#include "bt_port_internal.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "btstack_config.h"
#include "btstack_chipset_realtek.h"
#include "btstack_event.h"
#include "btstack_memory.h"
#include "btstack_run_loop.h"
#ifdef HAVE_EMBEDDED_TIME_MS
#include "btstack_run_loop_embedded.h"
#endif
#include "btstack_tlv.h"
#include "btstack_util.h"
#include "hci.h"
#ifdef ENABLE_CLASSIC
#include "classic/btstack_link_key_db_tlv.h"
#endif

#define RETRY_MS 1000u

static struct bt_port_host host;
static bt_port_config_t cfg;
static int started, hci_ready, power_wanted, off_asked, dongle_out;
static char data_dir[128], keys_path[200], status_line[160], problem_line[192];
static uint32_t retry_at;
static uint8_t retry_set;
static int host_close_at_stop;      /* bt_port_host_close_at_stop */
static bt_port_info_t pinfo;
static btstack_packet_callback_registration_t hci_cb;

void bt_port_host_set(const struct bt_port_host *h)
{
    if (h)
        host = *h;
    else
        memset(&host, 0, sizeof host);
    dongle_out = 0;
}

/* bt_port.h's idle word: 0 while the host's dongle is out, BTstack is off
 * and the key store is written */
static volatile uint32_t idle_word;
static void wake(void) { idle_word = 1; }
const volatile uint32_t *bt_port_idle_word(void)
{
    return &idle_word;
}

void bt_port_host_dongle(int in)
{
    idle_word = 1;
    if (in && dongle_out)
        pinfo.dongles_seen++;
    dongle_out = !in;
    bt_port_log("bt_port: the dongle is %s", in ? "in" : "out");
}

#ifdef HAVE_EMBEDDED_TIME_MS
uint32_t hal_time_ms(void);
uint32_t hal_time_ms(void)
{
    return cfg.now_ms ? cfg.now_ms() : 0;
}
void hal_cpu_disable_irqs(void);
void hal_cpu_enable_irqs(void);
void hal_cpu_enable_irqs_and_sleep(void);
void hal_cpu_disable_irqs(void) {}
void hal_cpu_enable_irqs(void) {}
void hal_cpu_enable_irqs_and_sleep(void) {}
#endif

/* bt_port.h's guards (the calculator port's meaning: an assert of
 * BTstack's returns to the innermost guard and BTstack is not called again;
 * on the PC with no guard and no fatal hook it aborts, to be seen) */
static jmp_buf *guard;
static int dead;
jmp_buf *bt_port_guard_push(jmp_buf *jb)
{
    jmp_buf *prev = guard;
    guard = jb;
    return prev;
}
void bt_port_guard_pop(jmp_buf *prev) { guard = prev; }
int bt_port_dead(void) { return dead; }

#if defined(ENABLE_BTSTACK_ASSERT) && !defined(HAVE_ASSERT)
void bt_port_assert_failed(const char *file, unsigned line)
{
    bt_port_log("ASSERT FAILED in BTstack: %s:%u", file, line);
    dead = 1;
    if (guard)
        longjmp(*guard, 1);
    if (cfg.fatal) {
        cfg.fatal("Bluetooth stopped: an internal check failed");
        return;
    }
    abort();
}
#endif

static const btstack_chipset_t *chipset_none(void)
{
    static const btstack_chipset_t none = { "none", NULL, NULL, NULL, NULL };
    return &none;
}

static void on_event(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    UNUSED(channel);
    if (packet_type != HCI_EVENT_PACKET || size < 2)
        return;
    if (hci_event_packet_get_type(packet) == BTSTACK_EVENT_STATE) {
        uint8_t s = btstack_event_state_get_state(packet);
        bt_port_log("hci: state %u", s);
        if (s == HCI_STATE_WORKING) {
            bd_addr_t a;
            const struct btp_fw_note *fw = btp_fw_last(0);
            gap_local_bd_addr(a);
            memcpy(pinfo.bd_addr, a, 6);
            pinfo.have_addr = 1;
            if (pinfo.chipset && !btp_fw_opens())
                pinfo.firmware = 2;
            else if (pinfo.chipset && fw->size < 0) {
                pinfo.firmware = 3;
                snprintf(problem_line, sizeof problem_line, "firmware file missing: %s", fw->path);
            } else if (pinfo.chipset)
                pinfo.firmware = 1;
            bt_port_log("ready: BD_ADDR %s", bd_addr_to_str(a));
        }
        if (s == HCI_STATE_OFF)
            off_asked = 0;
    }
}

int bt_port_start(const bt_port_config_t *c)
{
    int r;
    if (started)
        return 0;
    if (!c || !c->now_ms || !host.transport)
        return -1;
#ifndef HAVE_EMBEDDED_TIME_MS
    if (!host.run_loop || !host.run_once)
        return -1;                      /* (BTstack's embedded run loop needs hal_time_ms) */
#endif
    cfg = *c;
    snprintf(data_dir, sizeof data_dir, "%s", cfg.data_dir ? cfg.data_dir : ".");
    snprintf(keys_path, sizeof keys_path, "%s/%s", data_dir, cfg.keys_name ? cfg.keys_name : "bt_keys.dat.tns");
    btp_log_setup(cfg.now_ms, cfg.log_hook);
    btp_log_step_hook(cfg.stop_step);
    memset(&pinfo, 0, sizeof pinfo);
    pinfo.vid = host.vid;
    pinfo.pid = host.pid;
    pinfo.dongles_seen = 1;
    problem_line[0] = 0;
    power_wanted = off_asked = 0;
    retry_set = 0;
    bt_port_log("bt_port: start (host port, dongle %04x:%04x, data %s)", host.vid, host.pid, data_dir);
    mkdir(data_dir, 0755);
    btp_tlv_init();
    r = btp_tlv_load(keys_path);
    bt_port_log(r < 0 ? "keys: %s is damaged: starting with no pairings" : "keys: from %s", keys_path);

    btstack_memory_init();
#ifdef HAVE_EMBEDDED_TIME_MS
    btstack_run_loop_init(host.run_loop ? (const btstack_run_loop_t *) host.run_loop
                                        : btstack_run_loop_embedded_get_instance());
#else
    btstack_run_loop_init((const btstack_run_loop_t *) host.run_loop);
#endif
    btstack_tlv_set_instance((const btstack_tlv_t *) btp_tlv_impl(), btp_tlv_context());
    if (!cfg.no_hci_init) {
        hci_init((const hci_transport_t *) host.transport, host.transport_config);
        hci_ready = 1;
    } else {
        hci_ready = 0;
    }
    hci_cb.callback = &on_event;
    started = 1;
    btp_tlv_on_dirty = wake;
    idle_word = !dongle_out;
    return 0;
}

void bt_port_power(int on)
{
    if (!started)
        return;
    if (on && cfg.no_hci_init)
        hci_ready = 1;
    if (!!on != power_wanted)
        bt_port_log("bt_port: Bluetooth %s (asked)", on ? "on" : "off");
    power_wanted = !!on;
    if (on)
        retry_set = 0;
}

static void setup_for_power_on(void)
{
    uint16_t pid = btp_realtek_pid_for(host.vid, host.pid);
    btp_fw_reset();
    pinfo.firmware = 0;
    pinfo.have_addr = 0;
    hci_add_event_handler(&hci_cb);
    if (pid) {
        btstack_chipset_realtek_set_firmware_folder_path(data_dir);
        btstack_chipset_realtek_set_config_folder_path(data_dir);
        btstack_chipset_realtek_set_product_id(pid);
        hci_set_chipset(btstack_chipset_realtek_instance());
        hci_enable_custom_pre_init();
        pinfo.chipset = 1;
        bt_port_log("chipset: Realtek (the firmware table's product id %04x); firmware from %s", pid, data_dir);
    } else {
        hci_set_chipset(chipset_none());
        pinfo.chipset = 0;
    }
#ifdef ENABLE_CLASSIC
    hci_set_link_key_db(btstack_link_key_db_tlv_get_instance((const btstack_tlv_t *) btp_tlv_impl(),
                                                              btp_tlv_context()));
#endif
}

static void run_once(void)
{
    if (host.run_once)
        host.run_once();
#ifdef HAVE_EMBEDDED_TIME_MS
    else
        btstack_run_loop_embedded_execute_once();
#endif
}

unsigned bt_port_poll(void)
{
    uint32_t t;
    uint8_t s;
    if (!started)
        return 0;
    t = cfg.now_ms();
    if (hci_ready) {
        s = (uint8_t) hci_get_state();
        if ((!power_wanted || dongle_out) && (s == HCI_STATE_INITIALIZING || s == HCI_STATE_WORKING) && !off_asked) {
            off_asked = 1;
            hci_power_control(HCI_POWER_OFF);
        } else if (power_wanted && !dongle_out && s == HCI_STATE_OFF &&
                   (!retry_set || (int32_t) (t - retry_at) >= 0)) {
            setup_for_power_on();
            pinfo.power_ons++;
            bt_port_log("bt_port: BTstack power on (power-on %lu)", (unsigned long) pinfo.power_ons);
            if (hci_power_control(HCI_POWER_ON) != 0) {
                retry_at = t + RETRY_MS;
                retry_set = 1;
            } else {
                retry_set = 0;
            }
        }
    }
    run_once();
    idle_word = !dongle_out || (hci_ready && hci_get_state() != HCI_STATE_OFF) || btp_tlv_dirty();
    return btp_tlv_dirty() ? BT_PORT_WANT_FLUSH : 0;
}

int bt_port_flush(void)
{
    int r;
    if (!started || !btp_tlv_dirty())
        return 0;
    r = btp_tlv_save(keys_path);
    bt_port_log("keys: %s %s (%u entries)", r ? "COULD NOT WRITE" : "written", keys_path, btp_tlv_entries());
    return r;
}

int bt_port_stop_within(uint32_t ms)
{
    uint32_t t0;
    if (!started)
        return 0;
    t0 = cfg.now_ms();
    bt_port_log("bt_port: stop (within %lu ms)", (unsigned long) ms);
    power_wanted = 0;
    if (dead) {
        bt_port_log("bt_port: given up after an assert: BTstack left as it is");
        started = 0;
        idle_word = 0;
        return 0;
    }
    if (hci_ready && hci_get_state() != HCI_STATE_OFF && !host_close_at_stop) {
        if (!off_asked) {
            off_asked = 1;
            hci_power_control(HCI_POWER_OFF);
        }
        unsigned n = 0;   /* (and by polls: a clock that stands ends it too) */
        while (hci_get_state() != HCI_STATE_OFF && cfg.now_ms() - t0 < ms && n++ < ms) {
            run_once();
            if (cfg.sleep_tick)
                cfg.sleep_tick();
        }
    }
    if (bt_port_tlv_dirty())
        bt_port_log("keys: changed since the last flush, not written (the stop writes no file)");
    if (hci_ready) {
        bt_port_stop_step("HCI closed (its links ended here, no command sent)");
        hci_remove_event_handler(&hci_cb);
        hci_close();
        hci_ready = 0;
    }
    bt_port_stop_step("the firmware and the run loop let go");
    btstack_run_loop_deinit();      /* (BTstack asserts it was let go before the next start's init) */
    started = 0;
    idle_word = 0;
    bt_port_log("bt_port: stopped after %lu ms", (unsigned long) (cfg.now_ms() - t0));
    return 0;
}

int bt_port_stop_pending(void) { return 0; }

enum bt_port_state bt_port_state(void)
{
    uint8_t s;
    if (!started)
        return BT_PORT_OFF;
    if (dongle_out)
        return BT_PORT_NO_DONGLE;
    s = hci_ready ? (uint8_t) hci_get_state() : HCI_STATE_OFF;
    switch (s) {
    case HCI_STATE_WORKING: return BT_PORT_READY;
    case HCI_STATE_INITIALIZING: return BT_PORT_STARTING;
    case HCI_STATE_HALTING:
    case HCI_STATE_FALLING_ASLEEP: return BT_PORT_STOPPING;
    default: return power_wanted ? BT_PORT_STARTING : BT_PORT_IDLE;
    }
}

const char *bt_port_status(void)
{
    switch (bt_port_state()) {
    case BT_PORT_NO_DONGLE:
        snprintf(status_line, sizeof status_line, "Bluetooth: the USB dongle was pulled out. Plug it in again.");
        break;
    case BT_PORT_READY:
        snprintf(status_line, sizeof status_line, "Bluetooth ready: %s", bd_addr_to_str(pinfo.bd_addr));
        break;
    case BT_PORT_STARTING:
        snprintf(status_line, sizeof status_line, "Bluetooth starting (dongle %04x:%04x)", host.vid, host.pid);
        break;
    case BT_PORT_IDLE:
        snprintf(status_line, sizeof status_line, "Bluetooth off (dongle %04x:%04x in)", host.vid, host.pid);
        break;
    default:
        snprintf(status_line, sizeof status_line, "Bluetooth off");
        break;
    }
    return status_line;
}

const char *bt_port_problem(void) { return problem_line; }

/* (tests) the calculator's stop: no HCI command, hci_close at once; the
 * transport's requests timed as the calculator's port times them */
void bt_port_host_close_at_stop(int on) { host_close_at_stop = on; }
/* (tests) the calculator port's watchdog restart: BTstack off (its halting ends by its own timeout when the
 * dongle answers nothing), then on again by the poll, Bluetooth still wanted */
void bt_port_host_watchdog_restart(void)
{
    bt_port_log("watchdog: restarting the dongle: BTstack off (links end), then reset");
    off_asked = 1;
    hci_power_control(HCI_POWER_OFF);
}
void bt_port_host_cmd_timing(uint32_t last_ms, int failed)
{
    pinfo.cmd_last_ms = last_ms;
    if (last_ms > pinfo.cmd_max_ms)
        pinfo.cmd_max_ms = last_ms;
    if (failed)
        pinfo.cmd_failures++;
}

void bt_port_info(bt_port_info_t *out)
{
    if (out)
        *out = pinfo;
}

int bt_port_usb_active(void) { return started && !dongle_out; }
/* (the chipset's heap on the PC: nothing more than counted by bt_port_fw.c) */
void btp_mem_note(void) {}
void btp_mem_failed(uint8_t what, uint32_t bytes) { (void) what; (void) bytes; }
/* (the PC has no USB watchdog: the profiles' wish is kept for the tests) */
static int expecting;
void bt_port_expect_in(int on) { expecting = !!on; }
int bt_port_host_expect_in(void) { return expecting; }
int bt_port_owns_usb(void) { return 0; }

void bt_port_diag(char *buf, size_t size)
{
    if (buf && size)
        snprintf(buf, size, "host port: state %d (%s), power wanted %d, power-ons %lu, keys %u\n", (int) bt_port_state(),
                 bt_port_status(), power_wanted, (unsigned long) pinfo.power_ons, btp_tlv_entries());
}

const void *bt_port_transport(void) { return host.transport; }

void bt_port_tlv(const void **impl, void **context)
{
    if (impl)
        *impl = btp_tlv_impl();
    if (context)
        *context = btp_tlv_context();
}

int bt_port_tlv_dirty(void) { return btp_tlv_dirty(); }

/* (the PC: BTstack's own states; no deferred switch, its transport's start-up is the host's) */
const uint8_t *bt_port_rx_acl(unsigned i, unsigned *len)
{
    return host.rx_acl ? host.rx_acl(i, len) : NULL;
}

const uint8_t *bt_port_rx_now(unsigned *len, uint8_t *type)
{
    return host.rx_now ? host.rx_now(len, type) : NULL;
}

int bt_port_switching(void)
{
    if (!started || !hci_ready)
        return 0;
    if (power_wanted)
        return hci_get_state() != HCI_STATE_WORKING && !dongle_out ? 1 : 0;
    return hci_get_state() != HCI_STATE_OFF ? 2 : 0;
}
