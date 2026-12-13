/* nspire-usbpad internal interfaces: class drivers, backends, and the
 * hand-off between the backend's USB context and the main task.
 *
 * Execution contexts (who may call what):
 *   MAIN     the task that calls usbpad_init/poll/shutdown (gpSP's main loop).
 *   USB      the backend's callback context. Backend A: the OS USB task that
 *            runs match/attach/detach and the interrupt-IN completion
 *            callback. Whether that callback ever runs in IRQ context, or
 *            while MAIN spins without sleeping, is UNVERIFIED (brief gate G2);
 *            the code below assumes it may preempt MAIN at any instruction.
 *   ANY      either.
 * Rules for everything reachable from USB context (core, desc, every class's
 * match()/start(), every backend callback):
 *   - no Ndless syscalls (they go through the svc gateway, whose single
 *     shared return slot MAIN may be using): no malloc/free, printf, file I/O,
 *     sleep, nl_* ... memcpy/memset/memcmp from newlib are plain code and fine.
 *     `make armcheck` enforces this for every non-backend object by checking
 *     its undefined symbols against an allowlist.
 *   - never spin-wait on MAIN: MAIN can't run while USB context is running.
 *
 * Memory ordering: every target is an ARM926EJ-S, a single in-order core.
 * Another task or an IRQ handler on that same core sees stores in program
 * order, so ordering between USB and MAIN contexts only needs the compiler
 * not to reorder or cache: usbpad_barrier() is a compiler barrier, nothing
 * more. (No DMB on ARMv5; the CP15 "drain write buffer" op matters only for
 * DMA/device visibility, which this layer never relies on.) Shared words are
 * aligned 32-bit or 8-bit and written by exactly one context in each state,
 * so single loads/stores are atomic. A multi-core port would need real
 * barriers here.
 */
#ifndef USBPAD_INTERNAL_H
#define USBPAD_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include "../usbpad.h"

#define usbpad_barrier() __asm__ __volatile__("" ::: "memory")

/* C99 compile-time check (file scope). */
#define USBPAD_STATIC_ASSERT(cond, tag) typedef char usbpad_sa_##tag[(cond) ? 1 : -1]

#define USBPAD_MAX_PORTS  4     /* attached pads tracked (2 play + waiting/leaving) */
#define USBPAD_HID_LEN_UNKNOWN 0xFFFF
#define USBPAD_REPORT_MAX 64    /* bytes kept per interrupt-IN report (longer: cut) */
#define USBPAD_DRV_PRIV   1024  /* per-port class state, see struct usbpad_drv */

/* ---- descriptors as the classes see them -------------------------------- */

struct usbpad_ep {
    uint8_t  addr;              /* bEndpointAddress (bit 7 = IN); 0 = none */
    uint8_t  interval;          /* bInterval */
    uint16_t maxpkt;            /* wMaxPacketSize & 0x7FF */
};

/* One interface (one alternate setting) of the device. vid/pid/release come
 * from the device descriptor and are filled by the backend; the rest by
 * usbpad_desc_iface() from the configuration descriptor. */
struct usbpad_iface {
    uint16_t vid, pid, release;     /* idVendor, idProduct, bcdDevice */
    uint8_t  number, alt;           /* bInterfaceNumber, bAlternateSetting */
    uint8_t  cls, subclass, protocol; /* bInterfaceClass/SubClass/Protocol */
    uint8_t  num_ifaces;            /* bNumInterfaces of the configuration */
    uint8_t  max_power;             /* bMaxPower, units of 2 mA (0 = unknown) */
    uint16_t hid_report_len;        /* report-descriptor length from the HID
                                       descriptor (class 3 only), 0 = none,
                                       USBPAD_HID_LEN_UNKNOWN = a HID
                                       interface whose HID descriptor the
                                       backend could not see (class_hid.c asks
                                       the device) */
    struct usbpad_ep in, out;       /* first interrupt IN / OUT endpoint */
    const uint8_t *cfg;             /* whole config descriptor: valid ONLY during */
    uint16_t cfg_len;               /* match() and start(), NULL afterwards */
};

/* ---- transport a backend offers a class --------------------------------- */

