/* nspire-bt: the dongle's HCI on the TI-Nspire OS's USB host stack.
 * See nspire_usb_hci.h for the contract; the rules this file keeps come
 * from the drivers already proven on the calculator (nspire-usbms,
 * nspire-usbpad, nspire-usbaudio) and gpSP's DEVNOTES ("Hub:", "Hub 2:",
 * "Hub 3:", "R11u", "R11w"):
 *
 * - TI's status ABI (nspire-usbshim usbshim_usb.h): 2 means queued, not an
 *   error; the whole errstr table is checked before the driver registers.
 *   Transfer buffers are TI descriptors {data, 0, 0}; get_xfer_status
 *   writes a BYTE status.
 * - The OS only ever gets the shim's trampolines (match/attach/detach and
 *   the three completions), never this program's code.
 * - Callbacks call no Ndless syscall: the OS functions are resolved to
 *   their addresses in nusb_hci_start() (MAIN) and called directly; the
 *   transfer memory and rings are allocated there too.
 * - R11u: once match said yes, attach returns 0, always. What it cannot
 *   use is kept quietly (no transfer queued) and let go at detach.
 * - R10a: nothing is aborted inside an attach.
 * - R11w / usbms: at detach each pipe is aborted once; a pipe is closed and
 *   a transfer freed only once every transfer on it has called back (TI's
 *   abort calls back inside itself, status 19). What has not called back is
 *   KEPT with its memory block and never touched again: no close_pipe or
 *   free_xfer after the detach returned (the OS frees the device then).
 * - Hub: the OS's pool of transfer blocks is cleaned of TI's stale
 *   "being aborted" mark at every offer and attach, and our own blocks are
 *   unmarked (usbshim_xfer.h); a hub's news is seen through
 *   usbshim_explore.h, so the host can give the OS's task its time.
 * - DMA buffers are 32-byte aligned and line-sized, in front of the CPU's
 *   fields, so the OS's cache invalidate of an IN buffer never eats a
 *   neighbouring write.
 * - Bulk IN transfers ask for exactly wMaxPacketSize, as the interrupt
 *   endpoint's do: a transfer longer than a packet would not end at a
 *   packet that fills it exactly, and the controller sends no zero-length
 *   packet after an HCI packet of a multiple of 64 bytes. Each USB packet
 *   completes; the HCI length fields put the packets together. */
#include "nspire_usb_hci.h"
#include "nusb_ring.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef NUSB_OS_TEST
#define USBSHIM_TEST 1
#else
#include <os.h>
#endif
#include "usbshim.h"
#include "usbshim_usb.h"
#if defined(__has_include)
#if __has_include("usbshim_xfer.h")
#include "usbshim_xfer.h"
#define HAVE_XFER_MARK 1
#endif
#if __has_include("usbshim_awake.h")
#include "usbshim_awake.h"
#define HAVE_AWAKE 1
#endif
#if __has_include("usbshim_explore.h")
#include "usbshim_explore.h"
#define HAVE_EXPLORE 1
#endif
#endif

#define ST(x) ((unsigned) (x) & 0xFFu)
#define BARRIER() __asm__ volatile("" ::: "memory")
#define OS_OK       USBSHIM_USB_OK
#define OS_INPROG   USBSHIM_USB_IN_PROGRESS
#define OS_NODEV    USBSHIM_USB_NO_DEVICE
#define OS_STALLED  USBSHIM_USB_STALLED
#define OS_ABORTED  USBSHIM_USB_ABORTED
#define OS_SHORT    USBSHIM_USB_SHORT_TRANSFER
#define F_SHORT_OK  0x04            /* USBD_SHORT_XFER_OK */
#define F_EXCLUSIVE 0x01            /* USBD_EXCLUSIVE_USE */
#define IVAL_DEFAULT (-1)
/* Transfer time limits (ms). 0 = none (NetBSD's USBD_NO_TIMEOUT; the
 * interrupt pipe's repeating transfer has none either): an IN transfer
 * waits for the dongle as long as it likes, and an OS time-out is an abort
 * inside the OS, which is what TI's stale mark turns into a hang. */
#ifndef NUSB_IN_TIMEOUT_MS
#define NUSB_IN_TIMEOUT_MS  0u
#endif
#ifndef NUSB_OUT_TIMEOUT_MS
#define NUSB_OUT_TIMEOUT_MS 0u
#endif
#define MATCH_YES   5               /* UMATCH_IFACECLASS_IFACESUBCLASS_IFACEPROTO */
/* A control request's time limit (an HCI command, the data form's probe):
 * on hardware each took 1-3 ms (r16's log), so 300 ms is 100 times that;
 * a dead dongle (a hub browned out) then holds MAIN 300 ms, not TI's 5 s. */
#ifndef NUSB_REQ_LIMIT_MS
#define NUSB_REQ_LIMIT_MS 300u
#endif

typedef void *handle;

struct attach_arg {                 /* TI's, words 0-7 (nspire-usbpad backend_os.h) */
    int port, configno, ifaceno, vendor, product, release;
    handle device, iface;
};
struct ti_buffer { void *data; uint32_t zero1, zero2; };

/* ---- the OS's functions ------------------------------------------------- */

#define FUNCTIONS(X) \
    X(ivars, 260) X(iface_desc, 248) X(iface2dev, 240) X(iface2ep, 235) \
    X(dev_desc, 250) X(open_pipe, 227) X(open_pipe_intr, 244) X(close_pipe, 228) \
    X(abort_pipe, 236) X(alloc_xfer, 230) X(free_xfer, 231) X(setup_xfer, 232) \
    X(transfer, 229) X(xfer_status, 234) X(do_request, 245) X(clear_stall, 237) \
    X(errstr, 254)

static struct {
    void *(*ivars)(device_t self);
    const uint8_t *(*iface_desc)(handle iface);
    /* usbd_interface2device_handle, usbd_close_pipe, usbd_free_xfer: TI's
     * return nothing (r0 is left as it was): never read (DEVNOTES "Hub 4").
     * usbd_abort_pipe always says 0. */
    void (*iface2dev)(handle iface, handle *dev);
    const uint8_t *(*iface2ep)(handle iface, unsigned index);
    const uint8_t *(*dev_desc)(handle dev);
    unsigned (*open_pipe)(handle iface, unsigned ep, unsigned flags, handle *pipe);
    /* 7th argument: the length (the SDK declares it uint32_t *, wrongly) */
    unsigned (*open_pipe_intr)(handle iface, unsigned ep, unsigned flags, handle *pipe, void *priv,
                               void *buf, uint32_t len, usbshim_cb cb, int ival);
    void (*close_pipe)(handle pipe);
    unsigned (*abort_pipe)(handle pipe);
    handle (*alloc_xfer)(handle dev);
    void (*free_xfer)(handle xfer);
    void (*setup_xfer)(handle xfer, handle pipe, void *priv, void *buffer, uint32_t len,
                       unsigned flags, uint32_t timeout, usbshim_cb cb);
    unsigned (*transfer)(handle xfer);
    void (*xfer_status)(handle xfer, void **priv, void **buffer, uint32_t *count, uint8_t *status);
    unsigned (*do_request)(handle dev, void *req, void *data);
    /* usbd_do_request_flags (246, optional): the same with its time limit
     * (OS 6.4.0.74 10a08aec; usbd_do_request at 10a08b2c is it with flags 0,
     * no actlen, 5000 ms: the 5 s every request could hold MAIN for) */
    unsigned (*do_request_flags)(handle dev, void *req, void *data, unsigned flags, int *actlen, uint32_t timeout);
    unsigned (*clear_stall)(handle pipe);
    const char *(*errstr)(unsigned status);
} api;

#ifdef NUSB_OS_TEST
extern uintptr_t nusb_os_test_address(unsigned number);
extern int nusb_os_test_ram(const void *p, unsigned len);
#endif

/* ---- transfer memory ------------------------------------------------------- */

#define INTR_BUF  64u               /* >= the interrupt endpoint's wMaxPacketSize */
/* The bulk IN transfers' buffers: one area, a transfer per wMaxPacketSize
 * (rounded to 32): 16 of 64 bytes at full speed (every Bluetooth dongle
 * here), 2 of 512 at high speed. MAIN queues them again at each poll (the
 * default): at 40 polls a second 16 carry a DualSense's 250 reports (500
 * packets) a second with room to spare. */
#define BIN_AREA  1024u
#define OUT_BUF   ((NUSB_ACL_MAX + 31u) & ~31u)
#define CTL_BUF   320u              /* a command (<= 258), or the data form probe */
#define CTL_FAR   288u              /* the probe's second landing place */

enum { M_FREE = 0, M_USED, M_KEPT, M_DRAIN };

struct nusb_asm {                   /* one pipe's packet reassembly (its callback's) */
    uint8_t hdr[4];
    uint8_t hdr_have, dropping;
    uint32_t need, have;            /* 32 bits: an ACL length near 0xFFFF must not wrap */
    struct nring_res res;
};

struct nusb_slot {
    /* DMA buffers first, each a multiple of 32 bytes (the slot is 32-aligned) */
    uint8_t intr_buf[INTR_BUF];
    uint8_t bin_area[BIN_AREA];
    uint8_t out_buf[OUT_BUF];
    uint8_t ctl_buf[CTL_BUF];
    uint8_t req[32];                /* the setup packet (8 bytes; a line of its own) */
    struct ti_buffer intr_desc, bin_desc[NUSB_BIN_XFERS], out_desc, ctl_desc;
    handle dev, iface, intr_pipe, bin_pipe, out_pipe, bin_xfer[NUSB_BIN_XFERS], out_xfer;
    device_t self;
    /* closing: someone (MAIN's stop, or the detach) is aborting and closing
     * the slot: the other leaves it alone. detached: the OS's detach ran for
     * it: MAIN makes no OS call on it after that (it is left KEPT). main_os:
     * MAIN is inside an OS call on its pipes (the detach leaves it then). */
    volatile uint8_t mstate, attaching, closing, detached, main_os;
    volatile uint8_t intr_live, bin_live[NUSB_BIN_XFERS], out_busy, ctl_busy;
    volatile uint8_t intr_aborted, bin_aborted, out_aborted;
    volatile uint8_t out_pend;      /* an OUT waits for the next IN completion to start it */
    volatile uint8_t bin_stalled, out_stalled, bin_error;
    volatile uint8_t in_cb;
    /* suspect: MAIN found it hung or gave it up; replaced: a new offer of
     * the dongle took over while it was still attached (no detach came for
     * it: a hub power-cycled after a brown-out), MAIN retires it */
    volatile uint8_t suspect, replaced;
    volatile uint8_t given_up;      /* MAIN gave this dongle up: its pipes closed, left alone (per slot:
                                       a new dongle's generation never revives a closed one) */
    uint8_t port;                   /* its hub port (the offer's) */
    volatile uint8_t intr_err_run;  /* event pipe errors since its last good completion */
    volatile uint32_t intr_ok;      /* its good completions */
    uint8_t intr_err_polls, intr_fails;   /* MAIN: polls the errors stood; reopens without an event */
    uint32_t intr_ok_seen;
    uint8_t gen8, ifno, ep_intr, ep_bin, ep_bout, n_bin;
    uint16_t bin_step;              /* a bulk IN transfer's share of bin_area */
    uint16_t mps_intr, mps_bin, mps_bout, vid, pid;
    uint32_t gen;
    struct nusb_asm ev, acl;
} __attribute__((aligned(32)));

static struct nusb_slot *slots;
static void *slots_raw, *rings_raw;
#ifdef NUSB_OS_TEST
static void *kept_raw[1024];       /* (the tests stop many times over) */
#else
static void *kept_raw[32];         /* (kept for good: only so leak checkers see them held) */
#endif
static unsigned kept_n;
static struct nring evt_ring, acl_ring, out_ring;

/* ---- state -------------------------------------------------------------- */

static struct nusb_hci_config cfg;
static usbshim_t *shim;
static usbshim_cb t_intr, t_bin, t_bout;
static struct nusb_slot *volatile active;
static volatile device_t matched_self;
/* The idle word (bt_port_idle_word): match/attach/detach set it (a plain
 * store), MAIN clears it when nothing is left to do; news_seq tells MAIN
 * whether one of them ran since it looked. */
