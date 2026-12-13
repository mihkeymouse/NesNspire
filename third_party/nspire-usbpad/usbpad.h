/* nspire-usbpad: USB gamepads on TI-Nspire CX / CX II (Ndless).
 *
 * Public API, used from the program's main task only (the one that calls
 * usbpad_init). usbpad_poll() decodes queued reports and advances controller
 * setup, including asynchronous output. Initialization and shutdown may
 * wait for the OS.
 *
 *   usbpad_init(USBPAD_AUTO);              once, at start-up
 *   each frame:
 *     usbpad_poll();                       decode what the USB side delivered
 *     while (usbpad_next_event(&ev)) ...   connect / disconnect toasts
 *     usbpad_state(0)->buttons             player 1 (usbpad_state(1): player 2)
 *   usbpad_shutdown();                     before exit (idempotent)
 *
 * Players: up to USBPAD_PLAYERS pads. The first pad attached is player 0
 * ("Controller 1"); a pad that is unplugged frees its slot and the other pad
 * keeps its own. A third pad waits and takes the first slot that frees.
 * On unplug every button of that player reads as released at once.
 */
#ifndef NSPIRE_USBPAD_H
#define NSPIRE_USBPAD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define USBPAD_PLAYERS 2

/* The API revision, for programs built against several versions of this
 * library: 1 had no macro; 2 added usbpad_set_wait_hook(), usbpad_dropped()
 * and the fields at the end of struct usbpad_os_info (src/backend_os.h);
 * 3 added USBPAD_EV_FAILED (a pad that stopped answering, which level 2
 * posted as USBPAD_EV_UNSUPPORTED) and usbpad_os_info()->callbacks;
 * 4 added usbpad_detail() and the driver's bring-up lines in usbpad_diag();
 * 5 added usbpad_shutdown_pending() for callbacks that outlive shutdown;
 * 6 added the bring-up steps (USBPAD_STEP_*), the step/ep/err fields at the
 * end of struct usbpad_event, usbpad_event_detail(), and the bring-up trace
 * (usbpad_trace_next(), usbpad_trace_text()).
 * 7 (2026-11-15, R11w) added the steps after USBPAD_STEP_CLOSE (every abort,
 * free and close with the OS's status, the detach's end, a transfer retired
 * after its late callback, OUT packets handed to and sent from the IN
 * completion), a CLOSE record for every close (it was only for a refusal or
 * an aborted live OUT), and Backend A's OUT-from-the-IN-completion rule and
 * shutdown bound (src/backend_os.h).
 * 8 added usbpad_poll_input() for sampling buttons between setup ticks.
 * Only additions otherwise: nothing else from level 1 changed. */
#define USBPAD_API_LEVEL 8

/* usbpad_state()->buttons. Face buttons are positional:
 * SOUTH = Xbox A / PS Cross / Nintendo B, EAST = Xbox B / Circle / Nintendo A. */
enum {
    USBPAD_UP     = 1u << 0,  /* D-pad bits are also set by the hat and by the */
    USBPAD_DOWN   = 1u << 1,  /* left stick past the on threshold (see        */
    USBPAD_LEFT   = 1u << 2,  /* struct usbpad_config)                         */
    USBPAD_RIGHT  = 1u << 3,
    USBPAD_SOUTH  = 1u << 4,
    USBPAD_EAST   = 1u << 5,
    USBPAD_WEST   = 1u << 6,
    USBPAD_NORTH  = 1u << 7,
    USBPAD_L1     = 1u << 8,
    USBPAD_R1     = 1u << 9,
    USBPAD_L2     = 1u << 10, /* also set by the analog trigger past on threshold */
    USBPAD_R2     = 1u << 11,
    USBPAD_SELECT = 1u << 12, /* Back / View / Share / Create / Minus */
    USBPAD_START  = 1u << 13, /* Start / Menu / Options / Plus */
    USBPAD_HOME   = 1u << 14, /* Guide / PS / Home */
    USBPAD_L3     = 1u << 15, /* left stick click */
    USBPAD_R3     = 1u << 16, /* right stick click */
    USBPAD_AUX    = 1u << 17  /* Capture / touchpad click / mic button */
};
#define USBPAD_DPAD    (USBPAD_UP | USBPAD_DOWN | USBPAD_LEFT | USBPAD_RIGHT)
#define USBPAD_THUMB   (USBPAD_L3 | USBPAD_R3)
#define USBPAD_NBUTTONS 18    /* bits 0..17 above; higher bits are never set */

