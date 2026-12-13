/* nspire-bt: the calculator port of BTstack (see include/bt_port.h).
 * MAIN only. */
#include "bt_port.h"
#include "bt_port_internal.h"
#include "nspire_usb_hci.h"
#include "hci_transport_nspire_usb.h"

#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "btstack_config.h"
#include "bluetooth_company_id.h"
#include "btstack_chipset_realtek.h"
#include "btstack_debug.h"
#include "btstack_event.h"
#include "btstack_memory.h"
#include "btstack_run_loop.h"
#include "btstack_run_loop_embedded.h"
#include "btstack_tlv.h"
#include "btstack_util.h"
#include "hal_cpu.h"
#include "hal_time_ms.h"
#include "hci.h"
#include "hci_dump.h"
#ifdef ENABLE_CLASSIC
#include "classic/btstack_link_key_db_tlv.h"
#endif

#define INIT_STUCK_MS   10000u      /* INITIALIZING this long: power-cycled */
#define RETRY_MS        1000u       /* after a failed power-on */
#define INIT_FAILS_MAX  2           /* then the dongle is given up until it comes again */
#define HCI_LINES_MAX   600u        /* level-1 HCI lines per power-on */
#define CMDS_PER_POLL   1           /* HCI command requests (blocking) one bt_port_poll() makes at most */
#define FW_STEP         4096u       /* firmware file bytes one bt_port_poll() reads at most */
/* the same limits in polls (whichever comes first: with gpSP's timer
 * stopped the clock moves only in its waits) */
#define INIT_STUCK_POLLS 1200u
#define RETRY_POLLS      60u

static bt_port_config_t cfg;
static int started, hci_ready, power_wanted, stop_pending, start_failed;
static char data_dir[128], keys_path[200];
static char status_line[224], problem_line[192];
static btstack_packet_callback_registration_t hci_cb;
static bt_port_info_t pinfo;

/* power state machine */
static uint32_t seen_gen, powered_gen, retry_at, init_since, polls, retry_poll, init_poll;
static uint8_t off_asked, last_hci_state = 0xFF, init_fails, retry_set;
static uint8_t rtk_fallback_pid_tried, version_reread, gave_up;
static uint32_t fw_read_for;        /* the power-on the firmware files were read for */
static int off_deferred;            /* Bluetooth asked off during a start-up: applied when it is over */
/* (r19-bt) the firmware files read once, at bt_port_start before the USB driver is registered, and kept
 * until the stop: no bring-up (a plug-in, a switch, the watchdog's restart) reads a file. Two hardware
 * freezes stopped in the read that began right after a dongle's attach on a hub with a USB drive. */
static uint8_t fw_kept;
static uint32_t fw_read_t0, fw_read_polls;
static uint8_t fw_reading;
static uint16_t rtk_pid;            /* Realtek's product id for the chipset table, 0: none */

/* firmware upload as seen on the wire */
static uint32_t fw_cmds, fw_bytes, hci_lines;
static uint8_t fw_last_ok, fw_rom_read;

/* the dongle watchdog (bt_port_expect_in) */
#define WD_OUT_MS      2000u        /* an ACL OUT transfer out this long with no OUT completion */
#define WD_CMD_MS      3000u        /* an HCI command request went out, no event since */
/* ... while a page (Create Connection) is out, or for Inquiry Cancel and Create Connection Cancel: a
 * Realtek controller may hold its answer until the page ends (its page timeout, 5.12 s): a hardware log
 * had an Inquiry Cancel sent 1 ms into such a page get no answer for 3 s, the watchdog restart the dongle
 * and every attempt with it; the dongle answered at once after */
#define WD_CMD_PAGE_MS 6500u
#define WD_QUIET_MS    3000u        /* nothing in while a controller streams: the dongle is asked */
#define WD_EXPLORE_MS  3000u        /* the OS's hub explore flag set this long: nothing behind it answers */
#define WD_MIN_POLLS   20u          /* and each with this many polls (each with the host's interrupt window) */
#define WD_MAX_POLLS   3000u        /* or this many polls alone (gpSP's clock stopped) */
static uint8_t expect_in;           /* the host: a steady flow from the dongle is expected */
static uint8_t wd_recovering;       /* BTstack being restarted by the watchdog */
static uint8_t wd_probe_done, wd_probing;
static uint32_t wd_gen;             /* the dongle the watchdog fired on (one restart a plug-in) */
static uint32_t wd_t0, wd_poll0, wd_probe_t;
static uint32_t gone_t, gone_poll;  /* the dongle went: BTstack off how long after (the log) */

/* Bluetooth's heap: now, peak, the last allocation that failed */
static uint32_t mem_peak, mem_fail_bytes;
static uint8_t mem_fail_what, mem_fail_new;

static uint32_t mem_now(void)
{
    return nusb_hci_info()->ram + btp_fw_ram() + btp_fw_heap_bytes();
}

void btp_mem_note(void)
{
    uint32_t n = mem_now();
    if (n > mem_peak)
        mem_peak = n;
}

void btp_mem_failed(uint8_t what, uint32_t bytes)
{
    static const char *const names[] = { "?", "the USB transfer slots", "the USB rings", "the firmware's copy",
                                         "the chipset's buffer" };
    mem_fail_what = what;
    mem_fail_bytes = bytes;
    mem_fail_new = 1;
    bt_port_log("memory: no %lu bytes for %s (Bluetooth holds %lu, its peak %lu)", (unsigned long) bytes,
                names[what < 5 ? what : 0], (unsigned long) mem_now(), (unsigned long) mem_peak);
}

static void give_up(uint32_t gen, const char *why);
/* a failed allocation of the dongle's (its rings, its firmware): given up */
static int mem_give_up(uint32_t gen)
{
    char w[100];
    if (!mem_fail_new)
        return 0;
    mem_fail_new = 0;
    if (mem_fail_what < BTP_MEM_RINGS)
        return 0;
    snprintf(w, sizeof w, "not enough memory for the dongle%s (%lu KB)",
             mem_fail_what >= BTP_MEM_FIRMWARE ? "'s firmware" : "", (unsigned long) ((mem_fail_bytes + 1023) / 1024));
    give_up(gen, w);
    return 1;
}

/* ---- BTstack's platform hooks --------------------------------------------- */

uint32_t hal_time_ms(void)
{
    return cfg.now_ms ? cfg.now_ms() : 0;
}

/* The embedded run loop's critical section and idle: the port is polled,
 * never sleeps, and leaves the CPU's interrupt mask as the host has it. */
void hal_cpu_disable_irqs(void) {}
void hal_cpu_enable_irqs(void) {}
void hal_cpu_enable_irqs_and_sleep(void) {}

/* ---- BTstack's asserts: given up, never a hang ----------------------------- */

#if defined(__arm__) && !defined(NUSB_OS_TEST)
/* newlib's setjmp.o names the ARM EHABI personality routine (its unwind
 * table entry): satisfied here, so libgcc's C++ unwinder (VFP save/restore
 * code an ARM926 has no use for, ~3 KB) is not linked for it. Weak: a
 * program that unwinds for real gets libgcc's. Nothing is ever unwound. */
void __aeabi_unwind_cpp_pr0(void) __attribute__((weak));
void __aeabi_unwind_cpp_pr0(void) {}
#endif

static jmp_buf *guard;              /* the innermost bt_port_guard_push() */
static int dead;                    /* an assert fired: BTstack is not called again */

jmp_buf *bt_port_guard_push(jmp_buf *jb)
{
    jmp_buf *prev = guard;
    guard = jb;
    return prev;
}

void bt_port_guard_pop(jmp_buf *prev)
{
    guard = prev;
}

int bt_port_dead(void)
{
    return dead;
}

#ifdef NUSB_OS_TEST
/* the tests go on in the same process: BTstack set up from nothing again */
void bt_port_test_revive(void);
void bt_port_test_revive(void)
{
    dead = 0;
    guard = NULL;
    btstack_run_loop_deinit();
    nusb_hci_refuse(0);
}
#endif

/* btstack_assert (config/btstack_config.h). The dongle given up as a
 * misbehaving one is (its pipes closed by MAIN, no other one taken, no
 * command), BTstack never called again in this run, then back to the
 * innermost guard; with none, the host's fatal hook; if that returns (or
 * there is none), back into BTstack (best effort: its call ends, the port
 * calls it no more). No file is written here. */
