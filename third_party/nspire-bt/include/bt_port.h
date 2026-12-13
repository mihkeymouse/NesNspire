/* nspire-bt: the calculator port of BTstack (TI-Nspire CX / CX II, Ndless).
 *
 * What it provides to whoever runs BTstack on the calculator (gpSP through
 * the profiles in nspire_bt.h, or bt_demo.tns):
 *  - the HCI transport: a USB Bluetooth dongle (H2) on the OS's own USB
 *    host stack, directly on the port or behind a hub (nspire-usbshim);
 *  - BTstack's embedded run loop and its time, from the host's ms clock;
 *  - the dongle's chipset: Realtek firmware + config read from files
 *    (rtl8761bu_fw.bin.tns, rtl8761bu_config.bin.tns in data_dir) and
 *    uploaded at every power-up; dongles that need none (CSR, Broadcom)
 *    as they are;
 *  - a TLV store (link keys, the profiles' own records) kept in RAM and
 *    written to its file only by bt_port_flush();
 *  - power: BTstack is powered on when a dongle is ready and the host wants
 *    Bluetooth (bt_port_power(1)), off when the dongle goes, on again when
 *    one comes back;
 *  - a log (the first lines kept for good, then the latest) and a status
 *    line, for the host's log files and screens.
 *
 * Use (all from the main loop; nothing here blocks for long, nothing runs
 * behind the host's back):
 *
 *   bt_port_config_t c = { .now_ms = my_ms, .sleep_tick = my_os_sleep,
 *                          .data_dir = "/documents/zgpSP_files/bt" };
 *   bt_port_start(&c);              // hci_init(bt_port_transport()) inside
 *   l2cap_init(); sdp_init(); ...    // the profiles' setup, BTstack as usual
 *   bt_port_power(1);               // NOT hci_power_control(): the port does it
 *   w = bt_port_idle_word();
 *   each frame / menu pass:
 *     if (*w) flags = bt_port_poll(); // the run loop; give the OS time per flags
 *   in a menu (never mid-frame):
 *     if (flags & BT_PORT_WANT_FLUSH) bt_port_flush();
 *   before exit:
 *     bt_port_stop_within(1500);     // < 0: keep the program loaded (restart)
 *     bt_port_log_save(path);
 *
 * BTstack's own events reach the host's handlers (hci_add_event_handler) as
 * usual: BTSTACK_EVENT_STATE goes OFF -> INITIALIZING -> WORKING when a
 * dongle comes, back to OFF when it is pulled out (connections are closed
 * then; their disconnection events come from BTstack).
 *
 * The OS's time. The dongle's completions run only while the CPU takes
 * interrupts (gpSP's frames run with them masked), the OS's USB task
 * (attach, detach, a hub's ports) only in an OS sleep. bt_port_poll() says
 * what it needs: BT_PORT_WANT_IRQ (a dongle is in: interrupts on soon, an
 * IRQ window or a sleep, so events, HID reports and ACL completions come),
 * BT_PORT_WANT_TASK (an OS sleep soon: a dongle is coming or going, a hub's
 * port changed). HCI commands are sent from inside bt_port_poll() as
 * blocking control requests with the interrupts on (a few ms each, TI's
 * limit 5 s; at most 2 per poll). A dongle that misbehaves is given up
 * (BT_PORT_FAILED, see bt_port_state()). The switch file
 * <data_dir>/bt_port.cfg.tns (docs/calc-port.md) is read at the start. */
#ifndef BT_PORT_H
#define BT_PORT_H

#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BT_PORT_API 1