static volatile uint32_t news_word, news_seq;
#define NEWS() do { news_seq++; news_word = 1; } while (0)
static volatile uint32_t generation, counter;
static volatile unsigned callbacks;
static volatile uint8_t stopping;
static volatile uint32_t run_epoch; /* each start and stop: an attach of an earlier run backs out */
static volatile uint16_t rx_seq;
static uint8_t ctl_form;            /* learnt once: the OS's, not the dongle's */
static struct nusb_hci_info info;
static char problem[120];
static const void *volatile bus;    /* the controller's bus structure (explore flag) */
static void *volatile last_cleaned_dev;
static int awake_set;
static volatile uint8_t quiet_open_failed;
static uint8_t trouble;             /* MAIN: the dongle is not usable (problem says why) */
static uint8_t req_said;            /* request lines logged after the first ones */
/* (the give-up is the slot's: given_up) */
static int active_given_up(void) { struct nusb_slot *a = active; return a && a->given_up; }
static volatile uint8_t refusing;   /* MAIN: no dongle is taken any more (the port is dead) */
static volatile uint32_t err_run;   /* transfer errors since the last good completion */
static uint32_t said_at, said_poll; /* the counters' last log lines */
#define ERR_RUN_MAX 64              /* then the transfers "keep failing" */

/* MAIN-only bookkeeping */
static uint32_t seen_gen, cal_gen;
static unsigned cal_tries;
/* (Time limits here are in ms AND in polls, whichever comes first: with
 * gpSP's timer stopped the clock moves only in its waits.) */
static uint32_t rearm_at, last_change_ms, match_seen_ms, last_change_poll;
static volatile uint32_t in_flow;   /* good IN completions (the completions count them) */
static uint32_t in_flow_seen, polls, err_poll, match_poll;
static uint8_t quiet_polls = 255;   /* polls with no IN completion */
#define OUT_QUIET_POLLS 2           /* then MAIN starts an OUT itself */
/* the health (nusb_hci_health; MAIN): when IN, an OUT completion, an event
 * after a command, the hub explore flag were last seen to move */
static volatile uint32_t out_done;  /* OUT completions, any status (the callbacks) */
static uint32_t h_in_seen, h_in_at, h_in_polls;
static uint32_t h_out_seen, h_out_at, h_out_poll;
static uint32_t h_cmd_mark, h_cmd_at, h_cmd_poll;
static uint32_t h_exp_at, h_exp_poll;
static uint8_t h_out_waiting, h_cmd_waiting, h_exp_on;
static uint32_t said_replaced;      /* replacements already said */
static int8_t h_explore = -1;
static struct nusb_hci_info said;   /* counters already logged */

/* ---- small helpers ---------------------------------------------------------- */

#ifdef NUSB_OS_TEST
/* the fake OS keeps the mask: it may run completions where MAIN unmasks */
extern uint32_t nusb_os_test_irq(int op, uint32_t old);
static uint32_t irq_off(void) { return nusb_os_test_irq(0, 0); }
static uint32_t irq_on(void) { return nusb_os_test_irq(1, 0); }
static void irq_restore(uint32_t old) { (void) nusb_os_test_irq(2, old); }
#else
static uint32_t irq_off(void)
{
#if defined(__arm__)
    uint32_t old, off;
    __asm__ volatile("mrs %0, cpsr\n\torr %1, %0, #0x80\n\tmsr cpsr_c, %1" : "=r"(old), "=r"(off) :: "memory");
    return old;
#else
    return 0;
#endif
}
static uint32_t irq_on(void)
{
#if defined(__arm__)
    uint32_t old, on;
    __asm__ volatile("mrs %0, cpsr\n\tbic %1, %0, #0x80\n\tmsr cpsr_c, %1" : "=r"(old), "=r"(on) :: "memory");
    return old;
#else
    return 0;
#endif
}
static void irq_restore(uint32_t old)
{
#if defined(__arm__)
    __asm__ volatile("msr cpsr_c, %0" :: "r"(old) : "memory");
#else
    (void) old;
#endif
}
#endif
static void cb_enter(void) { uint32_t o = irq_off(); callbacks++; irq_restore(o); }
static void cb_leave(void) { uint32_t o = irq_off(); callbacks--; irq_restore(o); }

static int ram(const void *p, unsigned len, unsigned align)
{
    uintptr_t a = (uintptr_t) p;
    if (!a || (a & (align - 1u)))
        return 0;
#ifdef NUSB_OS_TEST
    return nusb_os_test_ram(p, len);
#else
    return a >= 0x10000000u && a < 0x14000000u && len <= 0x14000000u - a;
#endif
}

static uint32_t now(void) { return cfg.now_ms ? cfg.now_ms() : 0; }

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    char line[160];
    va_list ap;
    if (!cfg.log)
        return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    cfg.log(line);
}

static const char *status_name(unsigned s)
{
    static const char *const n[USBSHIM_USB_STATUS_COUNT] = {
        "ok", "not started", "in progress", "not permitted", "no entry", "I/O error",
        "not configured", "no memory", "busy", "no device", "invalid argument",
        "not supported", "timed out", "suspended", "error", "test failed",
        "incorrect state", "stalled", "invalid parameter", "aborted", "short"
    };
    return s < USBSHIM_USB_STATUS_COUNT ? n[s] : "?";
}

/* The time limit is used only where it is proven, twice over:
 *  - the code: syscall 246 is word for word the OS 6.4.0.74 usbd_do_request_flags
 *    (10a08aec: it reads its 6th argument, the limit, from [sp,#28] after
 *    its push and passes it on) and the start of the
 *    usbd_do_request_flags_pipe it calls (10a088e0, through its
 *    synchronous transfer: the limit stored in the transfer at +28), as
 *    read from the 2026-11-14 capture of 109c0000-10a40000
 *    (calc-logs/usbaudio-20261114b/cx2-usb_schedule.bin.tns). Ndless's
 *    syscall-list.h names 246 with five arguments; this code reads six.
 *    Another OS (the CX's 4.5: its 246 exists, at the same distance from
 *    usbd_do_request, but its code was never read) does not match: 245.
 *  - the run: at the first dongle the data form's GET_DESCRIPTOR goes
 *    through 245, then the same through 246: it must succeed with the same
 *    18 bytes, else 245 for the run ("request limit: off (246 disagreed)").
 *    A status outside TI's table from 246 later turns it off as well. */
static const uint32_t rq_flags_code[16] = {
    0xe92d4010u, 0xe5904004u, 0xe24dd010u, 0xe1a0e001u, 0xe1a0c002u, 0xe58d3000u, 0xe1a0200eu, 0xe1a0300cu,
    0xe59de018u, 0xe59dc01cu, 0xe1a01004u, 0xe58de004u, 0xe58dc008u, 0xebffff6eu, 0xe28dd010u, 0xe8bd8010u
};
static const uint32_t rq_pipe_code[47] = {
    0xe92d4ff0u, 0xe5906068u, 0xe24dd01cu, 0xe286c001u, 0xe580c068u, 0xe1a05001u, 0xe58d3004u, 0xe1a04000u,
    0xe1a09002u, 0xe59d8044u, 0xe1ddb4b0u, 0xebfffeacu, 0xe59d3004u, 0xe2506000u, 0x03a05007u, 0x0a000026u,
    0xe5d9a007u, 0xe5d97006u, 0xe594c004u, 0xe187e40au, 0xe3a07000u, 0xe58d3008u, 0xe58d700cu, 0xe58d7010u,
    0xe586c000u, 0xe586e010u, 0xe1c6b1b8u, 0xe59d2048u, 0xe3a01001u, 0xe28da008u, 0xe586201cu, 0xe5c61020u,
    0xe3a02008u, 0xe1a01009u, 0xe5867004u, 0xe586a00cu, 0xe5867014u, 0xe5867024u, 0xe2860029u, 0xebe87099u,
    0xe5d60044u, 0xe5865000u, 0xe3803001u, 0xe5c63044u, 0xe5867038u, 0xe1a00006u, 0xebffffccu
};
static uint8_t rq_state;            /* 0 not checked, 1 on (246 with its limit), 2 off (245) */
static uint8_t rq_code_unknown;     /* 246 is not the verified code (another OS) */

#ifdef NUSB_OS_TEST
/* (the fake's image of 246's code, where its function pointer cannot be read) */
extern const uint32_t *nusb_os_test_flags_code(const void *fn);
#endif
static int rq_code_known(const void *fn)
{
#ifdef NUSB_OS_TEST
    const uint32_t *w = nusb_os_test_flags_code(fn), *p;
#else
    const uint32_t *w = fn, *p;
#endif
    uint32_t bl;
    unsigned i;
    if (!ram(w, sizeof rq_flags_code, 4))
        return 0;
    for (i = 0; i < 16; i++)
        if (w[i] != rq_flags_code[i])
            return 0;
    bl = w[13];                     /* bl usbd_do_request_flags_pipe */
    p = (const uint32_t *) (const void *) ((const uint8_t *) &w[13] + 8 + ((int32_t) (bl << 8) >> 6));
    if (!ram(p, sizeof rq_pipe_code, 4))
        return 0;
    for (i = 0; i < 47; i++)
        if (p[i] != rq_pipe_code[i])
            return 0;
    return 1;
}

static void rq_off(const char *why)
{
    rq_code_unknown = 0;
    rq_state = 2;
    info.req_limit_ms = 5000u;
    say("usb: request limit: off (%s): TI's usbd_do_request, 5 s", why);
}

/* MAIN: a control request on the dongle's default pipe, bounded where the
 * limit is proven (rq_state 1) */
static unsigned request(handle dev, void *req, void *data)
{
    if (rq_state == 1 && api.do_request_flags) {
        unsigned s = api.do_request_flags(dev, req, data, 0, NULL, NUSB_REQ_LIMIT_MS);
        if (ST(s) >= USBSHIM_USB_STATUS_COUNT) {
            char w[48];
            snprintf(w, sizeof w, "246 gave status %u, not in TI's table", ST(s));
            rq_off(w);              /* (this request failed; the next ones go through 245) */
        }
        return s;
    }
    return api.do_request(dev, req, data);
}

static int slot_of(const void *p)
{
    uintptr_t a = (uintptr_t) p, b = (uintptr_t) slots;
    if (!slots || a < b || a >= b + NUSB_SLOTS * sizeof(struct nusb_slot) ||
        (a - b) % sizeof(struct nusb_slot))
        return -1;
    return (int) ((a - b) / sizeof(struct nusb_slot));
}

/* ---- resolving the OS's calls (MAIN) -------------------------------------- */

static int resolve(void)
{
#ifdef NUSB_OS_TEST
#define X(name, nr) api.name = (__typeof__(api.name)) nusb_os_test_address(nr); \
    if (!api.name) { snprintf(problem, sizeof problem, "OS call missing: syscall %d", nr); return 0; }
#else
#define X(name, nr) do { \
        register uintptr_t r0 __asm__("r0"); \
        if (!_nl_hassyscall(nr)) { snprintf(problem, sizeof problem, "OS call missing: syscall %d", nr); return 0; } \
        __asm__ volatile("swi %[n]" : "=r"(r0) : [n] "i"(__SYSCALLS_ISVAR | (nr)) \
                         : "r1", "r2", "r3", "r12", "lr", "memory", "cc"); \
        if (!r0 || (r0 & 3u)) { snprintf(problem, sizeof problem, "OS call %d at a bad address", nr); return 0; } \
        api.name = (__typeof__(api.name)) r0; \
    } while (0);
#endif
    FUNCTIONS(X)
#undef X
    /* the request with a time limit, where the OS has it (else TI's 5 s) */
#ifdef NUSB_OS_TEST
    api.do_request_flags = (__typeof__(api.do_request_flags)) nusb_os_test_address(246);
#else
    api.do_request_flags = NULL;
    if (_nl_hassyscall(246)) {
        register uintptr_t r0 __asm__("r0");
        __asm__ volatile("swi %[n]" : "=r"(r0) : [n] "i"(__SYSCALLS_ISVAR | 246)
                         : "r1", "r2", "r3", "r12", "lr", "memory", "cc");
        if (r0 && !(r0 & 3u))
            api.do_request_flags = (__typeof__(api.do_request_flags)) r0;
    }
#endif
    rq_state = 0;                   /* (decided at the first dongle, and said: rq_check) */
    rq_code_unknown = 0;
    info.req_limit_ms = 5000u;
    if (api.do_request_flags && !rq_code_known((const void *) api.do_request_flags)) {
        api.do_request_flags = NULL;
        rq_code_unknown = 1;
    }
    if (!usbshim_usb_status_abi(api.errstr)) {
        snprintf(problem, sizeof problem, "the OS's USB status table is not the known one (usbd_errstr)");
        return 0;
    }
    return 1;
}