void bt_port_assert_failed(const char *file, unsigned line)
{
    const char *b = strrchr(file, '/');
    jmp_buf *g = guard;
    b = b ? b + 1 : file;
    bt_port_log("ASSERT FAILED in BTstack: %s:%u: Bluetooth stopped for this run", file, line);
    if (!dead) {
        dead = 1;
        hci_ready = 0;              /* (every BTstack call of the port's needs it) */
        power_wanted = 0;
        snprintf(problem_line, sizeof problem_line, "Bluetooth stopped: an internal check failed (%s:%u)", b, line);
        hci_transport_nspire_usb_gate(1);
        nusb_hci_refuse(1);
        nusb_hci_give_up(nusb_hci_generation());
        nusb_hci_idle_clear();
    }
    if (g)
        longjmp(*g, 1);
    if (cfg.fatal)
        cfg.fatal(problem_line);
}

/* ---- the log's view of HCI (hci_dump) --------------------------------------- */

static const char *cmd_name(uint16_t op)
{
    switch (op) {
    case 0x0c03: return "Reset";
    case 0x1001: return "Read Local Version";
    case 0x1002: return "Read Local Commands";
    case 0x1003: return "Read Local Features";
    case 0x1005: return "Read Buffer Size";
    case 0x1009: return "Read BD_ADDR";
    case 0x0c01: return "Set Event Mask";
    case 0x0401: return "Inquiry";
    case 0x0419: return "Remote Name Request";
    case 0x0405: return "Create Connection";
    case 0x0c1a: return "Write Scan Enable";
    case 0x0c56: return "Write Simple Pairing Mode";
    case 0x200b: return "LE Set Scan Parameters";
    case 0x200c: return "LE Set Scan Enable";
    case 0x200d: return "LE Create Connection";
    case 0x200e: return "LE Create Connection Cancel";
    case 0x2019: return "LE Start Encryption";
    case 0x2025: return "LE Read Local P-256 Public Key";
    case 0x2026: return "LE Generate DHKey";
    case 0xfc61: return "Realtek Read Card Info";
    case 0xfc6d: return "Realtek Read ROM Version";
    case 0xfc20: return "Realtek Download";
    default: return "";
    }
}

static void hci_line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void hci_line(const char *fmt, ...)
{
    va_list ap;
    if (cfg.log_level < 1)
        return;
    if (hci_lines >= HCI_LINES_MAX) {
        if (hci_lines++ == HCI_LINES_MAX)
            bt_port_log("hci: %u lines this power-on, no more of them logged", HCI_LINES_MAX);
        return;
    }
    hci_lines++;
    va_start(ap, fmt);
    btp_log_v(fmt, ap);
    va_end(ap);
}

/* r19-bt: an LE Secure Connections pairing runs dozens of LE Encrypt and LE
 * Rand commands (every AES of its CMACs is the dongle's): the first of each
 * is logged, the rest only counted, so the pairing's own lines stay in the
 * log's kept window */
static int quiet_op(uint16_t op)
{
    static uint8_t seen[2];
    unsigned i = op == 0x2017 ? 0 : op == 0x2018 ? 1 : 2;
    if (i == 2)
        return 0;
    if (seen[i] < 255)
        seen[i]++;
    return seen[i] > 2;                     /* (a command and its completion: logged once) */
}

/* (the watchdog's: a page out, the last command sent) */
static uint8_t page_out;
static uint16_t last_cmd_op;
static void track_packet(uint8_t type, uint8_t in, const uint8_t *p, uint16_t len)
{
    if (type == HCI_COMMAND_DATA_PACKET && !in && len >= 2) {
        last_cmd_op = little_endian_read_16(p, 0);
        if (last_cmd_op == 0x0405)
            page_out = 1;
    } else if (type == HCI_EVENT_PACKET && in && len >= 2) {
        if (p[0] == HCI_EVENT_CONNECTION_COMPLETE)
            page_out = 0;
        else if (p[0] == HCI_EVENT_COMMAND_STATUS && len >= 6 && p[2] && little_endian_read_16(p, 4) == 0x0405)
            page_out = 0;
    }
}

static void dump_packet(uint8_t type, uint8_t in, uint8_t *p, uint16_t len)
{
    track_packet(type, in, p, len);
    if (type == HCI_COMMAND_DATA_PACKET && !in && len >= 3) {
        uint16_t op = little_endian_read_16(p, 0);
        if (quiet_op(op))
            return;
        if (op == 0xFC20) {
            if (!fw_cmds)
                bt_port_start_step("the firmware upload (Realtek Download commands, one a poll)");
            else if (len > 3 && (p[3] & 0x80))
                bt_port_start_step("the firmware upload's last command");
            fw_cmds++;
            fw_bytes += len > 4 ? len - 4u : 0;
            if (fw_cmds == 1 || (len > 3 && (p[3] & 0x80)))
                hci_line("hci > Realtek Download #%lu index %02x, %u bytes%s", (unsigned long) fw_cmds, p[3],
                         len - 4u, (p[3] & 0x80) ? " (the last)" : "");
            return;
        }
        hci_line("hci > %04x %s (%u)", op, cmd_name(op), p[2]);
        return;
    }
    if (type == HCI_EVENT_PACKET && in && len >= 2) {
        static uint32_t ev_seen[4];
        switch (p[0]) {
        case HCI_EVENT_COMMAND_COMPLETE:
            if (len >= 6) {
                uint16_t op = little_endian_read_16(p, 3);
                if (op == 0xFC20) {
                    fw_last_ok = p[5] == 0;
                    if (p[5] || (len >= 7 && (p[6] & 0x80)))
                        hci_line("hci < Realtek Download done, status %02x", p[5]);
                    return;
                }
                if (op == 0xFC6D)
                    fw_rom_read = 1;
                if ((op == 0x2017 || op == 0x2018) && quiet_op(op) && !p[5])
                    return;
                hci_line("hci < complete %04x %s: status %02x", op, cmd_name(op), p[5]);
            }
            return;
        case HCI_EVENT_COMMAND_STATUS:
            if (len >= 6)
                hci_line("hci < status %04x %s: %02x", little_endian_read_16(p, 4),
                         cmd_name(little_endian_read_16(p, 4)), p[2]);
            return;
        case HCI_EVENT_NUMBER_OF_COMPLETED_PACKETS:
            return;
        case HCI_EVENT_INQUIRY_RESULT:
        case HCI_EVENT_INQUIRY_RESULT_WITH_RSSI:
        case HCI_EVENT_EXTENDED_INQUIRY_RESPONSE:
            if (++ev_seen[0] <= 8 || cfg.log_level >= 2)
                hci_line("hci < inquiry result (%02x, %u bytes)%s", p[0], len, ev_seen[0] == 8 ? " (more not logged)" : "");
            return;
        case HCI_EVENT_LE_META: {
            uint8_t subevent = len > 2 ? p[2] : 0;
            if (subevent == HCI_SUBEVENT_LE_ADVERTISING_REPORT || subevent == HCI_SUBEVENT_LE_DIRECT_ADVERTISING_REPORT ||
                subevent == HCI_SUBEVENT_LE_EXTENDED_ADVERTISING_REPORT) {
                if (++ev_seen[1] <= 8 || cfg.log_level >= 2)
                    hci_line("hci < LE event %02x (%u bytes)%s", subevent, len,
                             ev_seen[1] == 8 ? " (more advertising reports not logged)" : "");
            } else {
                hci_line("hci < LE event %02x (%u bytes)", subevent, len);
            }
            return;
        }
        default:
            hci_line("hci < event %02x (%u bytes)", p[0], len);
            return;
        }
    }
    if (type == HCI_ACL_DATA_PACKET && cfg.log_level >= 2 && len >= 4)
        hci_line("hci %c acl %03x, %u bytes", in ? '<' : '>', little_endian_read_16(p, 0) & 0xFFF, len - 4u);
}

static void dump_message(int level, const char *format, va_list ap)
{
    char line[112];
    if (level == HCI_DUMP_LOG_LEVEL_DEBUG)
        return;
    if (level == HCI_DUMP_LOG_LEVEL_INFO && cfg.log_level < 1)
        return;
    vsnprintf(line, sizeof line, format, ap);
    bt_port_log("btstack%s: %s", level == HCI_DUMP_LOG_LEVEL_ERROR ? " ERROR" : "", line);
}

static void dump_reset(void) {}

static const hci_dump_t dump = { &dump_reset, &dump_packet, &dump_message };

/* ---- chipsets ---------------------------------------------------------------- */