struct usbpad_xport {
    void *ctx;                      /* backend's; valid until the port is FREE again */
    /* Control transfer on EP0. Blocking, len <= 1024. No bound of our own:
     * Backend A waits as long as the OS's control timeout (UNVERIFIED on
     * TI; NetBSD's default is 5 s) on a device that NAKs. ONLY from
     * start() (USB context): MAIN must never block on the USB task.
     * type = bmRequestType (bit 7 = IN). *got (may be NULL) = bytes moved:
     * an UPPER BOUND on a backend that can't count a short reply (Backend A
     * reports the requested length then, the tail reads 0), so never
     * decide anything from got < len, and check content, not length.
     * 0, USBPAD_ESTALL, USBPAD_ETIMEDOUT or USBPAD_EIO. */
    int (*control)(void *ctx, uint8_t type, uint8_t req, uint16_t val,
                   uint16_t idx, void *buf, uint16_t len, unsigned *got);
    /* Interrupt OUT, len <= 64, no ZLP. NEVER blocks: the data is copied and
     * queued. From start() or tick(). 0 queued, USBPAD_ENOEP (no OUT
     * endpoint), USBPAD_EBUSY (previous OUT still in flight: retry next
     * tick), USBPAD_EIO (device gone/broken). May be NULL = no OUT at all.
     * MAIN checks the port is LIVE right before tick(), but the device can
     * still detach between that check and this call: the backend must then
     * return USBPAD_EIO without touching OS objects it has already freed
     * (keep ctx in backend-owned static storage indexed by port id). */
    int (*intr_out)(void *ctx, const void *buf, unsigned len);
    /* (2026-11-14) HID SET_REPORT(Output) on EP0: buf[0] is the report id
     * (sent as the data's first byte, as the HID spec wants for numbered
     * reports), len <= 64. The HID way to send an output report to a pad
     * with no interrupt OUT endpoint, or one whose interrupt OUT the OS
     * refused. BLOCKING, ONLY from start() (USB context), HID interfaces
     * (class 3) only. 0, USBPAD_ENOTSUP (not here / not HID), or the
     * control() errors. May be NULL. */
    int (*set_report)(void *ctx, const void *buf, unsigned len);
};

/* ---- class drivers ------------------------------------------------------ */

/* Decoded input of one pad, written by the class's report(). Core turns it
 * into the public struct usbpad_state (adds stick->D-pad, trigger->L2/R2). */
struct usbpad_input {
    uint32_t buttons;               /* USBPAD_* the pad reports itself, hat
                                       already mapped with usbpad_hat_bits();
                                       set L2/R2 only for digital triggers */
    uint32_t raw;                   /* class-defined raw bits (HID: Button i+1) */
    int8_t   lx, ly, rx, ry;        /* -127..127, +x right, +y down: use the
                                       usbpad_axis_* helpers */
    uint8_t  lt, rt;                /* 0..255, 0 = no analog trigger */
};

/* Text builder (core, pure, ANY context): what a class's diag writes with,
 * since class objects may not call printf (armcheck). Always NUL-terminated
 * when size > 0; len counts what the whole text needed, like snprintf. */
struct usbpad_text { char *buf; unsigned size, len; };
void usbpad_text_init(struct usbpad_text *t, char *buf, unsigned size);
void usbpad_text_put(struct usbpad_text *t, const char *s);
void usbpad_text_dec(struct usbpad_text *t, long v);
void usbpad_text_hex4(struct usbpad_text *t, unsigned v);

struct usbpad_drv;
/* MAIN. One line (no newline) on how the class's bring-up of this pad
 * stands. brief: for a status page, at most 48 characters ("Xbox One:
 * waiting for the pad"); else the counters for the log. */
typedef void (*usbpad_diag_fn)(const struct usbpad_drv *drv, int brief, struct usbpad_text *t);

/* Per-port class state. Lives in static storage inside the port (no malloc
 * in USB context); zeroed before start(); kept until the port is FREE. */