/* ---- packet reassembly into a ring (callbacks) ------------------------------ */

static void asm_reset(struct nusb_asm *a)
{
    a->hdr_have = 0;
    a->dropping = 0;
    a->need = a->have = 0;
}

/* Bytes of one pipe's stream: events (2-byte header, length in byte 1) or
 * ACL packets (4-byte header, length in bytes 2-3). Whole packets go into
 * the ring; one that does not fit (ring full, impossible length) is
 * skipped by its length, so the next one is still found. */
static void asm_feed(struct nusb_slot *m, struct nusb_asm *a, struct nring *r, uint8_t type,
                     const uint8_t *d, uint32_t n)
{
    const unsigned hlen = type == NUSB_EVT ? 2u : 4u;
    const unsigned max = type == NUSB_EVT ? NUSB_EVT_MAX : NUSB_ACL_MAX;
    while (n) {
        uint32_t take;
        if (a->hdr_have < hlen) {
            take = hlen - a->hdr_have;
            if (take > n)
                take = n;
            memcpy(a->hdr + a->hdr_have, d, take);
            a->hdr_have = (uint8_t) (a->hdr_have + take);
            d += take;
            n -= take;
            if (a->hdr_have < hlen)
                break;
            a->need = hlen + (uint32_t) (type == NUSB_EVT ? a->hdr[1] : (a->hdr[2] | a->hdr[3] << 8));
            a->have = hlen;
            a->dropping = 0;
            if (a->need > max) {        /* (in 32 bits: checked before anything is reserved) */
                a->dropping = 1;
                info.bad_len++;
            } else if (!r->size) {
                a->dropping = 1;        /* before MAIN got the rings: nothing was asked yet */
            } else if (!nring_reserve(r, a->need, &a->res)) {
                a->dropping = 1;
                if (type == NUSB_EVT)
                    info.evt_drops++;
                else
                    info.acl_in_drops++;
            } else {
                memcpy(nring_payload(r, &a->res), a->hdr, hlen);
            }
        } else {
            take = a->need - a->have;
            if (take > n)
                take = n;
            if (!a->dropping)
                memcpy(nring_payload(r, &a->res) + a->have, d, take);
            a->have += take;
            d += take;
            n -= take;
        }
        if (a->have == a->need) {
            if (!a->dropping) {
                nring_commit(r, &a->res, type, m->gen8, (uint16_t) a->need, rx_seq);
                rx_seq++;
                if (type == NUSB_EVT) {
                    info.events++;
                    info.evt_bytes += a->need;
                } else {
                    info.acl_in++;
                    info.acl_in_bytes += a->need;
                }
            }
            asm_reset(a);
        }
    }
}

/* A partial packet is dropped (the next one is found from its header). */
static void asm_drop(struct nusb_asm *a)
{
    if (a->hdr_have)
        info.resyncs++;
    asm_reset(a);
}

/* One completed USB packet of a pipe (its bytes in d, at most mps). An HCI
 * packet is one USB transfer: a short or zero-length packet ends it, so
 * whatever is still partial then was cut short. A count beyond the
 * transfer (TI's word not to be trusted) loses the packet's bytes: the
 * partial packet goes too. */
static void asm_packet(struct nusb_slot *m, struct nusb_asm *a, struct nring *r, uint8_t type, const uint8_t *d,
                       handle xfer, uint32_t mps)
{
    void *p = NULL, *b = NULL;
    uint32_t c = 0;
    uint8_t st = 0xFF;
    api.xfer_status(xfer, &p, &b, &c, &st);
    if (m != active || m->detached || m->closing)
        return;
    if (c > mps) {
        info.bad_count++;
        asm_drop(a);
        return;
    }
    asm_feed(m, a, r, type, d, c);
    if (c < mps)
        asm_drop(a);
}

/* ---- completions (the OS's interrupt / USB task) ----------------------------- */

static int slot_live(struct nusb_slot *m)
{
    return slot_of(m) >= 0 && m->mstate != M_FREE;
}

static unsigned arm_bin(struct nusb_slot *m, unsigned i);
static int out_next(struct nusb_slot *m);

/* A good IN completion (R11w, as nspire-usbpad hands its OUT over): an OUT
 * that MAIN left for it starts here, not from MAIN while IN data flows; with
 * requeue_in_callback the bulk IN transfers an error left idle go again. */
static void in_came(struct nusb_slot *m)
{
    unsigned i;
    in_flow++;
    if (m != active || m->closing || stopping)
        return;
    if (m->out_pend && !m->out_busy && !m->out_stalled) {
        m->out_pend = 0;
        (void) out_next(m);
    }
    if (cfg.requeue_in_callback && m == active && !m->closing && m->bin_error) {
        m->bin_error = 0;
        for (i = 0; i < m->n_bin; i++)
            if (!m->bin_live[i] && arm_bin(m, i))
                m->bin_error = 1;
    }
}

static void cb_intr(void *xfer, void *priv, unsigned status)
{
    struct nusb_slot *m = priv;
    unsigned s = ST(status);
    cb_enter();
    if (!slot_live(m)) {
        info.late_callbacks++;
        cb_leave();
        return;
    }
    m->in_cb++;
    BARRIER();
    if (s == OS_ABORTED) {
        m->intr_live = 0;           /* only the abort ends the repeating transfer */
    } else if (s == OS_OK || s == OS_SHORT) {
        m->intr_err_run = 0;
        m->intr_ok++;
        err_run = 0;
        if (m == active && !m->closing && !stopping)
            asm_packet(m, &m->ev, &evt_ring, NUSB_EVT, m->intr_buf, xfer, m->mps_intr);
        in_came(m);
    } else {
        /* a packet's bytes may be lost: a partial event is dropped. The
         * transfer is still the OS's (even on 9: only the abort's 19 ends
         * it); it may not come again (TI may not re-arm it): MAIN reopens
         * the pipe if no good completion follows. */
        asm_drop(&m->ev);
        err_run++;
        info.intr_errors++;
        info.last_intr_status = (uint8_t) s;
        if (m->intr_err_run < 255)
            m->intr_err_run++;
    }
    BARRIER();
    m->in_cb--;
    cb_leave();
}

/* Queue bulk IN transfer i (attach, MAIN with interrupts off, or with
 * requeue_in_callback its completion). 0, or the OS's refusal. */
static unsigned arm_bin(struct nusb_slot *m, unsigned i)
{
    unsigned s;
    if (m->detached || m->closing || m->replaced || !m->bin_pipe || !m->bin_xfer[i])
        return 18;                  /* (closed: never a NULL to TI's setup_xfer) */
    m->bin_desc[i].data = m->bin_area + i * m->bin_step;
    m->bin_desc[i].zero1 = m->bin_desc[i].zero2 = 0;
    api.setup_xfer(m->bin_xfer[i], m->bin_pipe, m, &m->bin_desc[i], m->mps_bin, F_SHORT_OK,
                   NUSB_IN_TIMEOUT_MS, t_bin);
    if (m->detached || m->closing || m->replaced || stopping)
        return OS_NODEV;
    m->bin_live[i] = 1;
    BARRIER();
    s = ST(api.transfer(m->bin_xfer[i]));
    if (s != OS_OK && s != OS_INPROG) {
        m->bin_live[i] = 0;         /* not queued: no callback will come */
        return s;
    }
    return 0;
}

static void cb_bin(void *xfer, void *priv, unsigned status)
{
    struct nusb_slot *m = priv;
    unsigned s = ST(status), i;
    cb_enter();
    if (!slot_live(m)) {
        info.late_callbacks++;
        cb_leave();
        return;
    }
    m->in_cb++;
    BARRIER();
    for (i = 0; i < NUSB_BIN_XFERS && m->bin_xfer[i] != xfer; i++)
        ;
    if (i < NUSB_BIN_XFERS) {
        int again = 0;
        if (s == OS_OK || s == OS_SHORT) {
            if (m == active && !m->closing && !stopping) {
                asm_packet(m, &m->acl, &acl_ring, NUSB_ACL, m->bin_area + i * m->bin_step, xfer, m->mps_bin);
                again = cfg.requeue_in_callback && m == active && !m->closing && !stopping;
            }
        } else if (s != OS_ABORTED) {
            asm_drop(&m->acl);      /* a packet's bytes may be lost */
            err_run++;
            info.bin_errors++;
            info.last_bin_status = (uint8_t) s;
            if (s == OS_STALLED)
                m->bin_stalled = 1;
            else if (s != OS_NODEV)
                m->bin_error = 1;   /* MAIN queues it again, at its pace */
        }
        if (!again) {
            m->bin_live[i] = 0;
        } else if (arm_bin(m, i)) {
            m->bin_live[i] = 0;
            m->bin_error = 1;       /* refused: queued again later */
        }
        if (s == OS_OK || s == OS_SHORT) {
            err_run = 0;
            in_came(m);
        }
    }
    BARRIER();
    m->in_cb--;
    cb_leave();
}

/* The next queued OUT packet of this generation into the slot's buffer and
 * onto the bulk OUT pipe (the OUT completion, or MAIN with interrupts off
 * while no OUT is in flight). 1 queued, 0 nothing to send, -1 refused. */
static int out_next(struct nusb_slot *m)
{
    uint8_t type, gen8;
    uint16_t len, seq;
    const uint8_t *p;
    unsigned s;
    if (m != active || m->closing || !m->out_pipe || !m->out_xfer)
        return -1;                  /* (closed: never a NULL to TI's setup_xfer) */
    for (;;) {
        if (!nring_peek(&out_ring, &type, &gen8, &len, &seq, &p))
            return 0;
        if (gen8 == m->gen8 && len && len <= OUT_BUF)
            break;
        nring_pop(&out_ring, len);  /* an earlier dongle's */
    }
    memcpy(m->out_buf, p, len);
    nring_pop(&out_ring, len);
    m->out_desc.data = m->out_buf;
    m->out_desc.zero1 = m->out_desc.zero2 = 0;
    api.setup_xfer(m->out_xfer, m->out_pipe, m, &m->out_desc, len, 0, NUSB_OUT_TIMEOUT_MS, t_bout);
    if (m != active || m->closing || stopping)
        return -1;
    m->out_busy = 1;
    BARRIER();
    s = ST(api.transfer(m->out_xfer));
    if (s != OS_OK && s != OS_INPROG) {
        m->out_busy = 0;
        info.bout_errors++;
        info.last_bout_status = (uint8_t) s;
        return -1;
    }
    info.acl_out_bytes += len;
    return 1;
}

static void cb_bout(void *xfer, void *priv, unsigned status)
{
    struct nusb_slot *m = priv;
    unsigned s = ST(status);
    (void) xfer;
    cb_enter();
    if (!slot_live(m)) {
        info.late_callbacks++;
        cb_leave();
        return;
    }
    m->in_cb++;
    BARRIER();
    if (s == OS_OK || s == OS_SHORT) {
        info.acl_out++;
        err_run = 0;
    } else if (s != OS_ABORTED) {
        err_run++;
        info.bout_errors++;
        info.last_bout_status = (uint8_t) s;
        if (s == OS_STALLED)
            m->out_stalled = 1;
    }
    m->out_busy = 0;
    out_done++;
    BARRIER();
    if (s != OS_ABORTED && m == active && !m->closing && !stopping && !m->out_stalled && !nring_empty(&out_ring)) {
        if (cfg.requeue_in_callback)
            (void) out_next(m);
        else
            m->out_pend = 1;        /* the next IN completion starts it (or MAIN, when quiet) */
    }
    BARRIER();
    m->in_cb--;
    cb_leave();
}

/* ---- closing a slot's pipes ------------------------------------------------- */

static int slot_busy(const struct nusb_slot *m)
{
    unsigned i;
    if (m->intr_live || m->out_busy || m->in_cb)
        return 1;
    for (i = 0; i < NUSB_BIN_XFERS; i++)
        if (m->bin_live[i])
            return 1;
    return 0;
}

/* MAIN may still make an OS call on the slot's pipes: the OS's detach has
 * not run for it. Read with the interrupts off right before each call
 * (R11w: nothing after the detach returned; the detach itself runs only
 * while MAIN sleeps or is inside an OS call). */