static btstack_chipset_result_t none_next(uint8_t *buf)
{
    UNUSED(buf);
    return BTSTACK_CHIPSET_DONE;
}
static const btstack_chipset_t chipset_none = { "none", NULL, &none_next, NULL, NULL };

static void setup_for_power_on(void)
{
    const struct nusb_hci_info *u = nusb_hci_info();
    uint16_t pid = rtk_pid ? rtk_pid : btp_realtek_pid_for(u->vid, u->pid);
    rtk_pid = pid;
    fw_cmds = fw_bytes = 0;
    fw_last_ok = fw_rom_read = 0;
    version_reread = 0;
    hci_lines = 0;
    btp_fw_reset();
    {
        uint32_t n = btp_fw_drop_leftover();
        if (n)
            bt_port_log("firmware: the last upload was cut short: its %lu-byte patch buffer freed", (unsigned long) n);
    }
    pinfo.firmware = 0;
    pinfo.firmware_bytes = 0;
    pinfo.have_addr = 0;
    hci_add_event_handler(&hci_cb);
    hci_enable_custom_pre_init();
    if (pid) {
        btstack_chipset_realtek_set_firmware_folder_path(data_dir);
        btstack_chipset_realtek_set_config_folder_path(data_dir);
        btstack_chipset_realtek_set_product_id(pid);
        hci_set_chipset(btstack_chipset_realtek_instance());
        pinfo.chipset = 1;
        bt_port_log("chipset: Realtek (the firmware table's product id %04x); firmware from %s", pid, data_dir);
    } else {
        hci_set_chipset(&chipset_none);
        pinfo.chipset = 0;
        bt_port_log("chipset: none needed for %04x:%04x", u->vid, u->pid);
    }
#ifdef ENABLE_CLASSIC
    hci_set_link_key_db(btstack_link_key_db_tlv_get_instance((const btstack_tlv_t *) btp_tlv_impl(),
                                                              btp_tlv_context()));
#endif
}

static void give_up(uint32_t gen, const char *why);

/* ---- BTstack's events ------------------------------------------------------- */

static const char *state_name(uint8_t s)
{
    switch (s) {
    case HCI_STATE_OFF: return "OFF";
    case HCI_STATE_INITIALIZING: return "INITIALIZING";
    case HCI_STATE_WORKING: return "WORKING";
    case HCI_STATE_HALTING: return "HALTING";
    case HCI_STATE_SLEEPING: return "SLEEPING";
    case HCI_STATE_FALLING_ASLEEP: return "FALLING_ASLEEP";
    default: return "?";
    }
}

static void firmware_verdict(void)
{
    const struct btp_fw_note *fw = btp_fw_last(0);
    if (!pinfo.chipset)
        return;
    if (fw_cmds && fw_last_ok) {
        pinfo.firmware = 1;
        pinfo.firmware_bytes = fw_bytes;
        bt_port_log("firmware: uploaded, %lu bytes in %lu commands", (unsigned long) fw_bytes, (unsigned long) fw_cmds);
    } else if (fw_cmds) {
        pinfo.firmware = 4;
        snprintf(problem_line, sizeof problem_line, "the firmware upload failed (%lu commands)", (unsigned long) fw_cmds);
        bt_port_log("firmware: %s", problem_line);
    } else if (!btp_fw_opens()) {
        pinfo.firmware = 2;
        bt_port_log("firmware: already running (the chip's version says so): nothing uploaded");
    } else if (fw->size < 0) {
        pinfo.firmware = 3;
        snprintf(problem_line, sizeof problem_line, "firmware file missing: %s", fw->path);
        bt_port_log("firmware: %s (the dongle runs on its ROM code)", problem_line);
    } else {
        pinfo.firmware = 4;
        snprintf(problem_line, sizeof problem_line, "firmware file not accepted: %s", fw->path);
        bt_port_log("firmware: %s (the dongle runs on its ROM code)", problem_line);
    }
}

static void on_event(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    UNUSED(channel);
    if (packet_type != HCI_EVENT_PACKET || size < 2 || dead)
        return;                     /* (dead: BTstack ending the call an assert returned into) */
    switch (hci_event_packet_get_type(packet)) {
    case BTSTACK_EVENT_STATE: {
        uint8_t s = btstack_event_state_get_state(packet);
        bt_port_log("hci: state %s", state_name(s));
        if (s == HCI_STATE_WORKING) {
            bd_addr_t a;
            gap_local_bd_addr(a);
            memcpy(pinfo.bd_addr, a, 6);
            pinfo.have_addr = 1;
            init_fails = 0;
            if (!fw_kept)
                btp_fw_unload();    /* (the upload is over; whatever is left of the copies) */
            firmware_verdict();
            if (pinfo.firmware != 3 && pinfo.firmware != 4)
                problem_line[0] = 0;
            if (pinfo.firmware == 4) {
                char w[sizeof problem_line];
                snprintf(w, sizeof w, "%s", problem_line);
                give_up(powered_gen, w);
                break;
            }
            bt_port_log("ready: BD_ADDR %s, HCI %u rev %04x, LMP %u sub %04x, manufacturer %u", bd_addr_to_str(a),
                        pinfo.hci_version, pinfo.hci_revision, pinfo.lmp_version, pinfo.lmp_subversion,
                        pinfo.manufacturer);
            if (wd_recovering) {
                wd_recovering = 0;
                pinfo.hung = 0;
                pinfo.recoveries++;
                nusb_hci_suspect(powered_gen, 0);   /* (working again: a second dongle does not take over) */
                bt_port_log("watchdog: the dongle is back %lu ms after it (%lu polls), firmware %s",
                            (unsigned long) (hal_time_ms() - wd_t0), (unsigned long) (polls - wd_poll0),
                            pinfo.firmware == 1 ? "uploaded again" : pinfo.firmware == 2 ? "still in" : "-");
            }
            /* BTstack read the version before the firmware went in: read it
             * once more, so the log shows what runs now */
            version_reread = pinfo.chipset ? 1 : 0;
        }
        break;
    }
    case BTSTACK_EVENT_POWERON_FAILED:
        bt_port_log("hci: power on failed (the dongle was not ready)");
        break;
    case HCI_EVENT_HARDWARE_ERROR:
        bt_port_log("hci: the controller reports a hardware error %02x", size > 2 ? packet[2] : 0);
        break;
    case HCI_EVENT_COMMAND_COMPLETE:
        if (hci_event_command_complete_get_command_opcode(packet) == HCI_OPCODE_HCI_READ_LOCAL_VERSION_INFORMATION &&
            wd_probing) {
            wd_probing = 0;
            bt_port_log("watchdog: the dongle answered in %lu ms (status %02x): the controller is quiet, not it",
                        (unsigned long) (hal_time_ms() - wd_probe_t), size > 5 ? packet[5] : 0xFF);
            break;
        }
        if (hci_event_command_complete_get_command_opcode(packet) == HCI_OPCODE_HCI_READ_LOCAL_VERSION_INFORMATION &&
            size >= 14 && packet[5] == 0) {
            pinfo.hci_version = packet[6];
            pinfo.hci_revision = little_endian_read_16(packet, 7);
            pinfo.lmp_version = packet[9];
            pinfo.manufacturer = little_endian_read_16(packet, 10);
            pinfo.lmp_subversion = little_endian_read_16(packet, 12);
            bt_port_log("chip: HCI version %u revision %04x, LMP version %u subversion %04x, manufacturer %u%s",
                        pinfo.hci_version, pinfo.hci_revision, pinfo.lmp_version, pinfo.lmp_subversion,
                        pinfo.manufacturer, pinfo.manufacturer == BLUETOOTH_COMPANY_ID_REALTEK_SEMICONDUCTOR_CORPORATION
                        ? " (Realtek)" : pinfo.manufacturer == BLUETOOTH_COMPANY_ID_CAMBRIDGE_SILICON_RADIO
                        ? " (CSR)" : pinfo.manufacturer == BLUETOOTH_COMPANY_ID_BROADCOM_CORPORATION
                        ? " (Broadcom)" : "");
            /* A Realtek chip under an id no table knows, still on its ROM code
             * (LMP subversion 8761 = the RTL8761B family): its firmware once,
             * by the reference id, after a power cycle. */
            if (!pinfo.chipset && !rtk_fallback_pid_tried &&
                pinfo.manufacturer == BLUETOOTH_COMPANY_ID_REALTEK_SEMICONDUCTOR_CORPORATION &&
                pinfo.lmp_subversion == 0x8761) {
                rtk_fallback_pid_tried = 1;
                rtk_pid = 0x8771;
                bt_port_log("chip: a Realtek RTL8761B under an unknown id: power cycle to upload its firmware");
                off_asked = 1;
                hci_power_control(HCI_POWER_OFF);
            }
        }
        break;
    default:
        break;
    }
}