struct usbpad_drv {
    const struct usbpad_iface *ifc; /* the port's copy (ifc->cfg only in start()) */
    uint8_t kind;                   /* preset to class->kind; start() may refine
                                       it (e.g. DS4 vs DualSense) */
    int8_t  player;                 /* -1 until core assigns a player slot, then
                                       0/1 (MAIN writes it; tick() may read it,
                                       e.g. to set the player LED) */
    int8_t  failed;                 /* 0, or the error usbpad_drv_fail() was
                                       given (core reads it after tick()) */
    usbpad_diag_fn diag;            /* NULL, or set by start(): the class's
                                       bring-up line for usbpad_diag() /
                                       usbpad_detail() (2026-11-14) */
    union {
        uint8_t  b[USBPAD_DRV_PRIV];
        uint32_t w[USBPAD_DRV_PRIV / 4];  /* 4-byte alignment for casts */
    } priv;
};

/* match() scores. Highest score wins; ties go to the earlier class in the
 * registry (specific classes first, generic HID last). Same numbers as the
 * OS stack's UMATCH_* (SDK usbdi.h) so Backend A can return them as is. */
#define USBPAD_MATCH_NONE   0
#define USBPAD_MATCH_IFACECLASS 3   /* UMATCH_IFACECLASS */
#define USBPAD_MATCH_CLASS  5       /* UMATCH_IFACECLASS_IFACESUBCLASS_IFACEPROTO */
#define USBPAD_MATCH_VIDPID 13      /* UMATCH_VENDOR_PRODUCT */

struct usbpad_class {
    const char *name;               /* short id: "hid", "xinput", ... */
    uint8_t kind;                   /* default USBPAD_KIND_* */
    /* ANY context, pure, fast. 0 = not mine, else a USBPAD_MATCH_* score.
     * Called only after core rejected TI devices (VID 0x0451) and hubs. */
    int  (*match)(const struct usbpad_iface *ifc);
    /* USB context, once per attach, before the IN pipe opens. May use
     * xp->control (blocking) and xp->intr_out. 0 = running; USBPAD_ENOTSUP =
     * not a game controller after all (decline silently, e.g. a HID
     * keyboard); any other <0 = a pad we failed to start (core posts
     * USBPAD_EV_UNSUPPORTED). May be NULL (nothing to do). */
    int  (*start)(struct usbpad_drv *drv, const struct usbpad_xport *xp);
    /* MAIN, PURE (no I/O, no globals except drv->priv). Decode one
     * interrupt-IN report (len <= USBPAD_REPORT_MAX). *in holds the previous
     * input: update what this report carries, leave the rest. Return 1 if it
     * was an input report (core counts it), 0 if not (reply, ACK, unknown
     * report ID). May record work for tick() in drv->priv. */
    int  (*report)(struct usbpad_drv *drv, const uint8_t *buf, unsigned len,
                   struct usbpad_input *in);
    /* MAIN, once per usbpad_poll() after reports, while the port is live.
     * For OUT work only (GIP ACKs, Switch handshake steps, LEDs) through
     * xp->intr_out, which never blocks. Never xp->control. May be NULL. */
    void (*tick)(struct usbpad_drv *drv, const struct usbpad_xport *xp);
};

/* MAIN, from tick() (or report()). The pad cannot deliver input: OUT traffic
 * it needs failed with err (e.g. the GIP power-on or the Switch Pro
 * handshake), and nothing the class can still do will fix it. After the
 * current tick() returns, core posts USBPAD_EV_DISCONNECTED if the pad held
 * a player slot, then USBPAD_EV_UNSUPPORTED (kind, vid, pid) once (FAILED
 * when the backend had seen the pad stop answering, usbpad_port_stalled), frees the
 * slot for another pad and stops calling report()/tick() for this port
 * until the device detaches. Only sets drv->failed (first error wins), so
 * class tests can check it without core. Don't call it for an optional OUT
 * (player LEDs): stop sending and keep decoding instead.
 * From start() (2026-11-14): start() returns 0, the attach goes on (the IN
 * pipe opens, the device stays the driver's), and the core posts
 * UNSUPPORTED at its first poll of the port, without a CONNECTED first.
 * Backend A also retains a failed start quietly until detach, except
 * ENOTSUP (not a game controller). This avoids handing a recognised but
 * failed pad to another OS driver after partially starting it. */
void usbpad_drv_fail(struct usbpad_drv *drv, int err);