static int main_may(const struct nusb_slot *m)
{
    uint32_t old = irq_off();
    int ok = !m->detached;
    irq_restore(old);
    return ok;
}
#define MAY(m) (!main || main_may(m))

/* Each pipe aborted once (the abort calls its transfers back inside it), by
 * the slot's owner (closing). 0: MAIN stopped because the detach ran. */
static int slot_abort(struct nusb_slot *m, int main)
{
    /* (usbd_abort_pipe always says 0 on TI's OS: its word is not relied on;
     * what counts is that the transfers called back.) */
    if (m->intr_pipe && !m->intr_aborted) {
        if (!MAY(m))
            return 0;
        m->intr_aborted = 1;
        (void) api.abort_pipe(m->intr_pipe);
    }
    if (m->bin_pipe && !m->bin_aborted) {
#ifdef HAVE_XFER_MARK
        unsigned i;
        for (i = 0; i < NUSB_BIN_XFERS; i++)
            if (m->bin_xfer[i])
                info.pool_cleaned += (uint32_t) usbshim_xfer_unmark(m->bin_xfer[i]);
#endif
        if (!MAY(m))
            return 0;
        m->bin_aborted = 1;
        (void) api.abort_pipe(m->bin_pipe);
    }
    if (m->out_pipe && !m->out_aborted) {
#ifdef HAVE_XFER_MARK
        if (m->out_xfer)
            info.pool_cleaned += (uint32_t) usbshim_xfer_unmark(m->out_xfer);
#endif
        if (!MAY(m))
            return 0;
        m->out_aborted = 1;
        (void) api.abort_pipe(m->out_pipe);
    }
    return 1;
}

/* Frees and closes, if nothing of the slot is the OS's any more: 1 done. */
static int slot_close(struct nusb_slot *m, int main)
{
    unsigned i;
    if (slot_busy(m))
        return 0;
    for (i = 0; i < NUSB_BIN_XFERS; i++)
        if (m->bin_xfer[i]) {
            if (!MAY(m))
                return 0;
            api.free_xfer(m->bin_xfer[i]);
            m->bin_xfer[i] = NULL;
        }
    if (m->out_xfer) {
        if (!MAY(m))
            return 0;
        api.free_xfer(m->out_xfer);
        m->out_xfer = NULL;
    }
    if (m->intr_pipe) {
        if (!MAY(m))
            return 0;
        api.close_pipe(m->intr_pipe);
        m->intr_pipe = NULL;
    }
    if (m->bin_pipe) {
        if (!MAY(m))
            return 0;
        api.close_pipe(m->bin_pipe);
        m->bin_pipe = NULL;
    }
    if (m->out_pipe) {
        if (!MAY(m))
            return 0;
        api.close_pipe(m->out_pipe);
        m->out_pipe = NULL;
    }
    return 1;
}
#undef MAY

static void slot_let_go(struct nusb_slot *m, int closed)
{
    m->self = NULL;
    BARRIER();
    if (!closed) {
        m->mstate = M_KEPT;         /* never touched again */
        info.kept_slots++;
    } else {
        m->mstate = m->ctl_busy ? M_DRAIN : M_FREE;
    }
}

/* MAIN enters an OS call on the slot's pipes (clear_stall, the interrupt
 * pipe's recovery): the detach then leaves the slot alone (it does not
 * close a pipe MAIN is inside a call on). 0: the slot is gone or closing. */
static int main_os_enter(struct nusb_slot *m, uint32_t gen)
{
    uint32_t old = irq_off();
    int ok = gen == generation && m->mstate == M_USED && !m->detached && !m->closing;
    if (ok)
        m->main_os = 1;
    irq_restore(old);
    return ok;
}
/* ... and leaves it: if the detach ran meanwhile, the slot is the OS's for
 * good (KEPT, never touched again). 1: still ours. */
static int main_os_leave(struct nusb_slot *m)
{
    uint32_t old = irq_off();
    int ok = !m->detached;
    m->main_os = 0;
    if (!ok && m->mstate == M_USED)
        slot_let_go(m, 0);
    irq_restore(old);
    return ok;
}

/* MAIN takes a slot to abort and close it (the stop): not one the detach
 * has, or ran for, or an attach still fills. */
static int main_claim(struct nusb_slot *m)
{
    uint32_t old = irq_off();
    int ok = m->mstate == M_USED && !m->closing && !m->detached && !m->attaching;
    if (ok)
        m->closing = 1;
    irq_restore(old);
    return ok;
}

static struct nusb_slot *slot_take(void)
{
    unsigned i;
    for (i = 0; slots && i < NUSB_SLOTS; i++) {
        struct nusb_slot *m = &slots[i];
        if (m->mstate != M_FREE)
            continue;
        memset(&m->intr_desc, 0, sizeof *m - offsetof(struct nusb_slot, intr_desc));
        m->mstate = M_USED;
        return m;
    }
    return NULL;
}

/* ---- match / attach / detach (the OS's USB task) ---------------------------- */

struct offer {
    handle dev, ifc;
    const uint8_t *dd, *id;
    uint16_t vid, pid, rel;
    uint8_t port;
    uint8_t ep_intr, ep_bin, ep_bout;
    uint16_t mps_intr, mps_bin, mps_bout;
};

static int known_vendor(uint16_t vid)
{
    static const uint16_t v[] = {
        0x0a5c /* Broadcom */, 0x0bda /* Realtek */, 0x2357 /* TP-Link */, 0x0b05 /* ASUS */,
        0x13d3 /* IMC */, 0x0489 /* Foxconn */, 0x04ca /* Lite-On */, 0x0cf3 /* Atheros */,
        0x8087 /* Intel */, 0x0a12 /* CSR */, 0x050d /* Belkin */, 0x2550 /* Realtek OEM */,
        0x7392 /* Edimax */, 0x0e8d /* MediaTek */
    };
    unsigned i;
    for (i = 0; i < sizeof v / sizeof v[0]; i++)
        if (v[i] == vid)
            return 1;
    return 0;
}

/* The offer read from the OS's own descriptors; 1 for an HCI interface. */
static int read_offer(device_t self, struct offer *o)
{
    const struct attach_arg *u;
    unsigned i, n;
    memset(o, 0, sizeof *o);
    if (!ram(self, 24, 4))
        return 0;
    u = api.ivars(self);
    if (!ram(u, sizeof *u, 4))
        return 0;
    o->port = (uint8_t) u->port;
    if (ram(u->device, 4, 4) && u->device != last_cleaned_dev) {
#ifdef HAVE_XFER_MARK
        int c = usbshim_xfer_pool_clean(u->device);   /* a new device: before anything is allocated for it */
        if (c > 0)
            info.pool_cleaned += (uint32_t) c;
#endif
#ifdef HAVE_EXPLORE
        if (!bus)
            bus = usbshim_explore_bus(u->device);
#endif
        last_cleaned_dev = u->device;
    }
    if (!u->iface || !ram(u->iface, 4, 4))
        return 0;                   /* device level: we take interfaces */
    o->ifc = u->iface;
    /* TI's usbd_interface2device_handle returns nothing (OS 6.4.0.74
     * 10a07c44: ldr r3, [r0]; str r3, [r1]; bx lr): r0 is whatever it was.
     * Only what it stored counts; the offer's device word otherwise (as the
     * pad, sound and drive drivers do: DEVNOTES "Hub 4"). */
    o->dev = NULL;
    (void) api.iface2dev(o->ifc, &o->dev);
    if (!ram(o->dev, 4, 4))
        o->dev = u->device;
    if (!ram(o->dev, 4, 4))
        return 0;
    o->dd = api.dev_desc(o->dev);
    o->id = api.iface_desc(o->ifc);
    if (!ram(o->dd, 18, 1) || o->dd[0] < 18 || o->dd[1] != 1 || !ram(o->id, 9, 1) || o->id[0] < 9 ||
        o->id[1] != 4)
        return 0;
    o->vid = (uint16_t) (o->dd[8] | o->dd[9] << 8);
    o->pid = (uint16_t) (o->dd[10] | o->dd[11] << 8);
    o->rel = (uint16_t) (o->dd[12] | o->dd[13] << 8);
    if (o->vid == 0x0451)
        return 0;                   /* a TI calculator: NavNet's */
    if (!((o->id[5] == 0xE0 && o->id[6] == 0x01 && o->id[7] == 0x01) ||
          (o->id[5] == 0xFF && o->id[6] == 0x01 && o->id[7] == 0x01 && known_vendor(o->vid))))
        return 0;
    n = o->id[4];
    if (n > 16)
        return 0;
    for (i = 0; i < n; i++) {
        const uint8_t *ep = api.iface2ep(o->ifc, i);
        uint16_t mps;
        if (!ram(ep, 7, 1) || ep[0] < 7 || ep[1] != 5 || !(ep[2] & 15))
            continue;
        mps = (uint16_t) ((ep[4] | ep[5] << 8) & 0x7FF);
        if ((ep[3] & 3) == 3 && (ep[2] & 0x80) && !o->ep_intr) {
            o->ep_intr = ep[2];
            o->mps_intr = mps;
        } else if ((ep[3] & 3) == 2 && (ep[2] & 0x80) && !o->ep_bin) {
            o->ep_bin = ep[2];
            o->mps_bin = mps;
        } else if ((ep[3] & 3) == 2 && !(ep[2] & 0x80) && !o->ep_bout) {
            o->ep_bout = ep[2];
            o->mps_bout = mps;
        }
    }
    return o->ep_intr && o->ep_bin && o->ep_bout && o->mps_intr && o->mps_intr <= INTR_BUF &&
           o->mps_bin && o->mps_bin <= 512 && o->mps_bout;
}

static int has_free_slot(void)
{
    unsigned i;
    for (i = 0; slots && i < NUSB_SLOTS; i++)
        if (slots[i].mstate == M_FREE)
            return 1;
    return 0;
}

/* A new offer of a dongle while one is active (no detach came for it) takes
 * over when the active one is suspect (MAIN found it hung or gave it up),
 * or when it is the same dongle again: its ids and its hub port, another
 * device of the OS's (a hub power-cycled after a brown-out offers what is on
 * it again, maybe before the old one's detach, maybe with none). A second
 * dongle beside a working one is still refused. */
static int takes_over(const struct offer *o)
{
    struct nusb_slot *a = active;
    if (!a)
        return 1;
    if (o->dev == a->dev)
        return 0;
    return a->suspect || (o->vid == a->vid && o->pid == a->pid && o->port == a->port);
}

static int os_match(device_t self)
{
    struct offer o;
    int yes;
    cb_enter();
    info.offers++;
    yes = read_offer(self, &o) && !stopping && !refusing && takes_over(&o) && has_free_slot();
    if (yes) {
        matched_self = self;
        info.matches++;
        NEWS();
    }
    cb_leave();
    return yes ? MATCH_YES : 0;
}

/* The attach goes on only while its run lasts (the stop sets stopping; a
 * later run has another epoch: an attach of an earlier run that comes back
 * from a blocking OS call never brings its dongle into it). */
#define GONE() (stopping || epoch != run_epoch)