/* ---- start / poll / stop ------------------------------------------------------- */

static void usb_log(const char *line)
{
    btp_log_line(line);
}

/* The switch file <data_dir>/bt_port.cfg.tns, read once at the start (a
 * text file sent to the calculator; lines key=value, # for a comment), so
 * one hardware run can try the other way without a rebuild:
 *   requeue=main|callback     bulk IN queued again by MAIN (default) or
 *                             from its completion (+ the OUT chain there)
 *   out=handover|main         MAIN's OUT packets go from the next IN
 *                             completion while IN flows (default), or
 *                             from MAIN at once
 *   intr_recover=on|off       the event pipe reopened after errors
 *   log_level=0|1|2           instead of the host's */
static void read_switches(struct nusb_hci_config *u)
{
    char path[sizeof data_dir + 20], buf[256], *line, *next;
    FILE *f;
    size_t n;
    snprintf(path, sizeof path, "%s/bt_port.cfg.tns", data_dir);
    f = fopen(path, "rb");
    n = 0;
    if (f) {
        n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
    }
    buf[n] = 0;
    for (line = buf; *line; line = next) {
        char *v, *e;
        next = line + strcspn(line, "\r\n");
        if (*next)
            *next++ = 0;
        line += strspn(line, " \t");
        if (!*line || *line == '#')
            continue;
        v = strchr(line, '=');
        if (v) {
            *v++ = 0;
            v += strspn(v, " \t");
            for (e = v + strlen(v); e > v && (e[-1] == ' ' || e[-1] == '\t'); )
                *--e = 0;
            for (e = line + strlen(line); e > line && (e[-1] == ' ' || e[-1] == '\t'); )
                *--e = 0;
        }
        if (v && !strcmp(line, "requeue") && (!strcmp(v, "main") || !strcmp(v, "callback")))
            u->requeue_in_callback = !strcmp(v, "callback");
        else if (v && !strcmp(line, "out") && (!strcmp(v, "handover") || !strcmp(v, "main")))
            u->out_from_main = !strcmp(v, "main");
        else if (v && !strcmp(line, "intr_recover") && (!strcmp(v, "on") || !strcmp(v, "off")))
            u->no_intr_recover = !strcmp(v, "off");
        else if (v && !strcmp(line, "log_level") && *v >= '0' && *v <= '2' && !v[1])
            cfg.log_level = (uint8_t) (*v - '0');
        else
            bt_port_log("config: \"%s\" not understood: ignored", line);
    }
    bt_port_log("config%s %s: requeue=%s out=%s intr_recover=%s log_level=%u", f ? "" : " (none)", path,
                u->requeue_in_callback ? "callback" : "main", u->out_from_main ? "main" : "handover",
                u->no_intr_recover ? "off" : "on", cfg.log_level);
}

static void make_dirs(const char *dir)
{
    char p[sizeof data_dir];
    size_t i;
    snprintf(p, sizeof p, "%s", dir);
    for (i = 1; p[i]; i++)
        if (p[i] == '/') {
            p[i] = 0;
            mkdir(p, 0755);
            p[i] = '/';
        }
    mkdir(p, 0755);
}

int bt_port_start(const bt_port_config_t *c)
{
    struct nusb_hci_config u;
    int r;
    if (started)
        return 0;
    if (!c || !c->now_ms)
        return -1;
    if (dead) {
        /* BTstack failed a check in this run: it is not set up again */
        start_failed = 1;
        return -4;
    }
    if (stop_pending && nusb_hci_stop_pending()) {
        /* the last stop said -1: its attach is still inside the OS; a new
         * run would take its memory and its dongle (refused until it is out) */
        snprintf(problem_line, sizeof problem_line, "the last stop is still pending (a USB callback in the OS)");
        start_failed = 1;
        return -3;
    }
    cfg = *c;
    snprintf(data_dir, sizeof data_dir, "%s", cfg.data_dir ? cfg.data_dir : "/documents/zgpSP_files/bt");
    while (strlen(data_dir) > 1 && data_dir[strlen(data_dir) - 1] == '/')
        data_dir[strlen(data_dir) - 1] = 0;
    snprintf(keys_path, sizeof keys_path, "%s/%s", data_dir, cfg.keys_name ? cfg.keys_name : "bt_keys.dat.tns");
    btp_log_setup(cfg.now_ms, cfg.log_hook);
    btp_log_step_hook(cfg.stop_step);
    memset(&pinfo, 0, sizeof pinfo);
    problem_line[0] = 0;
    seen_gen = powered_gen = 0;
    off_asked = 0;
    last_hci_state = 0xFF;
    init_fails = 0;
    retry_set = 0;
    rtk_pid = 0;
    rtk_fallback_pid_tried = 0;
    power_wanted = 0;
    stop_pending = 0;
    gave_up = 0;
    fw_read_for = 0;
    off_deferred = 0;
    fw_reading = 0;
    expect_in = wd_recovering = wd_probe_done = wd_probing = 0;
    wd_gen = 0;
    gone_t = 0;
    hci_transport_nspire_usb_gate(0);
    hci_transport_nspire_usb_budget(~0u);
    bt_port_log("bt_port: start (API %d, BTstack %s, log level %u, data %s)", BT_PORT_API, "v1.8.3",
                cfg.log_level, data_dir);

    make_dirs(data_dir);
    btp_tlv_init();
    btp_tlv_on_dirty = nusb_hci_wake;
    r = btp_tlv_load(keys_path);
    if (r < 0)
        bt_port_log("keys: %s is damaged (error %d): starting with no pairings", keys_path, r);
    else
        bt_port_log("keys: %d entries from %s", r, keys_path);

    memset(&u, 0, sizeof u);
    u.sleep_tick = cfg.sleep_tick;
    u.log = usb_log;
    u.now_ms = cfg.now_ms;
    u.step = bt_port_stop_step;     /* (its stop's steps: marked before each) */
    u.start_step = bt_port_start_step;  /* (and its first look at a dongle's) */
    /* (r19-bt) nothing asked of a dongle in its first 1.5 s: three unclean runs stopped within 0.1-1 s of an
     * attach behind a hub, MAIN's first requests (and a file write of gpSP's) within 5 ms of it; good
     * bring-ups came later after the attach. The OS's USB task gets that time for its own setup first. */
    u.settle_ms = 1500;
    read_switches(&u);
    mem_peak = mem_fail_bytes = 0;
    mem_fail_what = mem_fail_new = 0;
    /* the firmware files, once, here: no dongle can be attached to a driver not yet registered */
    fw_kept = 0;
    {
        const char *cf = NULL, *ff = btp_realtek_files(0x8771, &cf);
        uint32_t t0 = cfg.now_ms();
        unsigned n = 0;
        if (ff) {
            bt_port_start_step("the firmware files read once (file I/O at the start, before the USB driver)");
            btp_fw_load_begin(data_dir, ff, cf);
            while (!btp_fw_load_step(FW_STEP) && n++ < 256)
                ;
            fw_kept = 1;            /* (missing ones too: kept as missing, no file I/O later either) */
            btp_fw_keep(1);
            bt_port_log("firmware: %lu bytes in RAM for every bring-up, read in %lu ms", (unsigned long) btp_fw_ram(),
                        (unsigned long) (cfg.now_ms() - t0));
        }
    }
    r = nusb_hci_start(&u);
    if (r < 0 && nusb_hci_info()->nomem_bytes) {
        btp_mem_failed(BTP_MEM_SLOTS, nusb_hci_info()->nomem_bytes);
        mem_fail_new = 0;
        snprintf(problem_line, sizeof problem_line, "not enough memory for Bluetooth (%lu KB)",
                 (unsigned long) ((nusb_hci_info()->nomem_bytes + 1023) / 1024));
        bt_port_log("usb: driver not registered: %s", problem_line);
        start_failed = 1;
        return -2;
    }
    btp_mem_note();
    if (r < 0) {
        snprintf(problem_line, sizeof problem_line, "USB: %s", nusb_hci_problem());
        bt_port_log("usb: driver not registered: %s", nusb_hci_problem());
        start_failed = 1;
        return -2;
    }
    start_failed = 0;
    bt_port_log("usb: driver registered (OS answer %ld); plug the dongle in (unplug and replug it if it was in)",
                (long) nusb_hci_info()->os_register_result);
    if (cfg.keep_usb_awake) {
        nusb_hci_set_awake(1);
        bt_port_log("usb: keep the OS's USB awake: %s",
                    nusb_hci_info()->awake == 0xFF ? "not this OS (nothing changed)" : "on");
    }

    started = 1;                    /* (the stop must work from here on) */
    {
        jmp_buf jb, *prev = bt_port_guard_push(&jb);
        if (setjmp(jb)) {
            bt_port_guard_pop(prev);
            return -5;              /* an assert of BTstack's in its set-up */
        }
        btstack_memory_init();
        btstack_run_loop_init(btstack_run_loop_embedded_get_instance());
        hci_dump_init(&dump);
        hci_dump_enable_packet_log(true);
        btstack_tlv_set_instance((const btstack_tlv_t *) btp_tlv_impl(), btp_tlv_context());
        if (!cfg.no_hci_init) {
            hci_init(hci_transport_nspire_usb_instance(), NULL);
            hci_ready = 1;
        } else {
            hci_ready = 0;
        }
        bt_port_guard_pop(prev);
    }
    hci_cb.callback = &on_event;
    return 0;
}