typedef struct {
    /* Required: milliseconds, monotonic, wrapping at 2^32 (gpSP's timer). */
    uint32_t (*now_ms)(void);
    /* One OS tick with the CPU's interrupts on (TCC_Sleep(1): gpSP's
     * nspire_os_sleep). Used by bt_port_stop_within() to let the OS finish
     * its USB work. NULL: the stop cannot wait (it then leaves the USB
     * memory to the OS, safely). */
    void (*sleep_tick)(void);
    /* Folder of the firmware files and the key store, without a trailing
     * '/': "/documents/zgpSP_files/bt". Made if missing. */
    const char *data_dir;
    /* The key store's file name in data_dir; NULL: "bt_keys.dat.tns". */
    const char *keys_name;
    /* Each log line as it is made (MAIN; may be NULL): a screen, a file. */
    void (*log_hook)(const char *line);
    /* 0: milestones and errors; 1: + every HCI command and event in short,
     * BTstack's log_info; 2: + ACL packets. */
    uint8_t log_level;
    /* 1: keep the OS's USB awake for the run (nspire-usbshim
     * usbshim_awake.h, CX II OS 6.4.0.74 only): for a program that has
     * nothing else doing it (bt_demo). gpSP's pad glue does it already. */
    uint8_t keep_usb_awake;
    /* 1: the host calls hci_init(bt_port_transport(), NULL) itself, after
     * bt_port_start() and before bt_port_power(1). 0: bt_port_start() does. */
    uint8_t no_hci_init;
    /* Optional: BTstack failed one of its internal checks (an assert) where
     * no guard was set (bt_port_guard_push). The port has given the dongle
     * up already and BTstack must not be called again (bt_port_dead()).
     * gpSP: write the game's save and the logs, then restart the
     * calculator. NULL, or if it returns: the assert returns into BTstack's
     * code (best effort). */
    void (*fatal)(const char *why);
    /* Optional (r19-bt, a freeze at quit that left no trace): each step of the stop
     * (the library's, the port's, the USB transport's), called BEFORE the
     * step runs with its line ("bt stop: step 3: ..."), which is in the log
     * already. The host writes it out at once (gpSP: its live log), so a
     * stop that never comes back leaves the name of the step it was in. */
    void (*stop_step)(const char *line);    /* (and the bring-up's: "bt start: step N: ...") */
} bt_port_config_t;

/* Registers the USB driver, sets up BTstack's memory, run loop, time and
 * (unless no_hci_init) HCI, loads the key store. 0, or < 0 with
 * bt_port_problem() saying why (the OS's USB calls missing or unknown, no
 * memory). A dongle plugged in before this is not offered by the OS: it
 * must be unplugged and plugged in again (the status says so). */
int bt_port_start(const bt_port_config_t *cfg);

/* The host's wish: Bluetooth on (powered whenever a dongle is ready) or off
 * (BTstack powered off, the dongle stays attached). Default after start: off. */
void bt_port_power(int on);

/* The run loop and the USB driver's main-loop half. Cheap when idle (a few
 * hundred cycles). Returns BT_PORT_WANT_* flags. */
#define BT_PORT_WANT_TASK  0x01     /* an OS sleep soon (USB task work) */
#define BT_PORT_WANT_IRQ   0x02     /* interrupts on soon (transfers complete) */
#define BT_PORT_WANT_FLUSH 0x04     /* the key store changed: bt_port_flush() in a menu */
unsigned bt_port_poll(void);

/* A word that is 0 exactly when bt_port_poll() has nothing to do: no
 * dongle attached and no attach/detach/offer news since the last poll,
 * BTstack OFF with nothing pending (no timer of its), the key store
 * written, nothing of a stop or a give-up left (a given-up dongle that is
 * still in counts as nothing to do). The USB driver's match/attach/detach
 * (the OS's task) set it with a plain store, a key store change sets it;
 * bt_port_poll() clears it when all is quiet. Nothing of the port depends
 * on being polled while it is 0, so a host may skip bt_port_poll() then:
 *   const volatile uint32_t *w = bt_port_idle_word();
 *   each frame:  if (*w) flags = bt_port_poll();
 * The address is valid (and the word 0) before bt_port_start too. */
const volatile uint32_t *bt_port_idle_word(void);

/* The dongle watchdog. A dongle can stop answering without being pulled
 * out: a USB power blip (a bus-powered hub browning out when something is
 * plugged into it) resets it and leaves the OS's hub explore stuck, so no
 * detach ever comes; its transfers neither complete nor fail. Each poll the
 * port looks at what came from it (time AND polls, so MAIN's own absence
 * never counts): an ACL OUT transfer out 2 s with no completion, an HCI
 * command with no event in 3 s, or nothing at all for 3 s while the host
 * expects a steady flow (on: a controller streams its reports; then one
 * Read Local Version asks the dongle first, whose answer clears it). Hung:
 * no command to it, the stuck OUT aborted, BTstack off (its links end:
 * the profiles' disconnects, ~1 s), then once per plug-in a restart (the
 * HCI reset; a Realtek chip's firmware read and uploaded again if it lost
 * it), one try; else (or the OS's hub explore stuck 3 s: nothing behind
 * that hub can answer) given up: FAILED, bt_port_info().hung 2, the
 * problem "the dongle stopped answering (...): replug it". Every step is
 * logged with its time. Called by the profiles each poll; the last value
 * counts until the next. */
void bt_port_expect_in(int on);