static int os_attach(device_t self)
{
    struct offer o;
    struct nusb_slot *m;
    unsigned i, s;
    uint32_t epoch = run_epoch;
    cb_enter();
    NEWS();
    if (self == matched_self)
        matched_self = NULL;
    if (GONE() || !read_offer(self, &o) || !takes_over(&o) || !(m = slot_take())) {
        info.quiet_attaches++;
        cb_leave();
        return 0;                   /* R11u: never an error after a yes */
    }
    m->attaching = 1;
    m->self = self;
    m->dev = o.dev;
    m->iface = o.ifc;
    m->ifno = o.id[2];
    m->ep_intr = o.ep_intr;
    m->ep_bin = o.ep_bin;
    m->ep_bout = o.ep_bout;
    m->mps_intr = o.mps_intr;
    m->mps_bin = o.mps_bin;
    m->mps_bout = o.mps_bout;
    m->vid = o.vid;
    m->pid = o.pid;
    m->port = o.port;
    asm_reset(&m->ev);
    asm_reset(&m->acl);
#ifdef HAVE_XFER_MARK
    {
        int c = usbshim_xfer_pool_clean(o.dev);
        if (c > 0)
            info.pool_cleaned += (uint32_t) c;
    }
#endif
    /* Bulk pipes and their transfers first: nothing is queued on them yet,
     * so a failure here leaves only idle pipes (closed at detach). */
    if (ST(api.open_pipe(o.ifc, o.ep_bin, F_EXCLUSIVE, &m->bin_pipe)) || !m->bin_pipe)
        goto quiet;
    if (GONE())
        goto quiet;
    if (ST(api.open_pipe(o.ifc, o.ep_bout, F_EXCLUSIVE, &m->out_pipe)) || !m->out_pipe)
        goto quiet;
    m->bin_step = (uint16_t) ((o.mps_bin + 31u) & ~31u);
    m->n_bin = (uint8_t) (BIN_AREA / m->bin_step < NUSB_BIN_XFERS ? BIN_AREA / m->bin_step : NUSB_BIN_XFERS);
    for (i = 0; i < m->n_bin; i++)
        if (!(m->bin_xfer[i] = api.alloc_xfer(o.dev)))
            goto quiet;
    if (!(m->out_xfer = api.alloc_xfer(o.dev)))
        goto quiet;
#ifdef HAVE_XFER_MARK
    for (i = 0; i < m->n_bin; i++)
        info.pool_cleaned += (uint32_t) usbshim_xfer_unmark(m->bin_xfer[i]);
    info.pool_cleaned += (uint32_t) usbshim_xfer_unmark(m->out_xfer);
#endif
    if (GONE())
        goto quiet;
    /* The interrupt pipe: its transfer repeats by itself from the open on. */
    m->intr_desc.data = m->intr_buf;
    m->intr_desc.zero1 = m->intr_desc.zero2 = 0;
    if (!++counter)
        counter = 1;
    m->gen = counter;
    m->gen8 = (uint8_t) counter;
    m->intr_live = 1;
    BARRIER();
    s = ST(api.open_pipe_intr(o.ifc, o.ep_intr, F_SHORT_OK, &m->intr_pipe, m, &m->intr_desc,
                              m->mps_intr, t_intr, IVAL_DEFAULT));
    if (s != OS_OK || !m->intr_pipe) {
        m->intr_live = 0;
        m->intr_pipe = NULL;
        goto quiet;
    }
    if (GONE())
        goto quiet;
    for (i = 0; i < m->n_bin; i++)
        if (arm_bin(m, i))
            m->bin_error = 1;       /* MAIN tries again */
    info.vid = o.vid;
    info.pid = o.pid;
    info.release = o.rel;
    info.ifno = m->ifno;
    info.port = o.port;
    info.ep_intr = o.ep_intr;
    info.ep_bin = o.ep_bin;
    info.ep_bout = o.ep_bout;
    info.mps_intr = o.mps_intr;
    info.mps_bin = o.mps_bin;
    info.mps_bout = o.mps_bout;
    info.attaches++;
    BARRIER();
    if (GONE() || !takes_over(&o))
        goto quiet;
    if (active && active != m) {
        active->replaced = 1;       /* the old one: MAIN retires it (its detach may come or not) */
        info.replaced++;
    }
    active = m;
    generation = m->gen;
    m->attaching = 0;
    cb_leave();
    return 0;

quiet:
    /* Kept attached and left alone (R11u); detach (or stop) lets it go.
     * Nothing is aborted here (R10a). */
    info.quiet_attaches++;
    info.vid = o.vid;
    info.pid = o.pid;
    if (!GONE())
        quiet_open_failed = 1;      /* MAIN words it (no snprintf here: a syscall) */
    m->attaching = 0;
    cb_leave();
    return 0;
}

static int os_detach(device_t self)
{
    unsigned i;
    cb_enter();
    NEWS();
    for (i = 0; slots && i < NUSB_SLOTS; i++) {
        struct nusb_slot *m = &slots[i];
        if (m->mstate != M_USED || m->self != self)
            continue;
        uint32_t old;
        int mine;
        if (m == active) {
            generation = 0;
            active = NULL;
            info.detaches++;
        }
        BARRIER();
        old = irq_off();
        mine = !m->closing && !m->main_os;
        m->detached = 1;
        if (mine)
            m->closing = 1;
        irq_restore(old);
        if (!mine) {
            /* MAIN is closing it, or inside an OS call on it: it is not
             * touched here, and MAIN leaves it to the OS (KEPT) */
            info.detach_left++;
            continue;
        }
        if (m->in_cb) {
            /* A transfer completion is inside the USB stack. Its buffers and
             * pipe still belong to the OS, including any later completions. */
            slot_let_go(m, 0);
            continue;
        }
        slot_abort(m, 0);
        slot_let_go(m, slot_close(m, 0));
    }
    if (self == matched_self)
        matched_self = NULL;
    cb_leave();
    return 0;
}

/* ---- MAIN ---------------------------------------------------------------------- */

#ifdef NUSB_OS_TEST
void *nusb_test_malloc(size_t n);
#define NUSB_MALLOC(n) nusb_test_malloc(n)
#else
#define NUSB_MALLOC(n) malloc(n)
#endif
static void *aligned_alloc32(size_t n, void **raw)
{
    uint8_t *p = NUSB_MALLOC(n + 32);
    *raw = p;
    if (!p) {
        info.nomem_bytes = (uint32_t) (n + 32);
        return NULL;
    }
    memset(p, 0, n + 32);
    return (void *) (((uintptr_t) p + 31u) & ~(uintptr_t) 31u);
}

int nusb_hci_start(const struct nusb_hci_config *c)
{
    if (shim)
        return 0;
    if (callbacks) {
        /* the last stop said -1: a callback of it is still inside the OS
         * (an attach blocked in a call); it must come out first */
        snprintf(problem, sizeof problem, "the last USB stop is still pending (a callback is inside the OS)");
        return -4;
    }
    run_epoch++;
    memset(&cfg, 0, sizeof cfg);
    if (c)
        cfg = *c;
    memset(&info, 0, sizeof info);
    memset(&said, 0, sizeof said);
    said_at = said_poll = 0;
    said_replaced = 0;
    err_run = 0;
    info.awake = 0xFF;
    problem[0] = 0;
    quiet_open_failed = 0;
    trouble = 0;
    req_said = 0;
    if (!resolve())
        return -1;
    /* The transfer memory now: the OS's attach (its task: no malloc there)
     * takes a slot. The rings come with the first dongle (rings_get). */
    slots = aligned_alloc32(NUSB_SLOTS * sizeof(struct nusb_slot), &slots_raw);
    if (!slots) {
        free(slots_raw);
        slots_raw = NULL;
        snprintf(problem, sizeof problem, "no memory for the USB transfer buffers");
        return -2;
    }
    info.ram = NUSB_SLOTS * (uint32_t) sizeof(struct nusb_slot) + 32;
    rings_raw = NULL;
    memset(&evt_ring, 0, sizeof evt_ring);  /* (size 0: nothing is kept in them yet) */
    memset(&acl_ring, 0, sizeof acl_ring);
    memset(&out_ring, 0, sizeof out_ring);
    active = NULL;
    matched_self = NULL;
    generation = 0;
    callbacks = 0;
    stopping = 0;
    rx_seq = 0;
    seen_gen = cal_gen = 0;
    cal_tries = 0;
    ctl_form = 0;                   /* learnt again in each run (it is the OS's) */
    bus = NULL;
    last_cleaned_dev = NULL;
    shim = usbshim_register("btusb", os_match, os_attach, os_detach, 8);
    t_intr = shim ? usbshim_callback(shim, cb_intr) : NULL;
    t_bin = shim ? usbshim_callback(shim, cb_bin) : NULL;
    t_bout = shim ? usbshim_callback(shim, cb_bout) : NULL;
    if (!t_intr || !t_bin || !t_bout) {
        if (shim)
            usbshim_retire(shim);
        shim = NULL;
        free(slots_raw);
        slots = NULL;
        slots_raw = NULL;
        snprintf(problem, sizeof problem, "the USB driver could not be registered");
        return -3;
    }
    info.os_register_result = usbshim_os_result(shim);
    return 0;
}

void nusb_hci_set_awake(int on)
{
#ifdef HAVE_AWAKE
    int r = usbshim_awake_set(on);
    if (on)
        awake_set = r >= 0;
    info.awake = (uint8_t) (r < 0 ? 0xFF : r);
#else
    (void) on;
#endif
}

int nusb_hci_stop_pending(void)
{
    return callbacks != 0;
}

/* the stop's clock (r19-bt): its waits end at the tick count or at the
 * deadline on the host's clock, whichever comes first */
static uint32_t stop_t0;
static unsigned stop_ms;
static int stop_time_left(unsigned used, unsigned ticks)
{
    if (used >= ticks)
        return 0;
    return !cfg.now_ms || cfg.now_ms() - stop_t0 < stop_ms;
}
static void stop_step(const char *what)
{
    if (cfg.step)
        cfg.step(what);
}
static void stop_ran_out(const char *what, unsigned used)
{
    say("stop: %s: still waiting after %u ticks, %lu ms (the deadline): going on", what, used,
        cfg.now_ms ? (unsigned long) (cfg.now_ms() - stop_t0) : 0ul);
}

int nusb_hci_stop_within(unsigned ticks)
{
    return nusb_hci_stop_within_ms(ticks, ~0u);
}

int nusb_hci_stop_within_ms(unsigned ticks, unsigned ms)
{
    unsigned used = 0, i;
    int kept = 0, pending;
    uint32_t old;
    uint8_t claimed[NUSB_SLOTS];
    if (!shim)
        return 0;
    stop_t0 = cfg.now_ms ? cfg.now_ms() : 0;
    stop_ms = ms;
    stopping = 1;
    run_epoch++;
    BARRIER();
    /* an attach that is inside the OS backs out after its current call */
    stop_step("USB: an attach inside the OS waited for");
    for (;;) {
        int busy = 0;
        for (i = 0; i < NUSB_SLOTS; i++)
            if (slots[i].mstate == M_USED && slots[i].attaching)
                busy = 1;
        if (!busy || !cfg.sleep_tick)
            break;
        if (!stop_time_left(used, ticks)) {
            stop_ran_out("an attach inside the OS", used);
            break;
        }
        cfg.sleep_tick();
        used++;
    }
    generation = 0;
    active = NULL;
    /* Each slot claimed (closing) with the interrupts off: a detach that
     * runs inside one of these OS calls leaves it alone, and the stop makes
     * no further call on it once the detach ran (the slot is KEPT). */
    stop_step("USB: the pipes aborted (OS calls)");
    for (i = 0; i < NUSB_SLOTS; i++) {
        claimed[i] = (uint8_t) main_claim(&slots[i]);
        if (claimed[i]) {
            old = irq_on();         /* the aborts may need the OS's interrupts */
            (void) slot_abort(&slots[i], 1);
            irq_restore(old);
        }
    }
    stop_step("USB: the aborted transfers waited for");
    for (;;) {
        int busy = 0;
        for (i = 0; i < NUSB_SLOTS; i++)
            if (claimed[i] && !slots[i].detached && slot_busy(&slots[i]))
                busy = 1;
        if (!busy || !cfg.sleep_tick)
            break;
        if (!stop_time_left(used, ticks)) {
            stop_ran_out("the aborted transfers (left to the OS)", used);
            break;
        }
        cfg.sleep_tick();
        used++;
    }
    stop_step("USB: the pipes closed (OS calls)");
    for (i = 0; i < NUSB_SLOTS; i++) {
        struct nusb_slot *m = &slots[i];
        if (claimed[i]) {
            int closed = 0;
            if (main_may(m)) {
                old = irq_on();
                closed = slot_close(m, 1);
                irq_restore(old);
            }
            old = irq_off();
            slot_let_go(m, closed && !m->detached);
            irq_restore(old);
        }
        if (m->mstate == M_DRAIN && !m->ctl_busy)
            m->mstate = M_FREE;
        if (m->mstate != M_FREE)
            kept = 1;
    }
    stop_step("USB: callbacks inside the OS waited for, the driver retired");
    while (callbacks && cfg.sleep_tick) {
        if (!stop_time_left(used, ticks)) {
            stop_ran_out("a callback inside the OS", used);
            break;
        }
        cfg.sleep_tick();
        used++;
    }
    pending = callbacks != 0;
    old = irq_off();
    usbshim_retire(shim);
    shim = NULL;
    irq_restore(old);
    /* a completion caught just past a trampoline leaves our code */
    for (i = 0; i < 3 && cfg.sleep_tick; i++)
        cfg.sleep_tick();
#ifdef HAVE_AWAKE
    if (awake_set) {
        info.awake = (uint8_t) usbshim_awake_set(0);
        awake_set = 0;
    }
#endif
    if (!kept && !pending) {
        free(slots_raw);
        free(rings_raw);
        info.ram = 0;               /* (the heap's count: nothing held any more) */
    } else if (kept_n < sizeof kept_raw / sizeof kept_raw[0]) {
        kept_raw[kept_n++] = slots_raw;   /* the OS may still write into them */
        kept_raw[kept_n++] = rings_raw;
    }
    slots = NULL;
    slots_raw = rings_raw = NULL;
    memset(&evt_ring, 0, sizeof evt_ring);
    memset(&acl_ring, 0, sizeof acl_ring);
    memset(&out_ring, 0, sizeof out_ring);
    t_intr = t_bin = t_bout = NULL;
    news_word = 0;
    return pending ? -1 : kept ? 1 : 0;
}