/* Pad families (usbpad_state()->kind, struct usbpad_event.kind). */
enum {
    USBPAD_KIND_NONE = 0,     /* "USB device" (no class claimed it) */
    USBPAD_KIND_HID,          /* "USB gamepad": generic HID joystick/gamepad */
    USBPAD_KIND_XINPUT,       /* "Xbox 360": wired, interface FF/5D/01 */
    USBPAD_KIND_GIP,          /* "Xbox One": wired, interface FF/47/D0 */
    USBPAD_KIND_DS4,          /* "DualShock 4" */
    USBPAD_KIND_DUALSENSE,    /* "DualSense" (also Edge) */
    USBPAD_KIND_SWITCHPRO,    /* "Switch Pro" */
    USBPAD_KIND_COUNT
};

/* Error codes (negative returns, shared with the internal interfaces). */
enum {
    USBPAD_OK        =  0,
    USBPAD_EIO       = -1,    /* transfer failed */
    USBPAD_ESTALL    = -2,    /* device answered STALL */
    USBPAD_ETIMEDOUT = -3,
    USBPAD_ENOEP     = -4,    /* no such endpoint (e.g. no interrupt OUT) */
    USBPAD_EBUSY     = -5,    /* previous transfer still in flight: retry later */
    USBPAD_EINVAL    = -6,    /* bad argument or malformed descriptor */
    USBPAD_ENOMEM    = -7,    /* no free port / buffer */
    USBPAD_ENOTSUP   = -8,    /* not a game controller, or backend not built/usable */
    USBPAD_ENOPOWER  = -9,    /* device wants more bus power than offered */
    USBPAD_ENODEV    = -10    /* no such device / interface / not running */
};

struct usbpad_state {
    uint32_t buttons;         /* USBPAD_*; all 0 while !connected */
    uint32_t raw;             /* class-defined raw bits (generic HID: bit i = Button i+1) */
    int8_t   lx, ly, rx, ry;  /* -127..127, +x right, +y down (XInput/GIP Y already flipped) */
    uint8_t  lt, rt;          /* 0..255; 0 on pads without analog triggers */
    uint8_t  connected;       /* 1 while a pad holds this player slot */
    uint8_t  kind;            /* USBPAD_KIND_* */
    uint16_t vid, pid;
    uint32_t reports;         /* input reports decoded since this pad connected
                                 (lets the caller spot stale input) */
};

/* usbpad_init flags. AUTO tries every built backend in order; v1 builds only
 * the OS-stack backend ("os"). FORCE_HOST is reserved for an own-EHCI
 * backend that is not built: usbpad_init(USBPAD_FORCE_HOST) returns
 * USBPAD_ENOTSUP. */
#define USBPAD_AUTO       0u
#define USBPAD_FORCE_OS   (1u << 0)
#define USBPAD_FORCE_HOST (1u << 1)

/* 0 when a backend is running (pads can attach from now on), else a negative
 * USBPAD_E* code (usbpad_status() then says why). Idempotent while running.
 * Never blocks for more than about 1 ms. */
int usbpad_init(unsigned flags);

/* usbpad_poll() result bits. */
#define USBPAD_WANT_OS (1 << 0)   /* let the OS run soon (sleep one tick): a
                                     device is waiting to attach, etc. */
#define USBPAD_EVENTS  (1 << 1)   /* usbpad_next_event() has something */

/* Non-blocking. Decodes reports, runs the hot-plug state machine and queues
 * events. Safe (returns 0) before init and after shutdown. */
int usbpad_poll(void);

/* Consume queued reports for assigned players and release their buttons on
 * an error or detach. A detach event stays queued for the regular poll.
 * Does not assign players, advance setup timeouts or call the backend. */
void usbpad_poll_input(void);

/* Player 0 or 1. Never NULL: an out-of-range player or an empty slot gives a
 * state with connected = 0 and every button released. The pointer stays
 * valid across calls to either poll. */
const struct usbpad_state *usbpad_state(int player);

/* Number of player slots holding a pad (0..USBPAD_PLAYERS). */
int usbpad_count(void);

/* Stops the backend (closes pipes, retires the OS driver), clears every
 * player slot and drops queued events. Idempotent; usbpad_init() may follow. */
void usbpad_shutdown(void);
/* After shutdown, keep the program resident and let the OS run while this
 * is nonzero: a callback already entered this image. Then give the OS at
 * least 10 more ticks for its final return instructions before unloading. */
int usbpad_shutdown_pending(void);