void bt_port_power(int on)
{
    if (!started || dead)
        return;
    if (on && cfg.no_hci_init)
        hci_ready = 1;              /* the host has called hci_init by now */
    if (!!on != power_wanted)
        bt_port_log("bt_port: Bluetooth %s (asked)", on ? "on" : "off");
    power_wanted = !!on;
    if (on) {
        init_fails = 0;
        retry_set = 0;
    }
}

/* The dongle misbehaves: given up cleanly. No HCI command from here on,
 * BTstack off (INITIALIZING: at once; WORKING: BTstack's own 1 s watchdog
 * ends its halting, as nothing can be sent), the dongle's pipes closed and
 * left alone until it is plugged in again (a new attach: a new chance). */
static void give_up(uint32_t gen, const char *why)
{
    if (gave_up)
        return;
    if (!gen || gen != nusb_hci_generation()) {
        /* decided for a dongle that another one replaced inside an OS call
         * since (a hub's brown-out recovery): that one is not touched */
        bt_port_log("bt_port: not given up (%s): the dongle changed meanwhile", why);
        return;
    }
    gave_up = 1;
    snprintf(problem_line, sizeof problem_line, "%s", why);
    bt_port_log("bt_port: GIVING UP on the dongle: %s (BTstack off; replug the dongle to try again)", why);
    hci_transport_nspire_usb_gate(1);
    nusb_hci_give_up(gen);
    if (hci_ready && hci_get_state() != HCI_STATE_OFF && !off_asked) {
        off_asked = 1;
        hci_power_control(HCI_POWER_OFF);
    }
}

/* A failed start-up (stuck, or a command of it failed): power cycle, and
 * after INIT_FAILS_MAX of them give up. */
static void init_failed(uint32_t t, uint32_t gen, const char *why)
{
    char w[120];
    if (wd_recovering) {
        /* the watchdog's restart had its one try */
        wd_recovering = 0;
        pinfo.hung = 2;
        pinfo.init_failures++;
        bt_port_log("watchdog: the restart failed %lu ms after it: %s", (unsigned long) (t - wd_t0), why);
        give_up(gen, "the dongle stopped answering: replug it");
        return;
    }
    init_fails++;
    pinfo.init_failures++;
    bt_port_log("bt_port: the dongle's start-up failed (%s; failure %u)%s", why, init_fails,
                init_fails >= INIT_FAILS_MAX ? "" : ": power cycle");
    if (init_fails >= INIT_FAILS_MAX) {
        snprintf(w, sizeof w, "the dongle's start-up failed %u times (%s)", init_fails, why);
        give_up(gen, w);
        return;
    }
    off_asked = 1;
    hci_power_control(HCI_POWER_OFF);
    retry_at = t + RETRY_MS;
    retry_poll = polls;
    retry_set = 1;
}


/* ---- the dongle watchdog ---------------------------------------------------- */

void bt_port_expect_in(int on)
{
    expect_in = (uint8_t) !!on;
}

/* past a limit by time with enough polls (each with the host's interrupt
 * window), or by polls alone (the clock stopped) */
static int over(uint32_t ms, uint32_t n, uint32_t limit)
{
    return (ms >= limit && n >= WD_MIN_POLLS) || n >= WD_MAX_POLLS;
}

static int explore_stuck(const struct nusb_hci_health *h)
{
    return h->explore == 1 && over(h->explore_ms, h->explore_polls, WD_EXPLORE_MS);
}

/* The dongle is hung: no command to it, the stuck OUT aborted, BTstack off
 * (its links end: the profiles see them go), then a restart once a plug-in
 * (not when its OUT could not be taken back, nor while the OS's hub explore
 * is stuck: nothing behind that hub answers until the port starts over),
 * else given up ("replug it"). */
static void wd_fire(uint32_t t, uint32_t gen, const char *why, const struct nusb_hci_health *h)
{
    int r = 0, again;
    pinfo.watchdog_fires++;
    wd_t0 = t;
    wd_poll0 = polls;
    wd_probing = 0;
    bt_port_log("watchdog: the dongle stopped answering: %s", why);
    bt_port_log("watchdog: in quiet %lu ms/%lu polls, OUT out %lu ms, cmd waiting %lu ms, hub explore %s %lu ms",
                (unsigned long) h->in_quiet_ms, (unsigned long) h->in_quiet_polls,
                (unsigned long) (h->out_waiting ? h->out_wait_ms : 0), (unsigned long) (h->cmd_waiting ? h->cmd_wait_ms : 0),
                h->explore < 0 ? "?" : h->explore ? "set" : "idle", (unsigned long) h->explore_ms);
    hci_transport_nspire_usb_gate(1);   /* no command to it from here (nor ACL) */
    if (h->out_waiting) {
        r = nusb_hci_unstick_out(gen);
        bt_port_log("watchdog: the stuck ACL OUT aborted: %s", r == 0 ? "it called back" : r == -1 ?
                    "it did NOT call back (the OS keeps it)" : "the dongle went meanwhile");
    }
    if (r == -2 || nusb_hci_generation() != gen) {
        /* pulled out, or another dongle took over inside the abort (a hub's
         * brown-out recovery): the detach's or the new one's own way (the
         * next poll sees the generation change and opens the gate) */
        bt_port_log("watchdog: the dongle changed during the abort: nothing more done to it");
        return;
    }
    nusb_hci_suspect(gen, 1);           /* (a new offer of a dongle takes over from it) */
    again = wd_gen != gen && r == 0 && !explore_stuck(h);
    wd_gen = gen;
    if (!again) {
        bt_port_log("watchdog: no restart (%s): given up", r ? "its OUT transfer is still the OS's" :
                    explore_stuck(h) ? "the OS's hub explore is stuck" : "it was restarted once since it came");
        pinfo.hung = 2;
        wd_recovering = 0;
        give_up(gen, "the dongle stopped answering: replug it");
        return;
    }
    pinfo.hung = 1;
    wd_recovering = 1;
    init_fails = INIT_FAILS_MAX - 1;    /* the restart has one try */
    bt_port_log("watchdog: restarting the dongle: BTstack off (links end), then reset%s",
                pinfo.chipset ? " (+ firmware if lost)" : "");
    off_asked = 1;
    hci_power_control(HCI_POWER_OFF);
}