uint32_t nusb_hci_generation(void)
{
    return stopping ? 0 : generation;
}

int nusb_hci_active(void)
{
    return !stopping && !active_given_up() && generation && active;
}

void nusb_hci_refuse(int on)
{
    refusing = (uint8_t) !!on;
}

int nusb_hci_owns_usb(void)
{
    unsigned i;
    int owned;
    uint32_t old = irq_off();
    owned = generation || callbacks || matched_self;
    for (i = 0; !owned && slots && i < NUSB_SLOTS; i++)
        if (slots[i].mstate == M_USED || slots[i].mstate == M_DRAIN ||
            (slots[i].mstate == M_KEPT && slot_busy(&slots[i])))
            owned = 1;
    irq_restore(old);
    return owned;
}

/* (r19-bt) Nothing asked of a dongle until it has been attached this long: three unclean runs stopped within
 * 0.1-1 s of a dongle's attach behind a hub (a full-speed device behind a high-speed hub, a high-speed USB drive
 * beside it, the OS's USB task still at its setup), each with MAIN's first requests and a file write of
 * gpSP's in those milliseconds; good bring-ups had no file write there. The OS gets the time first. (And by
 * polls: a clock that stands.) */
static int settled(void)
{
    return !cfg.settle_ms || now() - last_change_ms >= cfg.settle_ms || polls - last_change_poll >= cfg.settle_ms / 10u;
}

int nusb_hci_settled(void)
{
    return generation && settled();
}

int nusb_hci_ready(void)
{
    return !stopping && !active_given_up() && generation && active && ctl_form != 0 && settled();
}

int nusb_hci_trouble(void)
{
    return trouble;
}

void nusb_hci_health(struct nusb_hci_health *h)
{
    uint32_t t = now();
    memset(h, 0, sizeof *h);
    h->explore = h_explore;
    if (h_exp_on) {
        h->explore_ms = t - h_exp_at;
        h->explore_polls = polls - h_exp_poll;
    }
    if (stopping || !generation || !active)
        return;
    h->in_quiet_ms = t - h_in_at;
    h->in_quiet_polls = h_in_polls;
    if (h_out_waiting) {
        h->out_waiting = 1;
        h->out_wait_ms = t - h_out_at;
        h->out_wait_polls = polls - h_out_poll;
    }
    if (h_cmd_waiting) {
        h->cmd_waiting = 1;
        h->cmd_wait_ms = t - h_cmd_at;
        h->cmd_wait_polls = polls - h_cmd_poll;
    }
}

void nusb_hci_suspect(uint32_t gen, int on)
{
    struct nusb_slot *m = active;
    if (gen && gen == generation && m && m->gen == gen)
        m->suspect = (uint8_t) !!on;
}

/* MAIN: a dongle that a new offer replaced (no detach came for it): its
 * pipes aborted and closed as the stop does (claimed: a detach meanwhile
 * leaves it to the OS); what did not call back is left to the OS (KEPT). */
static void retire_replaced(struct nusb_slot *m)
{
    uint32_t old;
    int closed = 0;
    if (!main_claim(m))
        return;                     /* the detach has it, or ran */
    old = irq_on();
    (void) slot_abort(m, 1);
    irq_restore(old);
    if (main_may(m)) {
        old = irq_on();
        closed = slot_close(m, 1);
        irq_restore(old);
    }
    old = irq_off();
    slot_let_go(m, closed && !m->detached);
    irq_restore(old);
    info.retired_replaced++;
    say("usb: the dongle's old self (offered again, no detach for it) retired: pipes %s",
        closed ? "closed" : "left to the OS");
}

void nusb_hci_health_restart(void)
{
    h_in_seen = in_flow;
    h_in_at = now();
    h_in_polls = 0;
    h_out_waiting = h_cmd_waiting = 0;
    h_out_seen = out_done;
}

int nusb_hci_unstick_out(uint32_t gen)
{
    struct nusb_slot *m = active;
    uint32_t old;
    int back;
    if (stopping || !gen || gen != generation || !m || m->gen != gen || m->given_up)
        return -2;
    nusb_hci_flush_out();           /* (nothing queued starts again from a completion) */
    if (!m->out_busy || !m->out_pipe)
        return 0;
    if (!main_os_enter(m, gen))
        return -2;
#ifdef HAVE_XFER_MARK
    if (m->out_xfer)
        info.pool_cleaned += (uint32_t) usbshim_xfer_unmark(m->out_xfer);
#endif
    old = irq_on();
    if (main_may(m))
        (void) api.abort_pipe(m->out_pipe);   /* (TI calls it back inside, 19; the pipe stays open) */
    irq_restore(old);
    back = !m->out_busy;
    if (!main_os_leave(m))
        return -2;                  /* the detach came inside: the slot is the OS's */
    info.out_unsticks++;
    h_out_waiting = 0;
    h_out_seen = out_done;
    return back ? 0 : -1;
}

/* MAIN gives the attached dongle up (the port: it misbehaves): its pipes
 * aborted and closed as the stop does (claimed: a detach meanwhile leaves
 * it to the OS), nothing queued again, no command; it stays attached and
 * ours (nusb_hci_active) until the detach. */
int nusb_hci_give_up(uint32_t gen)
{
    struct nusb_slot *m = active;
    uint32_t old;
    int closed = 0;
    /* (that dongle only: another one that took over meanwhile, inside an OS
     * call of the caller's, is never touched) */
    if (!gen || gen != generation || !m || m->gen != gen)
        return -1;
    if (m->given_up)
        return 0;
    m->given_up = 1;
    m->suspect = 1;                 /* (a new offer of a dongle takes over from it) */
    if (!main_claim(m))
        return 0;
    old = irq_on();
    (void) slot_abort(m, 1);
    irq_restore(old);
    if (main_may(m)) {
        old = irq_on();
        closed = slot_close(m, 1);
        irq_restore(old);
    }
    old = irq_off();
    if (m->detached)
        slot_let_go(m, 0);          /* the detach came inside: the OS's for good */
    else
        m->closing = 0;             /* what is left is the detach's (it is not touched before) */
    irq_restore(old);
    say("usb: dongle given up: pipes %s", closed ? "closed" : "aborted (transfers still out: the detach closes them)");
    return 0;
}

/* Learns usbd_do_request's data form with GET_DESCRIPTOR(DEVICE) (as
 * nspire-usbpad's calibrate()): the buffer starts with a TI descriptor
 * pointing CTL_FAR bytes on; read as a plain pointer the 18 bytes overwrite
 * the descriptor, read as a descriptor they land at CTL_FAR. Either way they
 * stay inside the buffer. */
/* The limit's run-time check (once a run, at the first dongle whose data
 * form is known): GET_DESCRIPTOR(DEVICE) through 245, then the same through
 * 246 into another part of the buffer: success and the same 18 bytes, or
 * 245 for the run. A pull in between: tried again at the next poll. */
static unsigned rq_get_desc(struct nusb_slot *m, uint32_t gen, int flags_call, uint8_t *got)
{
    struct ti_buffer *d = (struct ti_buffer *) (void *) (m->ctl_buf + 96);
    void *data;
    unsigned s;
    uint32_t old;
    memset(m->ctl_buf + 96, 0, 64);
    d->data = got;
    d->zero1 = d->zero2 = 0;
    data = ctl_form == 2 ? (void *) d : (void *) got;
    memcpy(m->req, "\x80\x06\x00\x01\x00\x00\x12\x00", 8);
    m->ctl_busy = 1;
    old = irq_on();
    if (gen != generation) {
        irq_restore(old);
        m->ctl_busy = 0;
        return 0xFFFFu;
    }
    s = flags_call ? api.do_request_flags(m->dev, m->req, data, 0, NULL, NUSB_REQ_LIMIT_MS)
                   : api.do_request(m->dev, m->req, data);
    irq_restore(old);
    m->ctl_busy = 0;
    return gen != generation ? 0xFFFFu : ST(s);
}

static void rq_check(struct nusb_slot *m, uint32_t gen)
{
    uint8_t ref[18], *got = m->ctl_buf + 128;
    unsigned s;
    char w[64];
    if (!api.do_request_flags) {
        rq_off(rq_code_unknown ? "246 is not the verified OS 6.4.0.74 code" : "no usbd_do_request_flags in this OS");
        return;
    }
    s = rq_get_desc(m, gen, 0, got);
    if (s == 0xFFFFu)
        return;                     /* (pulled out: the next dongle checks) */
    if ((s != OS_OK && s != OS_SHORT) || got[0] != 18 || got[1] != 1) {
        rq_off("245's own GET_DESCRIPTOR failed: nothing to compare");
        return;
    }
    memcpy(ref, got, 18);
    s = rq_get_desc(m, gen, 1, got);
    if (s == 0xFFFFu)
        return;
    if (s >= USBSHIM_USB_STATUS_COUNT || (s != OS_OK && s != OS_SHORT) || memcmp(got, ref, 18)) {
        snprintf(w, sizeof w, "246 disagreed: status %u, %s bytes", s, memcmp(got, ref, 18) ? "other" : "the same");
        rq_off(w);
        return;
    }
    rq_state = 1;
    info.req_limit_ms = NUSB_REQ_LIMIT_MS;
    say("usb: request limit: %u ms (usbd_do_request_flags agreed with usbd_do_request on GET_DESCRIPTOR)",
        (unsigned) NUSB_REQ_LIMIT_MS);
}

static void calibrate(struct nusb_slot *m, uint32_t gen)
{
    struct ti_buffer *d = (struct ti_buffer *) (void *) m->ctl_buf;
    const uint8_t *raw = m->ctl_buf, *far = m->ctl_buf + CTL_FAR;
    unsigned s;
    uint32_t old;
    memset(m->ctl_buf, 0, CTL_BUF);
    d->data = m->ctl_buf + CTL_FAR;
    d->zero1 = d->zero2 = 0;
    memcpy(m->req, "\x80\x06\x00\x01\x00\x00\x12\x00", 8);
    m->ctl_busy = 1;
    old = irq_on();
    if (gen != generation) {
        irq_restore(old);
        m->ctl_busy = 0;
        return;
    }
    s = ST(api.do_request(m->dev, m->req, m->ctl_buf));   /* (TI's own: the known way) */
    irq_restore(old);
    m->ctl_busy = 0;
    if (gen != generation)
        return;
    if (s == OS_OK || s == OS_SHORT) {
        if (raw[0] == 18 && raw[1] == 1 && (raw[8] | raw[9] << 8) == m->vid && (raw[10] | raw[11] << 8) == m->pid)
            ctl_form = 1;
        else if (far[0] == 18 && far[1] == 1 && (far[8] | far[9] << 8) == m->vid &&
                 (far[10] | far[11] << 8) == m->pid)
            ctl_form = 2;
    }
    info.ctl_form = ctl_form;
    say("usb: control data form %s (GET_DESCRIPTOR: %u %s; read %02x %02x / %02x %02x)",
        ctl_form == 1 ? "plain pointer" : ctl_form == 2 ? "TI descriptor" : "NOT KNOWN", s,
        status_name(s), raw[0], raw[1], far[0], far[1]);
}

/* A failed request is sent again only when the OS refused it before the
 * bus (not started, no memory, busy: its SETUP never went out). After a
 * stall, a time-out or an I/O error the controller may have the command
 * already: a Realtek download chunk sent twice would be taken twice. */
static int request_unsent(unsigned s)
{
    return s == 1 || s == 7 || s == 8;
}