/* One line for a status bar, e.g. "P1 Xbox 360 045e:028e",
 * "P1 DualSense, P2 USB gamepad", "Unplug and replug the controller",
 * "Controller may need more power", "No controller". Static buffer, rewritten
 * on each call. */
const char *usbpad_status(void);

/* ---- events ---------------------------------------------------------- */

enum {
    USBPAD_EV_CONNECTED = 1,  /* player slot now holds a pad */
    USBPAD_EV_DISCONNECTED,   /* player slot emptied (buttons already released) */
    USBPAD_EV_REPLUG_NEEDED,  /* a pad can't be offered to us: unplug + replug it */
    USBPAD_EV_NEEDS_POWER,    /* the pad wants more bus power than the port gives
                                 (Backend A: the OS said so at attach, or, a
                                 guess, the OS offered the device at device
                                 level only: "may need") */
    USBPAD_EV_UNSUPPORTED,    /* looks like a pad, but no driver could start it,
                                 or its driver gave up on it later (e.g. the
                                 Xbox One / Switch Pro start-up messages could
                                 not be sent, or a Switch Pro stayed silent
                                 through its handshake restarts): a
                                 DISCONNECTED for its player comes first if
                                 it had one */
    USBPAD_EV_FAILED          /* (API level 3) a pad that worked stopped
                                 answering and was given up: its interrupt
                                 IN pipe reported an error and then sent
                                 nothing for about 1 s, or an OUT transfer
                                 the driver needed never completed. As for
                                 UNSUPPORTED: DISCONNECTED for its player
                                 comes first if it had one, the pad stays
                                 dead until it is unplugged (replugging
                                 starts it over), kind/vid/pid say which */
};

/* (API level 6) Where a pad's bring-up got to: struct usbpad_event.step
 * (UNSUPPORTED / FAILED: the step that failed) and struct usbpad_trace.step
 * (every step). usbpad_step_name() gives a short word for each. */
enum {
    USBPAD_STEP_NONE = 0,
    USBPAD_STEP_DESC,         /* descriptors read and checked (in endpoint, packet size) */
    USBPAD_STEP_CLAIM,        /* a driver port taken for the pad */
    USBPAD_STEP_CTL_FORM,     /* the OS's control-request data form probed */
    USBPAD_STEP_OUT_OPEN,     /* interrupt OUT pipe and its transfer opened */
    USBPAD_STEP_CONTROL,      /* a control request (EP0) from the class's start */
    USBPAD_STEP_OUT,          /* an interrupt OUT handed to the OS (queued or refused) */
    USBPAD_STEP_OUT_DONE,     /* interrupt OUT completions (status of the latest) */
    USBPAD_STEP_SET_REPORT,   /* an output report sent as HID SET_REPORT on EP0 */
    USBPAD_STEP_START,        /* the class's start-up (handshake, start packets) */
    USBPAD_STEP_IN_OPEN,      /* interrupt IN pipe opened */
    USBPAD_STEP_LIVE,         /* the pad delivers input */
    USBPAD_STEP_QUIET,        /* bring-up failed: the pad stays attached, silent,
                                 until it is unplugged (the OS keeps running) */
    USBPAD_STEP_REFUSED,      /* the attach was handed back to the OS */
    USBPAD_STEP_GAVE_UP,      /* the class gave a running pad up */
    USBPAD_STEP_OUT_STUCK,    /* an interrupt OUT never completed */
    USBPAD_STEP_IN_ERR,       /* interrupt IN completions with an error */
    USBPAD_STEP_IN_STALE,     /* IN errors, then silence: the pad was given up */
    USBPAD_STEP_DETACH,       /* the OS detached the pad */
    USBPAD_STEP_CLOSE,        /* a pipe closed (API 7: every close, err its status;
                                 arg bit 0: the abort failed, bit 1: an OUT in
                                 flight had been aborted) */
    /* API level 7 (2026-11-15, R11w): */
    USBPAD_STEP_ABORT,        /* a pipe aborted, err the OS's status; arg bit 0: the
                                 IN pipe (else OUT), bit 1: a transfer was in flight,
                                 bit 2: its callback came inside the abort */
    USBPAD_STEP_FREE,         /* the OUT transfer freed, err the OS's status */
    USBPAD_STEP_DETACH_END,   /* the detach is done; arg bit 0: the IN pipe kept (its
                                 callback had not come: retired later), bit 1: the OUT
                                 kept, bit 2: an OUT waiting for the IN completion was
                                 dropped, bits 3-15: polls since the pad's last IN
                                 report; err: its IN reports this attach (capped) */
    USBPAD_STEP_RETIRE,       /* a pipe / transfer kept at a detach retired after its
                                 late callback; arg bit 0 IN, bit 1 OUT; err status */
    USBPAD_STEP_OUT_DEFER,    /* an OUT from the main task handed to the IN completion
                                 (sent from the OS's USB task); arg the bytes */
    USBPAD_STEP_OUT_CB,       /* OUTs sent from inside the IN completion (counted there,
                                 recorded by the main task): arg how many, err the
                                 latest usbd_transfer status (2 = queued) */
    USBPAD_STEP_COUNT
};