/* 1: it fired (the poll does nothing else of the power machine's) */
static int watchdog(uint32_t t, uint32_t gen, uint8_t s)
{
    struct nusb_hci_health h;
    char why[96];
    nusb_hci_health(&h);
    if (!h.in_quiet_polls)
        wd_probe_done = 0;              /* something came: a new quiet may be asked about */
    why[0] = 0;
    if (h.out_waiting && over(h.out_wait_ms, h.out_wait_polls, WD_OUT_MS))
        snprintf(why, sizeof why, "an ACL OUT transfer did not complete in %lu ms", (unsigned long) h.out_wait_ms);
    else if (h.cmd_waiting &&
             over(h.cmd_wait_ms, h.cmd_wait_polls,
                  page_out || last_cmd_op == 0x0402 || last_cmd_op == 0x0408 ? WD_CMD_PAGE_MS : WD_CMD_MS))
        snprintf(why, sizeof why, "an HCI command (%04x%s) got no answer in %lu ms", last_cmd_op,
                 page_out ? ", a page out" : "", (unsigned long) h.cmd_wait_ms);
    else if (expect_in && s == HCI_STATE_WORKING && !h.cmd_waiting && !h.out_waiting &&
             over(h.in_quiet_ms, h.in_quiet_polls, WD_QUIET_MS)) {
        /* (asked even while the OS's hub explore is stuck: another device's
         * explore may be, and a pad gone out of range is quiet too; a stuck
         * explore only vetoes the restart) */
        if (wd_probe_done && hci_transport_nspire_usb_fail_run(NULL))
            snprintf(why, sizeof why, "it was asked and its request failed (USB status %u)",
                     nusb_hci_info()->last_cmd_status);
        else if (!wd_probe_done && hci_can_send_command_packet_now()) {
            /* the controllers' silence, or the dongle's? It is asked: its
             * answer (a few ms) clears it; none is the rule above */
            wd_probe_done = 1;
            wd_probing = 1;
            wd_probe_t = t;
            bt_port_log("watchdog: nothing in %lu ms/%lu polls, a controller streaming: asking the dongle",
                        (unsigned long) h.in_quiet_ms, (unsigned long) h.in_quiet_polls);
            hci_send_cmd(&hci_read_local_version_information);
            if (hci_transport_nspire_usb_fail_run(NULL))
                snprintf(why, sizeof why, "it was asked and its request failed (USB status %u)",
                         nusb_hci_info()->last_cmd_status);
        }
    }
    if (!why[0])
        return 0;
    wd_fire(t, gen, why, &h);
    return 1;
}

/* 1: this poll read the firmware files (it does nothing else) */
static int power_machine(uint32_t t)
{
    uint32_t gen = nusb_hci_generation();
    uint8_t s = (uint8_t) hci_get_state();

    if (s != last_hci_state) {
        if (s == HCI_STATE_INITIALIZING) {
            init_since = t;
            init_poll = polls;
        }
        if (s == HCI_STATE_WORKING)
            bt_port_start_step("up: BTstack WORKING");
        if (s == HCI_STATE_OFF && off_deferred) {
            off_deferred = 0;       /* (the start-up failed: BTstack off all the same) */
        }
        if (s == HCI_STATE_OFF) {
            off_asked = 0;
            page_out = 0;
            if (!fw_kept)
                btp_fw_unload();
            if (gone_t) {
                bt_port_log("bt_port: BTstack off %lu ms after the dongle went (%lu polls)",
                            (unsigned long) (t - gone_t), (unsigned long) (polls - gone_poll));
                gone_t = 0;
            }
            if (wd_recovering) {
                /* the watchdog's restart: an OUT still out (queued before the
                 * gate closed) aborted, commands again, the waits start over */
                if (nusb_hci_acl_out_pending())
                    bt_port_log("watchdog: an ACL OUT still out at the restart: aborted (%d)",
                                nusb_hci_unstick_out(nusb_hci_generation()));
                hci_transport_nspire_usb_gate(0);
                nusb_hci_health_restart();
                retry_set = 0;
                bt_port_log("watchdog: BTstack off %lu ms after it (links ended): on again", (unsigned long) (t - wd_t0));
            }
        }
        last_hci_state = s;
    }
    if (gen != seen_gen) {
        if (gen) {
            const struct nusb_hci_info *u = nusb_hci_info();
            pinfo.vid = u->vid;
            pinfo.pid = u->pid;
            pinfo.usb_port = u->port;
            pinfo.dongles_seen++;
            rtk_pid = 0;
            rtk_fallback_pid_tried = 0;
            init_fails = 0;
            retry_set = 0;
            if (gave_up) {
                gave_up = 0;        /* plugged in again: a new chance */
                problem_line[0] = 0;
            }
            if (fw_reading && !fw_kept) {   /* a read for the dongle that went: dropped */
                btp_fw_unload();
                fw_reading = 0;
            }
            hci_transport_nspire_usb_gate(0);
        }
        if (!gen && gave_up && !dead) {
            gave_up = 0;            /* the dongle given up is gone: its problem with it */
            problem_line[0] = 0;
        }
        if (!gen && !fw_kept && (fw_reading || (btp_fw_ram() && s == HCI_STATE_OFF))) {
            /* (r19-bt) the dongle pulled while its firmware was read, or read and not yet uploaded: the file
             * closed, the copy freed (read again for the next one) */
            btp_fw_unload();
            fw_reading = 0;
            fw_read_for = 0;
            bt_port_log("firmware: the dongle went before its upload: the copy let go");
        }
        /* a dongle came or went: the watchdog's restart (or its give-up) was the last one's */
        wd_recovering = 0;
        wd_probe_done = wd_probing = 0;
        pinfo.hung = 0;
        seen_gen = gen;
    }
    /* the dongle BTstack runs on went away (or was replaced) */
    if (powered_gen && powered_gen != gen && s != HCI_STATE_OFF && !off_asked) {
        bt_port_log("bt_port: the dongle is %s: BTstack off (its links are closed)",
                    gen ? "a new one (offered again)" : "gone");
        gone_t = t;
        gone_poll = polls;
        off_asked = 1;
        hci_power_control(HCI_POWER_OFF);
        s = (uint8_t) hci_get_state();
    }
    if (s == HCI_STATE_OFF)
        powered_gen = 0;
    if (gave_up)
        return 0;                   /* (BTstack goes off by itself) */
    /* the dongle misbehaves: its USB layer says so, or its commands fail */
    if (gen && nusb_hci_trouble() == 3 && nusb_hci_info()->nomem_bytes) {
        /* (each dongle's: after a give-up the poll does not come here) */
        btp_mem_failed(BTP_MEM_RINGS, nusb_hci_info()->nomem_bytes);
        mem_give_up(gen);
        return 0;
    }
    if (gen && nusb_hci_trouble()) {
        give_up(gen, nusb_hci_problem());
        return 0;
    }
    /* its firmware's copy or the chipset's buffers could not be taken */
    if (gen && mem_give_up(gen))
        return 0;
    /* a dongle that stopped answering (no detach comes for it) */
    if (gen && power_wanted && !off_asked && (s == HCI_STATE_WORKING || (s == HCI_STATE_INITIALIZING && wd_recovering)) &&
        watchdog(t, gen, s))
        return 0;
    if ((s == HCI_STATE_INITIALIZING || s == HCI_STATE_WORKING) && !off_asked) {
        int last = 0;
        uint32_t run = hci_transport_nspire_usb_fail_run(&last);
        if (run && s == HCI_STATE_INITIALIZING) {
            char w[80];
            snprintf(w, sizeof w, "a command %s (USB status %u)", last == -4 ? "timed out" : "failed",
                     nusb_hci_info()->last_cmd_status);
            init_failed(t, gen, w);
            return 0;
        }
        if (run && (last == -4 || run >= 2)) {
            /* (the same evidence as the watchdog's: the dongle does not
             * answer; restarted once a plug-in, then given up, "replug it") */
            char w[100];
            struct nusb_hci_health h;
            snprintf(w, sizeof w, "HCI commands %s (USB status %u, %lu ms)", last == -4 ? "time out" : "fail",
                     nusb_hci_info()->last_cmd_status, (unsigned long) nusb_hci_info()->cmd_last_ms);
            nusb_hci_health(&h);
            wd_fire(t, gen, w, &h);
            return 0;
        }
    }
    if (fw_reading && !power_wanted && !fw_kept) {  /* asked off while reading: the read dropped */
        btp_fw_unload();
        fw_reading = 0;
    }
    /* Bluetooth asked off. (r19-bt, the second freeze) Not in the middle of the dongle's start-up: an off there
     * (and an on after it) cut the firmware upload and started it over on a chip half patched (the fake's
     * matrix: the upload's indexes from 0 again, the chip's firmware wrong). The off is remembered and applied
     * when the start-up ends (WORKING), or fails, or its 10 s pass (init_failed, below). */
    if (!power_wanted && s == HCI_STATE_INITIALIZING && !off_asked && !wd_recovering) {
        if (!off_deferred) {
            off_deferred = 1;
            bt_port_log("bt_port: off asked during the dongle's start-up: applied when it is over");
        }
    } else if (!power_wanted && (s == HCI_STATE_INITIALIZING || s == HCI_STATE_WORKING) && !off_asked) {
        if (off_deferred)
            bt_port_log("bt_port: the start-up over: Bluetooth off as asked");
        off_deferred = 0;
        off_asked = 1;
        bt_port_start_step("BTstack off (halting: its links closed, its commands)");
        hci_power_control(HCI_POWER_OFF);
        return 0;
    }
    if (power_wanted && off_deferred) {
        off_deferred = 0;           /* (on again before it was over: nothing to do) */
        bt_port_log("bt_port: on again during the start-up: it goes on");
    }
    /* stuck in its start-up */
    if (s == HCI_STATE_INITIALIZING && (t - init_since > INIT_STUCK_MS || polls - init_poll > INIT_STUCK_POLLS) &&
        !off_asked) {
        init_failed(t, gen, "not finished in 10 s");
        return 0;
    }
    /* power on */
    if (power_wanted && hci_ready && s == HCI_STATE_OFF && gen && nusb_hci_ready() && init_fails < INIT_FAILS_MAX &&
        (!retry_set || (int32_t) (t - retry_at) >= 0 || polls - retry_poll >= RETRY_POLLS)) {
        const struct nusb_hci_info *u = nusb_hci_info();
        const char *cf = NULL, *ff = btp_realtek_files(rtk_pid ? rtk_pid : btp_realtek_pid_for(u->vid, u->pid), &cf);
        if (ff && !fw_kept && fw_read_for != pinfo.power_ons + 1) {
            /* A Realtek dongle: its firmware files into RAM first, FW_STEP
             * bytes a poll (the file kept open between them; such a poll
             * does nothing else): no file I/O while the upload runs, and a
             * dongle plugged in mid-game costs no long frame. Freed when
             * the upload is over. */
            if (!fw_reading) {
                bt_port_start_step("the firmware files read (file I/O, 4 KB a poll)");
                btp_fw_load_begin(data_dir, ff, cf);
                fw_reading = 1;
                fw_read_t0 = t;
                fw_read_polls = 0;
            }
            fw_read_polls++;
            if (btp_fw_load_step(FW_STEP)) {
                fw_reading = 0;
                fw_read_for = pinfo.power_ons + 1;
                bt_port_log("firmware: %lu bytes in RAM for the upload, read in %lu ms over %lu polls (%u KB a poll)",
                            (unsigned long) btp_fw_ram(), (unsigned long) (cfg.now_ms() - fw_read_t0),
                            (unsigned long) fw_read_polls, FW_STEP / 1024);
            }
            return 1;
        }
        bt_port_start_step("BTstack power on: HCI Reset, the chipset's start (requests)");
        setup_for_power_on();
        pinfo.power_ons++;
        bt_port_log("bt_port: BTstack power on (dongle %04x:%04x, power-on %lu)", pinfo.vid, pinfo.pid,
                    (unsigned long) pinfo.power_ons);
        powered_gen = gen;
        init_since = t;
        init_poll = polls;
        if (hci_power_control(HCI_POWER_ON) != 0) {
            powered_gen = 0;
            retry_at = t + RETRY_MS;
            retry_poll = polls;
    retry_poll = polls;
            retry_set = 1;
        } else {
            retry_set = 0;
        }
    }
    return 0;
}