#define REQ_LOG_FIRST 16            /* requests logged one by one, then failures and slow ones */
#define REQ_SLOW_MS   100u

int nusb_hci_send_cmd(uint32_t gen, const uint8_t *pkt, unsigned len)
{
    struct nusb_slot *m = active;
    unsigned s = 0xFF, attempt;
    uint32_t old, t0, dt = 0, ev_before;
    if (!gen || gen != generation || stopping || !m || !ctl_form || !pkt || len < 3 || len > NUSB_CMD_MAX)
        return -1;
    for (attempt = 0; attempt < 2; attempt++) {
        void *data;
        memcpy(m->ctl_buf, pkt, len);
        m->ctl_desc.data = m->ctl_buf;
        m->ctl_desc.zero1 = m->ctl_desc.zero2 = 0;
        data = ctl_form == 2 ? (void *) &m->ctl_desc : (void *) m->ctl_buf;
        m->req[0] = 0x20;           /* class, host to device, recipient device */
        m->req[1] = 0;
        m->req[2] = m->req[3] = 0;
        m->req[4] = m->ifno;
        m->req[5] = 0;
        m->req[6] = (uint8_t) len;
        m->req[7] = (uint8_t) (len >> 8);
#ifdef HAVE_XFER_MARK
        {
            /* the request's own transfer block comes from the pool: one
             * with TI's stale mark would hang the OS at the request's 5 s
             * limit (usbshim_xfer.h) */
            int c = usbshim_xfer_pool_clean(m->dev);
            if (c > 0)
                info.pool_cleaned += (uint32_t) c;
        }
#endif
        m->ctl_busy = 1;
        old = irq_on();
        if (gen != generation) {
            irq_restore(old);
            m->ctl_busy = 0;
            break;
        }
        t0 = now();
        ev_before = info.events;    /* (its answer may come while the request is in the OS) */
        s = ST(request(m->dev, m->req, data));
        dt = now() - t0;
        irq_restore(old);
        m->ctl_busy = 0;
        if (m->mstate == M_DRAIN)
            m->mstate = M_FREE;     /* pulled out while we were in the request */
        info.cmd_last_ms = dt;
        if (dt > info.cmd_max_ms)
            info.cmd_max_ms = dt;
        info.requests++;
        if (info.requests <= REQ_LOG_FIRST || ((s != OS_OK || dt >= REQ_SLOW_MS) && req_said < 40)) {
            if (info.requests > REQ_LOG_FIRST)
                req_said++;
            say("usb: request %02x%02x (%u bytes): %u %s, %lu ms%s", pkt[1], pkt[0], len, s, status_name(s),
                (unsigned long) dt, info.requests == REQ_LOG_FIRST ? " (from here on: failed or slow ones only)" : "");
        }
        if (gen != generation)
            return -2;
        if (s == OS_OK) {
            info.cmds++;
            if (!h_cmd_waiting) {   /* (the oldest unanswered one counts) */
                h_cmd_waiting = 1;
                h_cmd_mark = ev_before;
                h_cmd_at = now();
                h_cmd_poll = polls;
            }
            return 0;
        }
        info.cmd_errors++;
        info.last_cmd_status = (uint8_t) s;
        if (!request_unsent(s))
            break;
    }
    if (gen != generation)
        return -2;
    say("usb: HCI command %02x%02x failed: %u %s after %lu ms", pkt[1], pkt[0], s, status_name(s), (unsigned long) dt);
    return s == 12 ? -4 : -3;
}

int nusb_hci_acl_room(uint32_t gen, unsigned len)
{
    struct nring_res r;
    if (!gen || gen != generation || stopping || !active || !slots || len > NUSB_ACL_MAX)
        return 0;
    return nring_reserve(&out_ring, len, &r);
}

/* MAIN: IN data came since the last poll, or within OUT_QUIET_POLLS polls */
static int in_flowing(void)
{
    return !cfg.out_from_main && (in_flow != in_flow_seen || quiet_polls < OUT_QUIET_POLLS);
}

/* MAIN has OUT packets and no OUT in flight. While IN data flows it starts
 * no transfer itself (R11w's reading B: usbd_transfer from the main task
 * while the OS's USB task is in its own work): the next IN completion
 * starts it (in_came); MAIN does only after OUT_QUIET_POLLS quiet polls. */
static void out_kick(struct nusb_slot *m)
{
    uint32_t old = irq_off();
    if (m == active && !m->out_busy && !m->closing && !m->out_stalled && !stopping && !nring_empty(&out_ring)) {
        if (in_flowing()) {
            m->out_pend = 1;
        } else {
            m->out_pend = 0;
            (void) out_next(m);
        }
    }
    irq_restore(old);
}

int nusb_hci_send_acl(uint32_t gen, const uint8_t *pkt, unsigned len)
{
    struct nring_res r;
    struct nusb_slot *m = active;
    if (!gen || gen != generation || stopping || !m || !pkt || len < 4 || len > NUSB_ACL_MAX)
        return -1;
    if (!nring_reserve(&out_ring, len, &r))
        return -2;
    memcpy(nring_payload(&out_ring, &r), pkt, len);
    nring_commit(&out_ring, &r, NUSB_ACL, m->gen8, (uint16_t) len, 0);
    out_kick(m);
    return 0;
}

unsigned nusb_hci_acl_out_pending(void)
{
    struct nusb_slot *m = active;
    return (slots && !nring_empty(&out_ring) ? 1u : 0u) + (m && m->out_busy ? 1u : 0u);
}

int nusb_hci_next(uint32_t gen, uint8_t *type, uint8_t *buf, unsigned size)
{
    if (!slots || !gen || gen != nusb_hci_generation())
        return 0;
    for (;;) {
        uint8_t te = 0, ge = 0, ta = 0, ga = 0;
        uint16_t le = 0, se = 0, la = 0, sa = 0;
        const uint8_t *pe = NULL, *pa = NULL;
        int he = nring_peek(&evt_ring, &te, &ge, &le, &se, &pe);
        int ha = nring_peek(&acl_ring, &ta, &ga, &la, &sa, &pa);
        struct nring *r;
        uint8_t t, g;
        uint16_t l;
        const uint8_t *p;
        if (!he && !ha)
            return 0;
        if (he && (!ha || (int16_t) (uint16_t) (se - sa) <= 0)) {
            r = &evt_ring; t = te; g = ge; l = le; p = pe;
        } else {
            r = &acl_ring; t = ta; g = ga; l = la; p = pa;
        }
        if (g != (uint8_t) gen) {
            nring_pop(r, l);
            continue;
        }
        if (l > size) {
            nring_pop(r, l);
            return -1;
        }
        memcpy(buf, p, l);
        *type = t;
        nring_pop(r, l);
        return gen == nusb_hci_generation() ? l : 0;
    }
}

const uint8_t *nusb_hci_acl_at(uint32_t gen, unsigned i, unsigned *len)
{
    uint32_t t, h;
    unsigned walked = 0;
    if (!slots || !gen || gen != nusb_hci_generation())
        return NULL;
    t = acl_ring.tail;
    /* (the consumer's own walk, as nring_peek's, without moving the tail; a
     * record takes 8 bytes at least, so the ring's size bounds the walk) */
    while (walked++ <= acl_ring.size / NRING_HDR) {
        const uint8_t *p;
        uint16_t l;
        h = acl_ring.head;
        NRING_BARRIER();
        if (t == h)
            return NULL;
        if (acl_ring.size - t < NRING_HDR || acl_ring.buf[t] == NRING_WRAP) {
            t = 0;
            continue;
        }
        p = acl_ring.buf + t;
        l = (uint16_t) (p[2] | p[3] << 8);
        if (p[1] == (uint8_t) gen) {
            if (!i) {
                *len = l;
                return gen == nusb_hci_generation() ? p + NRING_HDR : NULL;
            }
            i--;
        }
        t += nring_total(l);
        if (t >= acl_ring.size)
            t = 0;
    }
    return NULL;
}

int nusb_hci_rx_pending(void)
{
    return slots && (!nring_empty(&evt_ring) || !nring_empty(&acl_ring));
}

void nusb_hci_flush_rx(void)
{
    uint8_t t, g;
    uint16_t l, s;
    const uint8_t *p;
    if (!slots)
        return;
    while (nring_peek(&evt_ring, &t, &g, &l, &s, &p))
        nring_pop(&evt_ring, l);
    while (nring_peek(&acl_ring, &t, &g, &l, &s, &p))
        nring_pop(&acl_ring, l);
}

/* The OUT ring emptied (a new BTstack session on the same dongle: the old
 * one's packets are nobody's). With the interrupts masked no completion is
 * taking from it meanwhile; a transfer already in flight has its bytes in
 * the slot's buffer and finishes as it is. */
void nusb_hci_flush_out(void)
{
    uint8_t t, g;
    uint16_t l, sq;
    const uint8_t *p;
    struct nusb_slot *m;
    uint32_t old = irq_off();
    while (nring_peek(&out_ring, &t, &g, &l, &sq, &p))
        nring_pop(&out_ring, l);
    m = active;
    if (m)
        m->out_pend = 0;
    irq_restore(old);
}

const struct nusb_hci_info *nusb_hci_info(void)
{
    return &info;
}

static void word_problems(void)
{
    if (quiet_open_failed) {
        quiet_open_failed = 0;
        snprintf(problem, sizeof problem, "the dongle %04x:%04x could not be opened (its pipes)", info.vid, info.pid);
    }
}

const char *nusb_hci_problem(void)
{
    word_problems();
    return problem;
}

/* Counter changes worth a log line (MAIN; errors only, once per change). */
static void word_problems(void);
static void log_counters(uint32_t t)
{
    word_problems();
    /* at most once a second (64 polls without a clock): an error storm
     * gives a line now and then with the counts, not a line per poll */
    if (said_poll && t - said_at < 1000u && polls - said_poll < 64u)
        return;
    said_at = t;
    said_poll = polls ? polls : 1;
#define CH(f, fmt, ...) if (info.f != said.f) { say(fmt, __VA_ARGS__); said.f = info.f; }
    CH(intr_errors, "usb: event pipe errors %lu (last status %u %s)", (unsigned long) info.intr_errors,
       info.last_intr_status, status_name(info.last_intr_status))
    CH(bin_errors, "usb: ACL IN errors %lu (last status %u %s)", (unsigned long) info.bin_errors,
       info.last_bin_status, status_name(info.last_bin_status))
    CH(bout_errors, "usb: ACL OUT errors %lu (last status %u %s)", (unsigned long) info.bout_errors,
       info.last_bout_status, status_name(info.last_bout_status))
    CH(evt_drops, "usb: %lu events dropped (event ring full: the main loop was away too long)",
       (unsigned long) info.evt_drops)
    CH(acl_in_drops, "usb: %lu ACL packets dropped (ring full)", (unsigned long) info.acl_in_drops)
    CH(bad_len, "usb: %lu packets with an impossible length skipped", (unsigned long) info.bad_len)
    CH(resyncs, "usb: %lu partial packets dropped (cut short or an error in them)", (unsigned long) info.resyncs)
    CH(bad_count, "usb: %lu completions with a count beyond the transfer (bytes lost, resynced)",
       (unsigned long) info.bad_count)
    CH(pool_cleaned, "usb: TI's stale \"being aborted\" mark taken off %lu transfer block(s) so far",
       (unsigned long) info.pool_cleaned)
    CH(stalls_cleared, "usb: stall cleared (%lu so far)", (unsigned long) info.stalls_cleared)
    CH(kept_slots, "usb: %lu transfer block(s) left to the OS (a transfer had not come back at the detach)",
       (unsigned long) info.kept_slots)
    CH(quiet_attaches, "usb: %lu offer(s) attached quietly (not usable: %s)",
       (unsigned long) info.quiet_attaches, problem[0] ? problem : "a second dongle, or no free block")
#undef CH
}

/* The event pipe after errors with no good completion since (TI's
 * repeating transfer may not re-arm after an error): MAIN aborts it (its
 * transfer calls back with 19 inside the abort), closes it and opens it
 * again, inside main_os (a detach meanwhile leaves the slot to the OS).
 * Reopened INTR_REOPEN_MAX times with no event in between: given up. */