/* Writes the key store to its file if it changed (a file write: never
 * mid-frame). 0 written or nothing to write, < 0 the write failed (kept
 * dirty, tried again at the next flush). */
int bt_port_flush(void);

/* Stops within about ms: no HCI command from here on (each could block for
 * TI's 5 s): BTstack closed at once (its connections end locally; the
 * controller drops them when it is reset or unplugged), the USB pipes
 * closed, the driver retired. No file is written: the host calls
 * bt_port_flush() before (a key store changed since is not written).
 *  0  clean;  1  done, some USB memory left to the OS (safe to exit);
 * -1  a USB callback was still inside the OS at the end (the driver is
 *     retired, but the program must stay loaded until
 *     bt_port_stop_pending() is 0: gpSP restarts the calculator). */
int bt_port_stop_within(uint32_t ms);
int bt_port_stop_pending(void);

/* ---- BTstack's asserts ----------------------------------------------------- */

/* A BTstack assert never hangs: the port logs it (file:line, no file
 * written), gives the dongle up (its pipes closed, no other dongle taken),
 * calls BTstack never again in this run (bt_port_dead() 1, bt_port_state()
 * FAILED, bt_port_problem() "Bluetooth stopped: an internal check failed
 * (hci.c:1234)", the idle word 0, bt_port_poll() 0 and nothing, the stop
 * only stops the USB driver, a new bt_port_start() refused), then
 * longjmp()s to the innermost guard. bt_port_poll(), bt_port_start() and
 * bt_port_stop_within() set their own; a host that calls BTstack itself
 * outside them wraps the call:
 *   jmp_buf jb, *prev;
 *   if (bt_port_dead()) return ESTATE;
 *   prev = bt_port_guard_push(&jb);
 *   if (setjmp(jb)) { bt_port_guard_pop(prev); return ESTATE; }
 *   ... BTstack calls ...
 *   bt_port_guard_pop(prev);
 * With no guard the config's fatal hook is called. */
jmp_buf *bt_port_guard_push(jmp_buf *jb);   /* returns the previous guard */
void bt_port_guard_pop(jmp_buf *prev);
int bt_port_dead(void);                     /* an assert fired: BTstack must not be called again this run */

/* ---- what is going on ----------------------------------------------------- */

enum bt_port_state {
    BT_PORT_OFF = 0,        /* not started, or stopped */
    /* (FAILED also when the port gave the dongle up: it misbehaved (its
     * firmware upload or start-up failed twice, its commands time out or
     * fail, its transfers keep failing): BTstack off, the dongle left
     * alone until it is plugged in again; bt_port_problem() says why.) */
    BT_PORT_NO_DONGLE,      /* waiting for the OS to offer a dongle */
    BT_PORT_IDLE,           /* a dongle is in, Bluetooth is off (bt_port_power(0)) */
    BT_PORT_STARTING,       /* firmware upload, HCI reset and set-up */
    BT_PORT_READY,          /* BTstack WORKING */
    BT_PORT_STOPPING,       /* powering off */
    BT_PORT_FAILED          /* see bt_port_problem() */
};
enum bt_port_state bt_port_state(void);

/* One line for a status screen: "Bluetooth ready: RTL8761B 00:11:22:..". */
const char *bt_port_status(void);
/* "" or the trouble in a few words: "firmware file missing:
 * /documents/zgpSP_files/bt/rtl8761bu_fw.bin.tns". */
const char *bt_port_problem(void);