int bt_port_switching(void)
{
    uint8_t s;
    if (!started || dead || !hci_ready)
        return 0;
    s = (uint8_t) hci_get_state();
    if (power_wanted)
        return nusb_hci_generation() && !gave_up && s != HCI_STATE_WORKING ? 1 : 0;
    return s != HCI_STATE_OFF ? 2 : 0;
}

const uint8_t *bt_port_rx_acl(unsigned i, unsigned *len)
{
    uint32_t gen = hci_transport_nspire_usb_bound();
    if (!started || dead || !gen || gen != nusb_hci_generation())
        return NULL;
    return nusb_hci_acl_at(gen, i, len);
}

const uint8_t *bt_port_rx_now(unsigned *len, uint8_t *type)
{
    return hci_transport_nspire_usb_rx_now(len, type);
}

const volatile uint32_t *bt_port_idle_word(void)
{
    return nusb_hci_idle_word();
}

/* Nothing for a poll to do on the port's side: BTstack OFF (or not set up)
 * with no timer or callback of its run loop, the key store written, no
 * firmware copy held. (The USB driver adds its own: nusb_hci_idle_if.) */
static int port_quiet(void)
{
    return (!hci_ready || hci_get_state() == HCI_STATE_OFF) && !btp_tlv_dirty() && (fw_kept || !btp_fw_ram()) &&
           !btstack_run_loop_base_timers && !btstack_run_loop_base_callbacks;
}

static unsigned poll_body(void)
{
    unsigned want, n;
    uint32_t t, news;
    polls++;
    news = nusb_hci_news();
    t = cfg.now_ms();
    hci_transport_nspire_usb_budget(CMDS_PER_POLL);
    want = nusb_hci_service();
    btp_mem_note();                 /* (the rings come with the first dongle) */
    if (hci_ready && power_machine(t))
        return want;                /* this poll read the firmware files: nothing else */
    if (version_reread && hci_ready && hci_get_state() == HCI_STATE_WORKING && hci_can_send_command_packet_now()) {
        version_reread = 0;
        hci_send_cmd(&hci_read_local_version_information);
    }
    btstack_run_loop_embedded_execute_once();
    /* more passes while the rings hold packets (a burst after an absence) */
    for (n = 0; n < 3 && hci_transport_nspire_usb_bound() && nusb_hci_rx_pending(); n++)
        btstack_run_loop_embedded_execute_once();
    if (btp_tlv_dirty())
        want |= BT_PORT_WANT_FLUSH;
    if (port_quiet() && nusb_hci_idle_if(news))
        want = 0;                   /* (nothing to do: no OS time wished either) */
    return want;
}

unsigned bt_port_poll(void)
{
    jmp_buf jb, *prev;
    unsigned want;
    if (!started)
        return 0;
    if (dead) {
        nusb_hci_idle_clear();      /* (a detach since: nothing to do for it) */
        return 0;
    }
    prev = bt_port_guard_push(&jb);
    if (setjmp(jb)) {               /* an assert of BTstack's: given up */
        bt_port_guard_pop(prev);
        return 0;
    }
    want = poll_body();
    bt_port_guard_pop(prev);
    return want;
}

int bt_port_flush(void)
{
    int r;
    if (!started || !btp_tlv_dirty())
        return 0;
    r = btp_tlv_save(keys_path);
    bt_port_log("keys: %s %s (%u entries, %u bytes)", r ? "COULD NOT WRITE" : "written", keys_path,
                btp_tlv_entries(), btp_tlv_bytes());
    return r;
}

int bt_port_stop_within(uint32_t ms)
{
    uint32_t t0, t;
    unsigned ticks;
    int r;
    if (!started)
        return stop_pending ? -1 : 0;
    t0 = cfg.now_ms();
    bt_port_log("bt_port: stop (within %lu ms; BTstack %s)", (unsigned long) ms,
                hci_ready ? state_name((uint8_t) hci_get_state()) : "-");
    power_wanted = 0;
    /* No HCI command from here on: each is a blocking request that may take
     * TI's 5 s (BTstack's power-off would send one per link). hci_close()
     * ends the connections locally (their events reach the profiles) and
     * BTstack's HCI state, always: after this stop BTstack is set up again
     * only by bt_port_start() (its hci_init), so the host never closes it
     * itself. */
    hci_transport_nspire_usb_gate(1);
    if (hci_ready && !dead) {
        jmp_buf jb, *prev = bt_port_guard_push(&jb);
        bt_port_stop_step("HCI closed (its links ended here, no command sent)");
        if (!setjmp(jb)) {
            hci_remove_event_handler(&hci_cb);
            hci_close();
        }
        bt_port_guard_pop(prev);
    }
    hci_ready = 0;
    bt_port_stop_step("the firmware and the run loop let go");
    if (btp_fw_drop_leftover())
        bt_port_log("firmware: the upload was cut short by the stop: its patch buffer freed");
    btp_fw_keep(0);
    btp_fw_unload();                /* (a read under way: its file closed; the kept copy freed) */
    fw_reading = 0;
    fw_kept = 0;
    /* (bt_port_start() sets the run loop up again: BTstack asserts that it
     * was let go first) */
    if (!dead)
        btstack_run_loop_deinit();
    /* No file is written in the stop: the host flushes the key store before
     * (bt_port_flush, gpSP's nspire_bt_flush before its USB shutdowns). */
    if (btp_tlv_dirty())
        bt_port_log("keys: changed since the last flush, not written by the stop");
    t = cfg.now_ms() - t0;
    /* the OS ticks left for the USB stop (an OS tick: ~10 ms) */
    ticks = t < ms ? (unsigned) ((ms - t) / 10u) : 0u;
    if (ticks < 20)
        ticks = 20;
    /* (and by the clock: what is left of ms, 200 ms at the least, as the 20 ticks) */
    r = nusb_hci_stop_within_ms(ticks, t + 200 < ms ? (unsigned) (ms - t) : 200u);
    stop_pending = r < 0;
    bt_port_log("bt_port: USB stopped: %s, after %lu ms",
                r == 0 ? "clean" : r > 0 ? "some memory left to the OS" : "A CALLBACK IS STILL IN THE OS",
                (unsigned long) (cfg.now_ms() - t0));
    started = 0;
    return r;
}