#define INTR_RECOVER_POLLS 3
#define INTR_REOPEN_MAX    3
static void intr_recover(struct nusb_slot *m, uint32_t gen)
{
    uint32_t old;
    unsigned s;
    if (m->intr_ok != m->intr_ok_seen) {
        m->intr_ok_seen = m->intr_ok;
        m->intr_fails = 0;          /* events came after the last reopen */
    }
    if (m->intr_fails >= INTR_REOPEN_MAX) {
        if (!trouble) {
            trouble = 1;
            snprintf(problem, sizeof problem, "the dongle's event pipe keeps failing (status %u %s)",
                     info.last_intr_status, status_name(info.last_intr_status));
            say("usb: %s: given up", problem);
        }
        return;
    }
    if (!main_os_enter(m, gen))
        return;
    old = irq_on();
    if (main_may(m) && m->intr_pipe)
        (void) api.abort_pipe(m->intr_pipe);
    irq_restore(old);
    if (m->intr_live || !main_may(m)) {
        /* not called back (or pulled out): the pipe stays as it is */
        if (main_os_leave(m))
            m->intr_fails++;
        return;
    }
    m->intr_err_run = 0;
    m->intr_fails++;
    if (m->intr_pipe) {
        api.close_pipe(m->intr_pipe);
        m->intr_pipe = NULL;
    }
    m->intr_desc.data = m->intr_buf;
    m->intr_desc.zero1 = m->intr_desc.zero2 = 0;
    asm_reset(&m->ev);
    m->intr_aborted = 0;
    m->intr_live = 1;
    BARRIER();
    s = OS_NODEV;
    old = irq_on();
    if (main_may(m))
        s = ST(api.open_pipe_intr(m->iface, m->ep_intr, F_SHORT_OK, &m->intr_pipe, m, &m->intr_desc,
                                  m->mps_intr, t_intr, IVAL_DEFAULT));
    irq_restore(old);
    if (s != OS_OK || !m->intr_pipe) {
        m->intr_live = 0;
        m->intr_pipe = NULL;
    }
    info.intr_recoveries++;
    if (main_os_leave(m))
        say("usb: event pipe reopened after errors (status %u %s): %u %s", info.last_intr_status,
            status_name(info.last_intr_status), s, status_name(s));
}

/* The rings, at the first dongle (MAIN; 28 KB): published with the
 * interrupts off (the completions find them whole or not at all). */
static int rings_get(void)
{
    uint8_t *r;
    uint32_t old;
    if (rings_raw)
        return 1;
    r = aligned_alloc32(NUSB_EVT_RING + NUSB_ACL_IN_RING + NUSB_ACL_OUT_RING, &rings_raw);
    if (!r) {
        free(rings_raw);
        rings_raw = NULL;
        return 0;
    }
    old = irq_off();
    nring_init(&evt_ring, r, NUSB_EVT_RING);
    nring_init(&acl_ring, r + NUSB_EVT_RING, NUSB_ACL_IN_RING);
    nring_init(&out_ring, r + NUSB_EVT_RING + NUSB_ACL_IN_RING, NUSB_ACL_OUT_RING);
    irq_restore(old);
    info.ram += NUSB_EVT_RING + NUSB_ACL_IN_RING + NUSB_ACL_OUT_RING + 32;
    say("usb: rings for the dongle's packets: %u KB", (NUSB_EVT_RING + NUSB_ACL_IN_RING + NUSB_ACL_OUT_RING) / 1024);
    return 1;
}

const volatile uint32_t *nusb_hci_idle_word(void)
{
    return &news_word;
}

uint32_t nusb_hci_news(void)
{
    return news_seq;
}

void nusb_hci_wake(void)
{
    news_word = 1;
}

void nusb_hci_idle_clear(void)
{
    news_word = 0;
}

/* MAIN: nothing of the driver needs a poll (no dongle attached or being
 * offered, or only a given-up one with nothing out; no callback inside the
 * OS, no block in use) and no news since MAIN looked (seq): the word is
 * cleared. 1 cleared. */
int nusb_hci_idle_if(uint32_t seq)
{
    unsigned i;
    int quiet;
    uint32_t old = irq_off();
    struct nusb_slot *g = active_given_up() ? active : NULL;   /* a given-up dongle still in: nothing to do */
    quiet = seq == news_seq && !matched_self && !callbacks && (g || (!generation && !active));
    for (i = 0; quiet && slots && i < NUSB_SLOTS; i++)
        if ((slots[i].mstate == M_USED && (&slots[i] != g || slot_busy(g))) || slots[i].mstate == M_DRAIN)
            quiet = 0;
    if (quiet)
        news_word = 0;
    irq_restore(old);
    return quiet;
}

unsigned nusb_hci_service(void)
{
    struct nusb_slot *m;
    uint32_t gen, t = now();
    unsigned want = 0, i;
    if (!shim || !slots)
        return 0;
    polls++;
    if (in_flow != in_flow_seen) {
        in_flow_seen = in_flow;
        quiet_polls = 0;
    } else if (quiet_polls < 255) {
        quiet_polls++;
    }
    gen = generation;
    if (gen != seen_gen) {
        last_change_ms = t;
        last_change_poll = polls;
        if (seen_gen && info.replaced == said_replaced)
            say("usb: the dongle is gone (detach; %lu so far)", (unsigned long) info.detaches);
        if (gen)
            say("usb: dongle %04x:%04x rel %x.%02x, interface %u, port %u: events ep %02x/%u, ACL in %02x/%u, "
                "out %02x/%u", info.vid, info.pid, info.release >> 8, info.release & 0xFF, info.ifno, info.port,
                info.ep_intr, info.mps_intr, info.ep_bin, info.mps_bin, info.ep_bout, info.mps_bout);
        seen_gen = gen;
        if (info.replaced != said_replaced) {
            said_replaced = info.replaced;
            if (gen)
                say("usb: the dongle was offered again (no detach for the old one: %lu so far)",
                    (unsigned long) info.replaced);
        }
        /* the health starts over with each dongle (and with none) */
        h_in_seen = in_flow;
        h_in_at = t;
        h_in_polls = 0;
        h_out_waiting = h_cmd_waiting = 0;
        if (gen) {
            trouble = 0;            /* a new dongle: a new chance (its slot's own give-up flag is clear) */
            err_run = 0;
        }
    } else if (in_flow != h_in_seen) {
        h_in_seen = in_flow;
        h_in_at = t;
        h_in_polls = 0;
    } else if (h_in_polls != 0xFFFFFFFFu) {
        h_in_polls++;
    }
    if (h_cmd_waiting && info.events != h_cmd_mark)
        h_cmd_waiting = 0;          /* the controller said something since the command */
    for (i = 0; i < NUSB_SLOTS; i++) {
        if (slots[i].mstate == M_DRAIN && !slots[i].ctl_busy)
            slots[i].mstate = M_FREE;
        if (slots[i].mstate == M_USED && slots[i].replaced && &slots[i] != active && !slots[i].attaching &&
            !slots[i].ctl_busy)
            retire_replaced(&slots[i]);
    }
    m = active;
    if (gen && m && m->gen == gen && !m->given_up && !rings_raw && cfg.start_step)
        cfg.start_step("USB: the rings for the dongle's packets taken");
    if (gen && m && m->gen == gen && !m->given_up && !rings_raw && !rings_get() && !trouble) {
        trouble = 3;
        snprintf(problem, sizeof problem, "no memory for the USB rings (%u KB)",
                 (NUSB_EVT_RING + NUSB_ACL_IN_RING + NUSB_ACL_OUT_RING) / 1024);
    }
    if (gen && m && m->gen == gen && !m->given_up && rings_raw) {
        if (err_run >= ERR_RUN_MAX && !trouble) {
            trouble = 2;
            snprintf(problem, sizeof problem, "the dongle's USB transfers keep failing (event pipe %u %s, ACL in %u %s)",
                     info.last_intr_status, status_name(info.last_intr_status), info.last_bin_status,
                     status_name(info.last_bin_status));
            say("usb: %s", problem);
        }
        if (!ctl_form && cal_gen != gen) {
            cal_gen = gen;
            cal_tries = 0;
        }
        if (m->intr_err_run && !trouble && !cfg.no_intr_recover) {
            if (++m->intr_err_polls >= INTR_RECOVER_POLLS) {
                m->intr_err_polls = 0;
                intr_recover(m, gen);
            }
        } else {
            m->intr_err_polls = 0;
        }
        if (!ctl_form && cal_tries < 3 && settled()) {
            if (cfg.start_step)
                cfg.start_step("USB: its first requests (GET_DESCRIPTOR, the request limit: 5 s at most)");
            cal_tries++;
            calibrate(m, gen);
            if (!ctl_form && cal_tries >= 3)
                snprintf(problem, sizeof problem, "the OS's control request form could not be learnt");
        }
        /* the request limit proven once a run (246 against 245) */
        if (ctl_form && rq_state == 0 && gen == generation)
            rq_check(m, gen);
        /* each clear is a blocking request: guarded like the others
         * (main_os: the detach does not close a pipe inside it) */
        if (m->bin_stalled && main_os_enter(m, gen)) {
            uint32_t old = irq_on();
            api.clear_stall(m->bin_pipe);
            irq_restore(old);
            m->bin_stalled = 0;
            m->bin_error = 1;
            info.stalls_cleared++;
            (void) main_os_leave(m);
        }
        if (m->out_stalled && main_os_enter(m, gen)) {
            uint32_t old = irq_on();
            api.clear_stall(m->out_pipe);
            irq_restore(old);
            m->out_stalled = 0;
            info.stalls_cleared++;
            (void) main_os_leave(m);
        }
        /* Bulk IN transfers queued again: by default by MAIN, every poll
         * (none from a completion); with requeue_in_callback their own
         * completion does, and MAIN only after an error when no IN
         * completion came to do it. After an error: 2 polls and 20 ms
         * later (the poll count alone without a clock). */
        if (gen == generation) {
            int err = m->bin_error, may;
            if (err && !err_poll)
                err_poll = polls ? polls : 1;
            may = cfg.requeue_in_callback ? err && !in_flowing() : 1;
            if (err && (polls - err_poll < 2 || ((int32_t) (t - rearm_at) < 0 && polls - err_poll < 10)))
                may = 0;
            if (may) {
                uint32_t old = irq_off();
                m->bin_error = 0;
                for (i = 0; i < m->n_bin; i++)
                    if (!m->bin_live[i] && !m->closing && !stopping) {
                        if (arm_bin(m, i))
                            m->bin_error = 1;
                        else if (err)
                            info.rearms++;
                    }
                irq_restore(old);
                if (err) {
                    err_poll = 0;
                    rearm_at = t + 20;
                }
            }
        }
        if (gen == generation)
            out_kick(m);
        /* an OUT out with no OUT completion since it was first seen (a
         * stream's OUTs follow each other: each completion starts over) */
        if (m->out_busy && out_done == h_out_seen) {
            if (!h_out_waiting) {
                h_out_waiting = 1;
                h_out_at = t;
                h_out_poll = polls;
            }
        } else {
            h_out_waiting = 0;
            h_out_seen = out_done;
        }
        want |= NUSB_WANT_IRQ;
    }
    log_counters(t);
#ifdef HAVE_EXPLORE
    {
        int e = bus ? usbshim_explore_pending(bus) : -1;
        if (e == 1) {
            want |= NUSB_WANT_TASK;
            if (!h_exp_on) {
                h_exp_on = 1;
                h_exp_at = t;
                h_exp_poll = polls;
            }
        } else {
            h_exp_on = 0;
        }
        h_explore = (int8_t) (e < 0 ? -1 : e != 0);
    }
#endif
    /* a match the OS has not followed with its attach yet (for 3 s at most:
     * it may have given the device to another driver) */
    if (matched_self) {
        if (!match_seen_ms) {
            match_seen_ms = t ? t : 1;
            match_poll = polls;
        }
        if (t - match_seen_ms < 3000u && polls - match_poll < 300u) {
            want |= NUSB_WANT_TASK;
        } else {
            /* it went to another driver: not ours to wait for any more */
            uint32_t old = irq_off();
            matched_self = NULL;
            irq_restore(old);
            say("usb: an offer said yes to was not attached (another driver took it)");
        }
    } else {
        match_seen_ms = 0;
    }
    if ((t - last_change_ms) < 1000u && polls - last_change_poll < 100u)
        want |= NUSB_WANT_TASK;
    for (i = 0; i < NUSB_SLOTS; i++)
        if (slots[i].attaching)
            want |= NUSB_WANT_TASK;
    return want;
}