typedef struct {
    uint16_t vid, pid;              /* the dongle (0: none yet) */
    uint8_t  usb_port;              /* hub port (the calculator's own is 1) */
    uint8_t  chipset;               /* 0 none, 1 Realtek */
    uint8_t  firmware;              /* 0 not needed/not yet, 1 uploaded, 2 already running,
                                       3 file missing, 4 upload failed */
    uint32_t firmware_bytes;
    uint8_t  hci_version, lmp_version;
    uint16_t hci_revision, lmp_subversion, manufacturer;
    uint8_t  bd_addr[6];            /* as printed: bd_addr[0] is the first byte shown */
    uint8_t  have_addr;
    uint32_t power_ons, init_failures, dongles_seen;
    uint32_t events_in, acl_in, acl_out, cmds_out;  /* USB layer counters */
    uint32_t usb_errors, drops;
    /* HCI command requests (each a blocking control request, TI's limit
     * 5 s): the last one's and the longest one's time in ms, and the
     * requests that failed. A host that sends its own commands at its stop
     * (the profiles' polite disconnects) skips them when these say commands
     * are slow or failing: bt_port_stop_within() itself sends none. */
    uint32_t cmd_last_ms, cmd_max_ms, cmd_failures;
    /* The dongle watchdog (bt_port_expect_in): times it found the dongle
     * hung, times a restart brought it back, and now: 0 fine, 1 restarting
     * it (BTstack off, its links gone, then on again), 2 given up after it
     * stopped answering (FAILED: "replug it"). */
    uint32_t watchdog_fires, recoveries;
    uint8_t  hung;
    /* Bluetooth's heap (the USB driver's transfer slots from the start,
     * its rings from the first dongle, the firmware's copies and the
     * chipset's patch buffer during an upload; BTstack's pools, the
     * profiles and the log are static): bytes held now, the most held, and
     * the last allocation that failed (what: 1 the USB slots at the start,
     * 2 the rings at the first dongle, 3 the firmware's copy, 4 the
     * chipset's buffers; 0 none). A failure turns Bluetooth off cleanly
     * (the start refused, or the dongle given up: "not enough memory ..."). */
    uint32_t heap_now, heap_peak, mem_fail_bytes;
    uint8_t  mem_fail_what;
} bt_port_info_t;
void bt_port_info(bt_port_info_t *out);

/* A dongle is attached and the port's driver has it (gpSP: never power-
 * restart the USB port under it, as with nspire_usbaudio_active()). */
int bt_port_usb_active(void);
/* Anything of the driver is still the OS's (attach under way, transfers). */
int bt_port_owns_usb(void);

/* Several lines of counters and state (the USB layer's, BTstack's). */
void bt_port_diag(char *buf, size_t size);

/* ---- BTstack pieces, for a host that wires BTstack itself ----------------- */

/* const hci_transport_t * (void here so this header needs no BTstack). */
const void *bt_port_transport(void);
/* The key store: *impl is a const btstack_tlv_t *, *context its context.
 * bt_port_start() makes it BTstack's (btstack_tlv_set_instance) and gives
 * HCI the link-key database on it before each power-on. */
void bt_port_tlv(const void **impl, void **context);
int bt_port_tlv_dirty(void);

/* The stop's step markers (bt_port_config_t.stop_step): what NULL starts
 * the count again (the stop's beginning); a step's name: logged as
 * "bt stop: step N: <what>" and handed to stop_step before the step runs.
 * Also for the profiles' stop (nspire_bt_stop_within). */
void bt_port_stop_step(const char *what);
/* The bring-up's markers, the same way: "bt start: step N: <what>" (the USB
 * layer's first look at a dongle, the firmware files read, BTstack's power-on,
 * the firmware upload, WORKING, BTstack's power-off), each before it runs. */
void bt_port_start_step(const char *what);
/* (r19-bt) What the switch is waiting for: 1 Bluetooth asked on and not up yet
 * (the dongle's start-up runs), 2 asked off and not down yet (a start-up under
 * way is finished first: a switch in the middle of the firmware upload would
 * leave the chip half patched; then BTstack halts), 0 neither. */
int bt_port_switching(void);
/* (r19-lat) The received ACL packets the next poll will hand BTstack, read in
 * place and left where they are: the i-th one (0 the oldest) as the
 * controller sent it (its 4-byte HCI ACL header first) and its length; NULL
 * past the last one, or with no dongle working. MAIN, between polls (the
 * rings stand still while the CPU's interrupts are off). */
const uint8_t *bt_port_rx_acl(unsigned i, unsigned *len);
/* The packet the transport is handing BTstack right now (inside a poll; NULL
 * outside one), with its H4 type: what a profile's handler sees the bytes of
 * the packet that brought its event. */
const uint8_t *bt_port_rx_now(unsigned *len, uint8_t *type);

/* ---- the log --------------------------------------------------------------- */

/* A line (MAIN). "[  12.345] " is put in front. Also for the profiles. */
void bt_port_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* Lines made so far (to see whether there are new ones). */
uint32_t bt_port_log_count(void);
/* The newest line (back 0) or older ones; "" past what is kept. */
const char *bt_port_log_recent(unsigned back);
/* The whole log as text: the first lines (kept for good), a note of what was
 * dropped, the latest lines. Returns the length (truncated to size - 1). */
size_t bt_port_log_text(char *buf, size_t size);
/* The same written into an open FILE * (no buffer taken): 0, or < 0. */
int bt_port_log_fwrite(void *file);
/* The same into a file (rewritten). 0, or < 0. A file write: not mid-frame. */
int bt_port_log_save(const char *path);

#ifdef __cplusplus
}
#endif

#endif