struct usbpad_event {
    uint8_t     type;         /* USBPAD_EV_* */
    int8_t      player;       /* 0/1 for CONNECTED/DISCONNECTED, else -1 */
    uint8_t     kind;         /* USBPAD_KIND_* (NONE when unknown) */
    uint16_t    vid, pid;     /* 0 when unknown */
    const char *name;         /* usbpad_kind_name(kind), never NULL */
    /* (API level 6) UNSUPPORTED / FAILED only, else 0: */
    uint8_t     step;         /* USBPAD_STEP_* that failed */
    uint8_t     ep;           /* the endpoint involved (bEndpointAddress), 0 = none / EP0 */
    int16_t     err;          /* > 0: the OS's usbd_status (TI's table, see
                                 usbpad_trace_text), < 0: USBPAD_E*, 0: none */
};

/* Takes the oldest queued event: 1 and fills *ev, or 0 when none. The queue
 * holds 8 events; on overflow the oldest is dropped. Main task only. */
int usbpad_next_event(struct usbpad_event *ev);

/* Toast text for an event into buf (always NUL-terminated if size > 0):
 *   "Controller 1 connected (Xbox 360)", "Controller 2 disconnected",
 *   "Plug the controller in again", "Controller may need more power",
 *   "Controller not supported (2563:0575)",
 *   "Controller stopped responding (045e:02ea)" (FAILED, 41 characters).
 * Returns the length written (excluding the NUL). */
int usbpad_event_text(const struct usbpad_event *ev, char *buf, unsigned size);

/* "Xbox 360", "DualShock 4", "DualSense", "Switch Pro", "Xbox One",
 * "USB gamepad"; "USB device" for NONE or an unknown value. */
const char *usbpad_kind_name(int kind);

/* (2026-11-15) The pad family this library knows a device as by its USB
 * vendor:product (DualShock 4, DualSense, Switch Pro, ...), USBPAD_KIND_NONE
 * if none: pads the library takes by interface class alone (Xbox, generic
 * HID) are not listed. Pure table lookup, no state: callable from any task,
 * the OS's USB task included, before init and after shutdown. For another
 * USB driver that must leave a game controller's other interfaces alone
 * (gpSP's USB audio driver and the PlayStation pads' audio interfaces). */
int usbpad_known_kind(uint16_t vid, uint16_t pid);
#define USBPAD_HAS_KNOWN_KIND 1

/* (API level 4) The driver's own word, at most 48 characters, on how the
 * pad in a player slot is coming up, for a status page: the pads that need
 * start-up packets say where they are, e.g. "Xbox One: started, 12
 * reports", "Xbox One: no answer to power-on (try 2 of 4)". Other pads give
 * their kind name. player -1: the latest pad the driver gave up after it
 * attached (the reason behind its UNSUPPORTED / FAILED event), e.g. "Xbox
 * One: start packets not sent (error -1)". "" when there is nothing to say
 * (empty slot, not running). Returns the length written. Main task only. */
int usbpad_detail(int player, char *buf, unsigned size);

/* (API level 6) "start: transfer failed (ep 01)", "opening input: OS 11 not
 * supported (ep 82)": the step and error of an UNSUPPORTED / FAILED event,
 * for a status page or a log; "" for other events. Returns the length. */
int usbpad_event_detail(const struct usbpad_event *ev, char *buf, unsigned size);

/* (API level 6) Short word for a USBPAD_STEP_*: "start", "out", ... */
const char *usbpad_step_name(int step);

/* ---- bring-up trace (API level 6) ------------------------------------- */

/* Every bring-up step and every failed transfer, for the program's
 * controller log. Kept in two small rings (the OS's USB task's and the main
 * task's, 32 records each, the newest kept); reading is cheap and never
 * waits. Records the main task did not read in time are counted in seq
 * gaps. Main task only. */