/* MAIN. The bring-up lines of every live port whose class set drv->diag
 * ("gip 045e:0b12: ...\n" each), then the last pad a class gave up
 * ("gave up: ...\n"). For a backend's diag(). Returns the length needed. */
int usbpad_class_diag(char *buf, unsigned size);

/* Class registry, in usbpad_core.c. Each class lives in src/class_<id>.c and
 * defines exactly one (strong) `const struct usbpad_class usbpad_class_<id>`.
 * usbpad_core.c alone re-declares them weak, so a class whose file does not
 * exist yet reads as NULL and is skipped. Order = tie-break order. */
extern const struct usbpad_class usbpad_class_sony;      /* class_sony.c: DS4 + DualSense */
extern const struct usbpad_class usbpad_class_switchpro; /* class_switchpro.c */
extern const struct usbpad_class usbpad_class_gip;       /* class_gip.c: Xbox One */
extern const struct usbpad_class usbpad_class_xinput;    /* class_xinput.c: Xbox 360 */
extern const struct usbpad_class usbpad_class_hid;       /* class_hid.c: generic HID */
extern const struct usbpad_class *const usbpad_classes[];  /* entries may be NULL */
extern const unsigned usbpad_class_slots;                  /* entries in usbpad_classes */
unsigned usbpad_class_count(void);                         /* non-NULL entries */
/* MAIN, while stopped: make usbpad_port_start() match against tab instead of
 * the registry (tests, tools); tab = NULL restores the registry. */
void usbpad_use_classes(const struct usbpad_class *const *tab, unsigned n);

/* ---- normalisation helpers for report() (pure, ANY context) ------------- */

int8_t   usbpad_axis_u8(uint8_t v);          /* 0..255, centre 0x80 -> -127..127 */
int8_t   usbpad_axis_s16(int32_t v);         /* -32768..32767 -> -127..127; pass
                                                -v to flip (XInput/GIP Y) */
int8_t   usbpad_axis_range(int32_t v, int32_t min, int32_t max); /* linear, clamped */
uint8_t  usbpad_trigger_range(int32_t v, int32_t min, int32_t max); /* -> 0..255 */
/* Hat direction 0..7 = N, NE, E, SE, S, SW, W, NW -> D-pad bits; any other
 * value (centre / null state) -> 0. Classes convert their own encoding first
 * (HID: (v - logical_min) when 0..7, else centre). */
uint32_t usbpad_hat_bits(int dir);

/* ---- backends ----------------------------------------------------------- */

struct usbpad_backend {
    const char *name;               /* "os" */
    unsigned force_flag;            /* USBPAD_FORCE_* that selects only this one */
    /* MAIN. Register with the USB side; <= ~1 ms. 0 = running; <0 = can't
     * run here (core tries the next backend). From the moment it returns 0
     * the backend may call the usbpad_port_* functions from USB context. */
    int  (*init)(unsigned flags);
    /* MAIN, idempotent. On return no backend code runs in USB context any
     * more and no usbpad_port_* / usbpad_notice call is in progress or will
     * follow (Backend A: abort + close pipes, then usbshim_retire, waiting
     * through usbpad_prog_hooks.sleep_tick). Core then resets every port
     * itself. If the backend could not wait (no sleep_tick), a class start()
     * may still be running: core keeps each drv->ifc pointing at a valid
     * (zeroed) iface, and the backend must fail every control()/intr_out()
     * from then on, so start() backs out on its first transfer. */
    void (*shutdown)(void);
    /* MAIN, every usbpad_poll(), may be NULL. Housekeeping; returns
     * USBPAD_WANT_OS when the OS should get CPU time soon, else 0. */
    int  (*poll)(void);
    /* MAIN, may be NULL. Text for usbpad_status() when no pad is attached and
     * nothing newer happened, e.g. "This OS has no USB driver calls". NULL
     * result = use the default. */
    const char *(*status)(void);
    /* MAIN, may be NULL. usbpad_diag(): "key=value" lines for logs, while
     * running and after shutdown or a failed init. Same return convention as
     * snprintf (buf NUL-terminated when size > 0). May use libc. */
    int  (*diag)(char *buf, unsigned size);
};

/* Backend registry (usbpad_core.c), weak like the classes: src/backend_<id>.c
 * defines `const struct usbpad_backend usbpad_backend_<id>`. */