int bt_port_stop_pending(void)
{
    if (stop_pending && !nusb_hci_stop_pending())
        stop_pending = 0;
    return stop_pending;
}

/* ---- what is going on --------------------------------------------------------- */

enum bt_port_state bt_port_state(void)
{
    uint8_t s;
    uint32_t gen;
    if (dead)
        return BT_PORT_FAILED;
    if (!started)
        return start_failed ? BT_PORT_FAILED : BT_PORT_OFF;
    if (problem_line[0] && (gave_up || !nusb_hci_info()->attaches))
        return BT_PORT_FAILED;
    gen = nusb_hci_generation();
    if (!gen)
        return BT_PORT_NO_DONGLE;
    s = hci_ready ? (uint8_t) hci_get_state() : HCI_STATE_OFF;
    switch (s) {
    case HCI_STATE_WORKING: return gen == hci_transport_nspire_usb_bound() ? BT_PORT_READY : BT_PORT_STARTING;
    case HCI_STATE_INITIALIZING: return BT_PORT_STARTING;
    case HCI_STATE_HALTING:
    case HCI_STATE_FALLING_ASLEEP: return BT_PORT_STOPPING;
    default: return power_wanted ? BT_PORT_STARTING : BT_PORT_IDLE;
    }
}

const char *bt_port_status(void)
{
    switch (bt_port_state()) {
    case BT_PORT_OFF:
        snprintf(status_line, sizeof status_line, "Bluetooth off");
        break;
    case BT_PORT_NO_DONGLE:
        snprintf(status_line, sizeof status_line, "%s",
                 nusb_hci_info()->detaches ? "Bluetooth: the USB dongle was pulled out. Plug it in again."
                 : "Bluetooth: plug the USB dongle in (unplug and replug it if it is in)");
        break;
    case BT_PORT_IDLE:
        snprintf(status_line, sizeof status_line, "Bluetooth off (dongle %04x:%04x in)", pinfo.vid, pinfo.pid);
        break;
    case BT_PORT_STARTING:
        snprintf(status_line, sizeof status_line, "Bluetooth starting (dongle %04x:%04x%s)", pinfo.vid, pinfo.pid,
                 pinfo.chipset ? ", firmware" : "");
        break;
    case BT_PORT_READY:
        snprintf(status_line, sizeof status_line, "Bluetooth ready: %s%s", bd_addr_to_str(pinfo.bd_addr),
                 pinfo.firmware == 3 ? " (no firmware file)" : "");
        break;
    case BT_PORT_STOPPING:
        snprintf(status_line, sizeof status_line, "Bluetooth stopping");
        break;
    case BT_PORT_FAILED:
        snprintf(status_line, sizeof status_line, dead ? "%s" : "Bluetooth: %s", problem_line);
        break;
    }
    return status_line;
}

const char *bt_port_problem(void)
{
    if (problem_line[0])
        return problem_line;
    return nusb_hci_problem();
}

void bt_port_info(bt_port_info_t *out)
{
    const struct nusb_hci_info *u = nusb_hci_info();
    if (!out)
        return;
    *out = pinfo;
    out->events_in = u->events;
    out->acl_in = u->acl_in;
    out->acl_out = u->acl_out;
    out->cmds_out = u->cmds;
    out->usb_errors = u->intr_errors + u->bin_errors + u->bout_errors + u->cmd_errors;
    out->drops = u->evt_drops + u->acl_in_drops + u->bad_len;
    out->cmd_last_ms = u->cmd_last_ms;
    out->cmd_max_ms = u->cmd_max_ms;
    out->cmd_failures = u->cmd_errors;
    out->heap_now = mem_now();
    out->heap_peak = mem_peak > out->heap_now ? mem_peak : out->heap_now;
    out->mem_fail_bytes = mem_fail_bytes;
    out->mem_fail_what = mem_fail_what;
}

int bt_port_usb_active(void) { return started && nusb_hci_active(); }
int bt_port_owns_usb(void) { return nusb_hci_owns_usb(); }

void bt_port_diag(char *buf, size_t size)
{
    const struct nusb_hci_info *u = nusb_hci_info();
    uint32_t early_recovered, early_discarded;
    if (!buf || !size)
        return;
    hci_transport_nspire_usb_early_counts(&early_recovered, &early_discarded);
    snprintf(buf, size,
             "state %d (%s), hci %s, power wanted %d, power-ons %lu, init failures %lu\n"
             "dongle %04x:%04x port %u if %u, ctl form %u, offers %lu matches %lu attaches %lu detaches %lu quiet %lu\n"
             "events %lu (%lu B), acl in %lu (%lu B), acl out %lu (%lu B), cmds %lu, delivered %lu\n"
             "ACL before connection event: %lu recovered, %lu discarded\n"
             "drops: events %lu acl %lu bad length %lu oversized %lu; errors: event pipe %lu (%u) acl in %lu (%u) "
             "acl out %lu (%u) cmd %lu (%u); stalls cleared %lu, rearms %lu\n"
             "TI pool marks cleaned %lu, blocks kept %lu, late callbacks %lu, awake %u, firmware %u (%lu B), keys %u (%u B)%s\n"
             "memory: %lu B held now, peak %lu B, the last that failed: %lu B (%u); watchdog fired %lu, restarts %lu, "
             "hung %u; offered again %lu (old ones retired %lu)\n",
             (int) bt_port_state(), bt_port_status(), hci_ready ? state_name((uint8_t) hci_get_state()) : "-",
             power_wanted, (unsigned long) pinfo.power_ons, (unsigned long) pinfo.init_failures,
             u->vid, u->pid, u->port, u->ifno, u->ctl_form, (unsigned long) u->offers, (unsigned long) u->matches,
             (unsigned long) u->attaches, (unsigned long) u->detaches, (unsigned long) u->quiet_attaches,
             (unsigned long) u->events, (unsigned long) u->evt_bytes, (unsigned long) u->acl_in,
             (unsigned long) u->acl_in_bytes, (unsigned long) u->acl_out, (unsigned long) u->acl_out_bytes,
             (unsigned long) u->cmds, (unsigned long) hci_transport_nspire_usb_delivered(),
             (unsigned long) early_recovered, (unsigned long) early_discarded,
             (unsigned long) u->evt_drops, (unsigned long) u->acl_in_drops, (unsigned long) u->bad_len,
             (unsigned long) hci_transport_nspire_usb_oversized(), (unsigned long) u->intr_errors,
             u->last_intr_status, (unsigned long) u->bin_errors, u->last_bin_status, (unsigned long) u->bout_errors,
             u->last_bout_status, (unsigned long) u->cmd_errors, u->last_cmd_status, (unsigned long) u->stalls_cleared,
             (unsigned long) u->rearms, (unsigned long) u->pool_cleaned, (unsigned long) u->kept_slots,
             (unsigned long) u->late_callbacks, u->awake, pinfo.firmware, (unsigned long) pinfo.firmware_bytes,
             btp_tlv_entries(), btp_tlv_bytes(), btp_tlv_dirty() ? " (not written yet)" : "",
             (unsigned long) mem_now(), (unsigned long) (mem_peak > mem_now() ? mem_peak : mem_now()),
             (unsigned long) mem_fail_bytes, mem_fail_what, (unsigned long) pinfo.watchdog_fires,
             (unsigned long) pinfo.recoveries, pinfo.hung, (unsigned long) u->replaced,
             (unsigned long) u->retired_replaced);
}

const void *bt_port_transport(void)
{
    return hci_transport_nspire_usb_instance();
}

void bt_port_tlv(const void **impl, void **context)
{
    if (impl)
        *impl = btp_tlv_impl();
    if (context)
        *context = btp_tlv_context();
}

int bt_port_tlv_dirty(void)
{
    return btp_tlv_dirty();
}