struct usbpad_trace {
    uint32_t seq;             /* 1, 2, ... per ring and run; a gap = records lost */
    uint32_t poll;            /* usbpad_poll() calls since init when it happened
                                 (completions: when the main task saw them) */
    uint16_t vid, pid;        /* the pad's, 0 = not known yet */
    uint8_t  step;            /* USBPAD_STEP_* */
    uint8_t  ep;              /* endpoint (bEndpointAddress), 0 = none / EP0 */
    int8_t   port;            /* driver port 0..3, -1 = none */
    char     task;            /* 'U' the OS's USB task (attach, detach, start),
                                 'M' the main task, 'C' completion callbacks
                                 (counted there, recorded at the next poll) */
    int16_t  err;             /* >= 0: the OS's usbd_status (2 = queued, in
                                 progress); < 0: USBPAD_E* */
    uint16_t arg;             /* OUT / SET_REPORT: bytes; CONTROL:
                                 bmRequestType << 8 | bRequest; OUT_DONE /
                                 IN_ERR: completions counted; START / LIVE:
                                 kind; QUIET: the step that failed; IN_OPEN:
                                 packet size */
};
/* The oldest record not read yet, both rings in time order: 1 and *t
 * filled, or 0 when there is none. */
int usbpad_trace_next(struct usbpad_trace *t);
/* One record as a log line (no newline), e.g.
 * "U p0 057e:2009 out ep01 2B: queued (OS 2 in progress)". Returns the
 * length; buf always NUL-terminated if size > 0. */
int usbpad_trace_text(const struct usbpad_trace *t, char *buf, unsigned size);

/* ---- tuning ------------------------------------------------------------ */

struct usbpad_config {
    uint8_t stick_dpad;       /* 1 (default): left stick also drives the D-pad */
    uint8_t on_pct;           /* stick/trigger "pressed" threshold, % of full (default 50) */
    uint8_t off_pct;          /* release threshold, % (default 35); must be < on_pct */
};
void usbpad_get_config(struct usbpad_config *cfg);
/* Ignores an invalid config (on_pct 1..100, off_pct < on_pct) and returns
 * USBPAD_EINVAL; 0 on success. Takes effect from the next usbpad_poll(). */
int  usbpad_set_config(const struct usbpad_config *cfg);

/* ---- program hooks ------------------------------------------------------ */

/* OS helpers the program already has, for the library to use. Call at any
 * time (best before usbpad_init); they stay set across init and shutdown.
 * NULL = the program has none (the default). The library calls them only
 * from the main task, inside usbpad_poll() and usbpad_shutdown().
 *   sleep_tick  let the OS run for about one tick (gpSP: nspire_os_sleep).
 *               usbpad_shutdown() uses it to wait (up to about 0.5 s) for a
 *               USB callback that is half-way through, e.g. an attach
 *               waiting on the pad, so that it leaves the library before the
 *               program exits (about 0.5 s, and up to about 7 s for an attach
 *               blocked in a control request: see usbpad_set_wait_hook). Without it shutdown can't wait: it then keeps
 *               the backend's buffers rather than free them under a callback.
 *   port_probe  1 = something is plugged into the USB port, 0 = nothing,
 *               -1 = can't tell (gpSP: nspire_usb_plugged, a read-only
 *               register peek). Read while no pad is attached: on 0 the
 *               backend asks for no OS time and posts no "Plug the
 *               controller in again" hint. */
void usbpad_set_hooks(void (*sleep_tick)(void), int (*port_probe)(void));

/* Optional, MAIN task. usbpad_shutdown() may have to wait for a USB attach
 * that is blocked in the OS on the pad (up to about 7 s: a control request
 * to a pad that NAKs; leaving sooner would let the OS return into freed
 * program code). It calls waiting() once when that wait passes about half a
 * second, so the program can say "waiting for USB" or log it. NULL = none.
 * Needs sleep_tick (usbpad_set_hooks) to wait at all. */
void usbpad_set_wait_hook(void (*waiting)(void));

/* Input reports the library lost since usbpad_init() because the main task
 * polled too rarely (the two-slot ring overwrote them); 0 before init. */
uint32_t usbpad_dropped(void);

/* Diagnostics for logs and bug reports: "key=value" lines from the backend
 * that is running, or that ran or failed to start last (resolved OS
 * addresses, transfer conventions found, report and error counters, last OS
 * error). buf is always NUL-terminated if size > 0; returns the length the
 * whole text needs, like snprintf. "" before any usbpad_init(). */
int  usbpad_diag(char *buf, unsigned size);

#ifdef __cplusplus
}
#endif

#endif