extern const struct usbpad_backend usbpad_backend_os;    /* backend_os.c */

/* The program's OS helpers, as usbpad_set_hooks() left them (usbpad.h has
 * what each does). Backends read them in MAIN only: poll() and shutdown(). */
struct usbpad_hooks {
    void (*sleep_tick)(void);
    int  (*port_probe)(void);
    void (*waiting)(void);          /* usbpad_set_wait_hook() */
};
extern struct usbpad_hooks usbpad_prog_hooks;

/* Start a specific backend (tests, tools). Same contract as usbpad_init(). */
int usbpad_init_backend(const struct usbpad_backend *be, unsigned flags);

/* ---- backend -> core hand-off (called by backends) ---------------------- */
/*
 * Port life cycle; each transition is made by exactly one context:
 *
 *   FREE --claim (USB)--> CLAIMED --live (USB)--> LIVE --release (USB)--> GONE
 *     ^                      |                                             |
 *     +----release (USB)-----+                 MAIN, next usbpad_poll() ---+
 *                                              (DISCONNECTED, buttons up)
 *
 * MAIN ignores CLAIMED ports, decodes LIVE ones, and hands GONE ones back to
 * FREE after its last use, so a backend may reuse its per-port storage (index
 * it by port id) as soon as usbpad_port_claim() returns that id again.
 * Ports are not reused before MAIN has seen them leave, so with
 * USBPAD_MAX_PORTS > USBPAD_PLAYERS a quick unplug/replug between two polls
 * still works.
 */

/* USB. Reserve a free port: its id (0..USBPAD_MAX_PORTS-1) or USBPAD_ENOMEM. */
int  usbpad_port_claim(void);

/* USB, on a CLAIMED port. Copies *ifc (cfg pointer kept only for this call),
 * matches a class (USBPAD_ENOTSUP if none), zeroes the drv state and runs the
 * class start(). xp must stay valid until the port is FREE again. Returns 0
 * or the start() error; on any error the port stays CLAIMED: the backend
 * calls usbpad_port_release(). Failures other than USBPAD_ENOTSUP post
 * USBPAD_EV_UNSUPPORTED. */
int  usbpad_port_start(int port, const struct usbpad_iface *ifc,
                       const struct usbpad_xport *xp);

/* USB, on a CLAIMED port after usbpad_port_start(): the kind its class's
 * start() settled on (DS4 or DualSense from the one Sony class), for the
 * backend's trace and notices; USBPAD_KIND_NONE if no class started. */
uint8_t usbpad_port_kind(int port);

/* USB, on a CLAIMED port after usbpad_port_start() returned, when the
 * backend keeps the attach but silent (a failed bring-up): MAIN's
 * usbpad_class_diag() may then print the class's state ("quiet: ...") until
 * the port is released. No effect if no class started. */
void usbpad_port_quiet(int port);

/* USB, on a CLAIMED port whose start succeeded and whose IN pipe is open:
 * from now on reports are accepted and MAIN will assign a player. */
void usbpad_port_live(int port);

/* USB (the interrupt-IN completion; single producer per port). Copies up to
 * USBPAD_REPORT_MAX bytes into the port's ring. Ignored unless LIVE. Never
 * blocks, no OS calls. */
void usbpad_port_report(int port, const void *buf, unsigned len);

/* USB. Detach, or a failed attach. CLAIMED -> FREE, LIVE -> GONE (MAIN then
 * releases the player's buttons and posts DISCONNECTED). The backend must
 * stop calling usbpad_port_report() for this port before calling this.
 * Ignored for FREE/GONE ports. */
void usbpad_port_release(int port);

/* USB (the interrupt-IN completion). The IN pipe completed with an error
 * (not a cancel): the pad may be stalled and its last report stale. MAIN
 * releases every button of that port at its next poll (reports that arrived
 * before the error are applied first; later ones, after). Ignored unless
 * LIVE. Never blocks. */
void usbpad_port_error(int port);

/* MAIN (the backend's poll()). The backend gave up on a LIVE port (its IN
 * pipe went silent after errors): the same as a class calling
 * usbpad_drv_fail() from tick(), except that the event is FAILED: the
 * player is released, DISCONNECTED and FAILED are posted at the next
 * usbpad_poll(), the port stays dead until it detaches. Ignored unless
 * LIVE. */
void usbpad_port_fail(int port, int err);

/* MAIN (the backend's poll()). The pad stopped answering on a LIVE port
 * (an OUT transfer that never completes): nothing changes now, but if its
 * class then fails it (usbpad_drv_fail, because its OUT calls fail), the
 * event is FAILED instead of UNSUPPORTED. A class that carries on without
 * OUT keeps the pad. Until the port is started again. Ignored unless LIVE. */
void usbpad_port_stalled(int port);

/* USB (the backend's callback context only: single producer). Post
 * USBPAD_EV_REPLUG_NEEDED / _NEEDS_POWER / _UNSUPPORTED; drained into the
 * event queue by the next usbpad_poll(). Up to 4 pending, extra dropped. */
void usbpad_notice(uint8_t type, uint8_t kind, uint16_t vid, uint16_t pid);
/* The same with the facts of a failed bring-up (struct usbpad_event's step,
 * ep, err; API level 6). */
void usbpad_notice_ex(uint8_t type, uint8_t kind, uint16_t vid, uint16_t pid, uint8_t step,
                      uint8_t ep, int err);

/* ---- bring-up trace (usbpad.h, struct usbpad_trace) ---------------------
 * Two single-producer rings: usbpad_trace_usb() only from the backend's USB
 * task (attach, detach, a class start(), never a completion callback: they
 * may run in IRQ context and preempt the task mid-record; they count, and
 * the backend records at its next poll), usbpad_trace_main() only from MAIN.
 * No-ops while stopped. Never block. */
struct usbpad_trace_in {
    uint16_t vid, pid;
    uint8_t  step, ep;
    int8_t   port;
    char     task;                  /* main ring only: 'M' or 'C' */
    int16_t  err;
    uint16_t arg;
};
void usbpad_trace_usb(const struct usbpad_trace_in *r);
void usbpad_trace_main(const struct usbpad_trace_in *r);
/* MAIN: the newest n records of both rings as text lines (each "trace: ...\n"),
 * oldest first, into t; for a backend's diag. */
void usbpad_trace_diag(struct usbpad_text *t, unsigned n);
/* The poll count the records carry (core counts usbpad_poll() calls). */
uint32_t usbpad_trace_polls(void);

/* A backend's match callback scores a device without claiming anything with
 * usbpad_match() from usbpad_desc.h (pure, ANY context). */

/* ---- single-producer seqlock ring (exposed for tests) ------------------- */
/*
 * Two slots. Report n (0-based) goes into slot n & 1. The producer marks the
 * slot odd (2n+1) while copying and 2n+2 when done, then bumps count. The
 * consumer never waits: if the producer overwrote the slot under it
 * (seq changed), it skips to the newer report; after 3 tries it gives up
 * until the next poll. The consumer reads the last two reports in order, so
 * a pad whose state is split over two report IDs (or an ACK request followed
 * by input) loses nothing between polls; anything older is counted as
 * dropped.
 */
struct usbpad_ring {
    volatile uint32_t count;        /* reports fully written (producer only) */
    volatile uint32_t seq[2];       /* per slot, see above (producer only) */
    uint8_t len[2];
    uint8_t buf[2][USBPAD_REPORT_MAX];
};
void usbpad_ring_reset(struct usbpad_ring *r);   /* only while no producer runs */
void usbpad_ring_push(struct usbpad_ring *r, const void *buf, unsigned len);
/* Next unread report after *last (consumer's cursor, start at 0 = r->count
 * at reset). 1 = copied into out (USBPAD_REPORT_MAX bytes room), *len set;
 * 0 = nothing (new) readable. *dropped += reports skipped. */
int  usbpad_ring_pop(const struct usbpad_ring *r, uint32_t *last, uint8_t *out,
                     unsigned *len, uint32_t *dropped);

#ifdef USBPAD_HOST_TEST
/* Test hook: called inside usbpad_ring_pop between copying a slot and
 * re-checking its sequence, to simulate a producer preempting the consumer. */
extern void (*usbpad_ring_test_hook)(void);
#endif

#endif
