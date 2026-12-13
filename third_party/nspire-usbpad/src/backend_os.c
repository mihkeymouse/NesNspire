/* Backend A: USB pads through the TI-Nspire OS's own USB host stack
 * (NetBSD-style usbdi), registered with nspire-usbshim's trampolines.
 *
 * Contexts (usbpad_internal.h): init/poll/shutdown/status and tick()'s
 * intr_out run in MAIN; match/attach/detach and the transfer completions
 * run in the OS's USB task ("USB"). Rules this file keeps:
 *
 * - No Ndless syscall is reachable from a USB callback. Every OS function
 *   they call is resolved to its OS address in init (MAIN, Ndless's
 *   "address of" swi: SYSCALL_ADDRESS, as gpSP nspire_link_usb.c does) and
 *   called there directly: the svc gateway has one shared return slot
 *   (Ndless resources/ints.c), so a gateway call in the USB task while MAIN
 *   is in one returns into the wrong task. tests/check_no_svc.sh checks the
 *   calculator object. malloc is a syscall too: every buffer the OS sees is
 *   allocated in init.
 * - The five USB syscalls missing on CX CAS 4.5.5 and CX II 6.2/6.4
 *   (usbd_interface_count, usbd_get_endpoint_descriptor, usbd_get_quirks,
 *   usbd_pipe2device_handle, usbd_setup_isoc_xfer; Ndless jumps to 0 for a
 *   missing one) are never used. nl_hassyscall is checked for every one
 *   that is.
 * - Buffers handed to the OS are malloc'd (never the stack or the program
 *   image, NDSM:20-22), 32-byte aligned and line-sized so a cache
 *   invalidate by the OS can't eat a neighbouring CPU write.
 * - Per-port state is static, indexed by the core's port id; the OS's
 *   per-device softc is not used (detach finds the port by device_t).
 * - Callbacks never wait on MAIN; MAIN waits on them only in shutdown, and
 *   only through the program's sleep_tick hook (usbpad_set_hooks).
 * - The OS never gets a pointer into the program's code: match/attach/
 *   detach go through usbshim_register()'s trampolines, the transfer
 *   completions os_cb_in/os_cb_out through usbshim_callback()'s (cb_in,
 *   cb_out), all in the shim's never-freed block. If the OS kept a pipe
 *   alive past usbd_close_pipe, a completion after the program exits lands
 *   in the shim's stub instead of freed memory. No trampoline (the shim's
 *   block full): that pipe is never opened.
 *
 * CX II OS 6.4's status table, setup_xfer buffer descriptor and byte-sized
 * get_xfer_status result were captured read-only on 2026-11-14. Remaining
 * hardware questions (tests/os_fake does not settle them):
 * - The OS's usbd_get_config_descriptor() returns the whole configuration
 *   (NetBSD's dev->cdesc) and interface descriptors point into it. Checked
 *   at run time: if not, the interface is rebuilt from
 *   usbd_interface2endpoint_descriptor() (HIDn's call) without a HID
 *   descriptor (synth_cfg).
 * - usbd_do_request's data argument: a plain pointer (NetBSD) or a TI
 *   buffer descriptor like usbd_open_pipe_intr's. Probed, safely under
 *   both readings, with GET_DESCRIPTOR(DEVICE) (calibrate()); until a probe
 *   succeeds no request with a data stage is sent (USBPAD_EIO), as each
 *   form is unsafe under the other reading.
 * - How long usbd_do_request may block: it takes no timeout, so the OS's
 *   default applies (NetBSD's USBD_DEFAULT_TIMEOUT is 5 s; TI's unknown).
 * - Interrupt OUT (GIP, Switch Pro): usbd_open_pipe + usbd_alloc_xfer in
 *   attach, usbd_setup_xfer + usbd_transfer per send, from MAIN (tick) as
 *   well as from start(). The captured transfer code dereferences a TI
 *   descriptor, so raw-buffer experiments are not permitted. Status 2 is
 *   accepted and keeps the xfer busy until completion; it must never be
 *   resubmitted as a refusal. Actual pad packet delivery still needs testing.
 * - The completion callback's status argument and the usbd_* return values
 *   are taken as words and masked to 8 bits (short or int enums both fit).
 * - Power refusal. NetBSD/FreeBSD (whose newbus calls TI's API mirrors)
 *   check the power budget in usbd_set_config_index and, if it fails, give
 *   up on the device right after the device-level probe: no interface
 *   probe follows. So: a device probed at device level (iface NULL) and not
 *   at interface level USBPAD_OS_POWER_POLLS polls later, while we asked for
 *   OS time, had its configuration refused, unless the OS's own driver took
 *   it at device level (a hub: told apart by bDeviceClass 9 from
 *   usbd_get_device_descriptor, so without that call this test is off).
 *   Also caught at once: a second device-level probe with no interface
 *   probe between (stacks that try a generic driver after the failure).
 *   TI has no NO_POWER status: 11 means OPERATION NOT SUPPORTED.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "usbpad_internal.h"
#include "usbpad_desc.h"
#include "backend_os.h"

#if defined(USBPAD_HOST_TEST)
#define USBSHIM_TEST 1              /* usbshim.h without <os.h>: device_t = void * */
#elif !defined(_TINSPIRE)
#error "build with nspire-gcc (_TINSPIRE) or define USBPAD_HOST_TEST"
#endif
#include "usbshim.h"
#include "usbshim_usb.h"
/* 2026-11-16: TI's stale "being aborted" mark on transfer blocks (an
 * nspire-usbshim with usbshim_xfer.h; without it nothing is cleaned). */
#if defined(__has_include)
#if __has_include("usbshim_xfer.h")
#include "usbshim_xfer.h"
#define HAVE_XFER_MARK 1
#endif
/* 2026-11-17: TI's stack puts what nobody uses to sleep and its port does
 * not come back (an nspire-usbshim with usbshim_awake.h; without it nothing
 * is changed). */
#if __has_include("usbshim_awake.h")
#include "usbshim_awake.h"
#define HAVE_AWAKE 1
#endif
/* 2026-12-02: TI's open of an interrupt pipe without its CLEAR_FEATURE(HALT)
 * (usbshim_halt.h; without it the OS's open as before). */
#if __has_include("usbshim_halt.h")
#include "usbshim_halt.h"
#define HAVE_NOHALT 1
#endif
/* 2026-11-17: TI's "a hub has news" flag (usbshim_explore.h; reads only). */
#if __has_include("usbshim_explore.h")
#include "usbshim_explore.h"
#define HAVE_EXPLORE 1
#endif
/* 2026-11-17: the OS hub driver's own view of the hub's ports, and its
 * "explore now" (usbshim_hub.h). */
#if __has_include("usbshim_hub.h")
#include "usbshim_hub.h"
#define HAVE_HUBTREE 1
#endif
#endif
#ifndef USBSHIM_CALLBACKS
#error "SHIM is an nspire-usbshim without usbshim_callback(): needs commit 0da7c34 or later (branch callbacks)"
#endif

#ifdef _TINSPIRE
#include <os.h>
USBPAD_STATIC_ASSERT(USBPAD_OS_NR_IVARS == e_device_get_ivars &&
                     USBPAD_OS_NR_IFACE_DESC == e_usbd_get_interface_descriptor &&
                     USBPAD_OS_NR_CONFIG_DESC == e_usbd_get_config_descriptor &&
                     USBPAD_OS_NR_IFACE2DEV == e_usbd_interface2device_handle &&
                     USBPAD_OS_NR_IFACE2EP == e_usbd_interface2endpoint_descriptor &&
                     USBPAD_OS_NR_DO_REQUEST == e_usbd_do_request &&
                     USBPAD_OS_NR_OPEN_PIPE_INTR == e_usbd_open_pipe_intr &&
                     USBPAD_OS_NR_ABORT_PIPE == e_usbd_abort_pipe &&
                     USBPAD_OS_NR_CLOSE_PIPE == e_usbd_close_pipe &&
                     USBPAD_OS_NR_GET_XFER_STATUS == e_usbd_get_xfer_status &&
                     USBPAD_OS_NR_OPEN_PIPE == e_usbd_open_pipe &&
                     USBPAD_OS_NR_ALLOC_XFER == e_usbd_alloc_xfer &&
                     USBPAD_OS_NR_FREE_XFER == e_usbd_free_xfer &&
                     USBPAD_OS_NR_SETUP_XFER == e_usbd_setup_xfer &&
                     USBPAD_OS_NR_TRANSFER == e_usbd_transfer &&
                     USBPAD_OS_NR_DEV_DESC == e_usbd_get_device_descriptor &&
                     USBPAD_OS_NR_ERRSTR == e_usbd_errstr &&
                     USBPAD_OS_NR_REGISTER == e_usb_register_driver, os_nr_match_sdk);
/* An OS syscall's address without calling it (Ndless ints.c, ISVAR). */
#define OS_ADDR(nr, out)                                                        \
    do {                                                                        \
        register uintptr_t r0_ __asm__("r0");                                   \
        __asm__ __volatile__("swi %[n]" : "=r"(r0_)                             \
                             : [n] "i"(__SYSCALLS_ISVAR | (nr))                 \
                             : "r1", "r2", "r3", "r12", "lr", "memory", "cc");  \
        (out) = r0_;                                                            \
    } while (0)
#else
#pragma weak usbpad_os_fake_has
#pragma weak usbpad_os_fake_addr
#pragma weak usbshim_register       /* tests/os_fake provides these; the host */
#pragma weak usbshim_retire         /* library links without them (init then */
#pragma weak usbshim_callback       /* says ENOTSUP) */
#pragma weak usbshim_os_result
#pragma weak usbpad_os_fake_ram
#pragma weak usbpad_os_fake_hub_struct
#define HAVE_SHIM() (usbshim_register && usbshim_retire && usbshim_callback && usbshim_os_result)
#endif

/* May [p, p + len) be read, p a multiple of align? Everything the OS hands
 * a driver (device_t, attach arguments, handles, descriptors) is in its
 * heap or a task's stack, all in SDRAM: 0x10000000 + 64 MB on the CX and
 * the CX II (the log's addresses: OS code 0x10a0xxxx, the current task
 * 0x11430858, the LCD buffer 0x125c65d0). Below it is the boot ROM (reads
 * as code, silently: what a NULL-based read would give), above it MMIO,
 * where a read can abort or have side effects. On the host the fake OS
 * says what it owns. */
#define RAM_LO 0x10000000u
#define RAM_HI 0x14000000u
static int ram_ok(const void *p, unsigned len, unsigned align)
{
    uintptr_t a = (uintptr_t) p;
    if (!a || (a & (align - 1)))
        return 0;
#ifdef _TINSPIRE
    return a >= RAM_LO && a < RAM_HI && len <= RAM_HI - a;
#else
    return usbpad_os_fake_ram ? usbpad_os_fake_ram(a, len) : 1;
#endif
}
#define WORD_ALIGN 4u               /* the OS's structures: ARM words */
#define PTR_ALIGN  ((unsigned) __alignof__(void *))  /* 4 on the calculator */

/* gpSP's nspire_link.c: 1 while a calculator or computer is on the cable.
 * Weak: other programs don't have it (NULL = never). Called from MAIN only;
 * the USB callbacks read the sample (cable_busy). */
int nspire_link_cable_present(void) __attribute__((weak));

/* ---- the OS's functions ------------------------------------------------------ */

#define OS_FNS(X)                                                                   \
    X(IVARS,           USBPAD_OS_NR_IVARS,           "device_get_ivars",              1) \
    X(IFACE_DESC,      USBPAD_OS_NR_IFACE_DESC,      "usbd_get_interface_descriptor", 1) \
    X(CONFIG_DESC,     USBPAD_OS_NR_CONFIG_DESC,     "usbd_get_config_descriptor",    1) \
    X(DO_REQUEST,      USBPAD_OS_NR_DO_REQUEST,      "usbd_do_request",               1) \
    X(OPEN_PIPE_INTR,  USBPAD_OS_NR_OPEN_PIPE_INTR,  "usbd_open_pipe_intr",           1) \
    X(ABORT_PIPE,      USBPAD_OS_NR_ABORT_PIPE,      "usbd_abort_pipe",               1) \
    X(CLOSE_PIPE,      USBPAD_OS_NR_CLOSE_PIPE,      "usbd_close_pipe",               1) \
    X(REGISTER,        USBPAD_OS_NR_REGISTER,        "usb_register_driver",           1) \
    X(IFACE2DEV,       USBPAD_OS_NR_IFACE2DEV,       "usbd_interface2device_handle",  0) \
    X(IFACE2EP,        USBPAD_OS_NR_IFACE2EP,        "usbd_interface2endpoint_descriptor", 0) \
    X(GET_XFER_STATUS, USBPAD_OS_NR_GET_XFER_STATUS, "usbd_get_xfer_status",          0) \
    X(OPEN_PIPE,       USBPAD_OS_NR_OPEN_PIPE,       "usbd_open_pipe",                0) \
    X(ALLOC_XFER,      USBPAD_OS_NR_ALLOC_XFER,      "usbd_alloc_xfer",               0) \
    X(FREE_XFER,       USBPAD_OS_NR_FREE_XFER,       "usbd_free_xfer",                0) \
    X(SETUP_XFER,      USBPAD_OS_NR_SETUP_XFER,      "usbd_setup_xfer",               0) \
    X(TRANSFER,        USBPAD_OS_NR_TRANSFER,        "usbd_transfer",                 0) \
    X(DEV_DESC,        USBPAD_OS_NR_DEV_DESC,        "usbd_get_device_descriptor",    0) \
    X(ERRSTR,          USBPAD_OS_NR_ERRSTR,          "usbd_errstr",                   1)

enum {
#define X(id, nr, name, req) F_##id,
    OS_FNS(X)
#undef X
    F_COUNT
};
USBPAD_STATIC_ASSERT(F_COUNT == USBPAD_OS_NFN, os_nfn);

static const uint16_t fn_nr[F_COUNT] = {
#define X(id, nr, name, req) nr,
    OS_FNS(X)
#undef X
};
static const uint8_t fn_required[F_COUNT] = {
#define X(id, nr, name, req) req,
    OS_FNS(X)
#undef X
};
static const char *const fn_names[F_COUNT] = {
#define X(id, nr, name, req) name,
    OS_FNS(X)
#undef X
};

const char *usbpad_os_fn_name(unsigned i)
{
    return i < F_COUNT ? fn_names[i] : NULL;
}

/* Handles are opaque; usbd_status and uint8_t/uint16_t arguments travel as
 * words (AAPCS), so they are declared unsigned and results masked (ST). */
typedef void *os_dev;
typedef void *os_iface;
typedef void *os_pipe;
typedef void *os_xfer;
typedef usbshim_cb os_cb;           /* (xfer, priv, status) */

struct os_api {
    void *(*ivars)(device_t self);
    const uint8_t *(*iface_desc)(os_iface iface);
    const uint8_t *(*config_desc)(os_dev dev);
    unsigned (*do_request)(os_dev dev, void *req, void *data);
    /* 7th argument: the length (the SDK declares it uint32_t *, wrongly). */
    unsigned (*open_pipe_intr)(os_iface iface, unsigned ep, unsigned flags, os_pipe *pipe,
                               void *priv, void *buf, uint32_t len, os_cb cb, int ival);
    unsigned (*abort_pipe)(os_pipe pipe);
    unsigned (*close_pipe)(os_pipe pipe);
    unsigned (*iface2dev)(os_iface iface, os_dev *dev);
    const uint8_t *(*iface2ep)(os_iface iface, unsigned index);
    void (*xfer_status)(os_xfer xfer, void **priv, void **buf, uint32_t *count, uint8_t *status);
    unsigned (*open_pipe)(os_iface iface, unsigned ep, unsigned flags, os_pipe *pipe);
    os_xfer (*alloc_xfer)(os_dev dev);
    unsigned (*free_xfer)(os_xfer xfer);
    void (*setup_xfer)(os_xfer xfer, os_pipe pipe, void *priv, void *buf, uint32_t len,
                       unsigned flags, uint32_t timeout, os_cb cb);
    unsigned (*transfer)(os_xfer xfer);
    const uint8_t *(*dev_desc)(os_dev dev);
    const char *(*errstr)(unsigned status);
};

#define ST(x)        ((unsigned) (x) & 0xFFu)
#define OS_OK        USBSHIM_USB_OK
#define OS_INPROG    USBSHIM_USB_IN_PROGRESS
#define OS_CANCELLED USBSHIM_USB_ABORTED
#define OS_TIMEOUT   USBSHIM_USB_TIMEOUT
#define OS_SHORT     USBSHIM_USB_SHORT_TRANSFER
#define OS_STALLED   USBSHIM_USB_STALLED
#define OS_SHORT_OK  0x04           /* USBD_SHORT_XFER_OK */
#define OS_EXCLUSIVE 0x01           /* USBD_EXCLUSIVE_USE */
#define OS_DEF_IVAL  (-1)           /* USBD_DEFAULT_INTERVAL */
#define OS_ENXIO     6              /* attach failure (BSD errno) */
#define OUT_TIMEOUT  500            /* ms */
#define SOFTC_SIZE   8              /* unused, but must not be 0 (old Ndless note) */

static uintptr_t fn_addr[F_COUNT];
static struct os_api api;

/* ---- OS-visible memory (malloc'd in init) ------------------------------------ */

#define IN_BUF  512                 /* >= wMaxPacketSize of the IN endpoint */
#define OUT_BUF 64
#define CTL_BUF 1024                /* control data, bounced (xport contract: <= 1024) */

/* R11w (2026-11-15): a block is no longer a port's for good. A port takes a
 * free one at its attach; at its detach the block's pipes are aborted, and a
 * pipe is closed (and the OUT transfer freed) only once its transfer has
 * called back (the sound driver's rule, ua_os.c free_all: proven on this OS
 * with isochronous transfers in flight at a detach). What has not called
 * back by the end of the detach is KEPT, the block with it (its buffers are
 * the OS's), and retired at the next match/attach/detach once the callback
 * came, or at shutdown; the next pad takes another block. The callbacks get
 * the block as priv, not the port: a late one finds no port and only clears
 * its flag. */
enum { M_FREE = 0, M_USED, M_KEPT };
struct os_mem {                     /* buffers first, each a line multiple */
    uint8_t in[IN_BUF];
    uint8_t out[OUT_BUF];
    uint8_t ctl[CTL_BUF];
    struct usbpad_os_buf in_desc, out_desc, ctl_desc;
    os_pipe in_pipe, out_pipe;      /* the OS writes these */
    os_xfer out_xfer;
    uint8_t req[8];                 /* usb_device_request_t */
    struct os_port *volatile port;  /* the port it serves (M_USED), else NULL */
    volatile uint8_t state;         /* M_* */
    volatile uint8_t in_live;       /* the IN pipe's repeating transfer is the OS's: set
                                       at its open, cleared by a CANCELLED completion */
    volatile uint8_t out_flight;    /* an OUT transfer is the OS's: set before
                                       usbd_transfer, cleared by its completion */
    volatile uint8_t in_cb, out_cb; /* a completion callback is running in our code */
    uint8_t in_aborted, out_aborted;/* usbd_abort_pipe said ok (never called twice) */
    uint8_t out_was_live;           /* the OUT abort found a transfer in flight */
    uint8_t in_ep, out_ep;          /* for the records once the port is gone */
    int8_t  port_id;
    uint16_t vid, pid;
} __attribute__((aligned(32)));
#define MEM_SLOTS (USBPAD_MAX_PORTS + USBPAD_OS_SPARE_MEM)

static struct os_mem *mem;          /* MEM_SLOTS of them */
static void *mem_raw;               /* what malloc returned */
static void *zombie_mem;            /* left by a shutdown that couldn't wait (see there) */
static uint8_t zombie_keep;         /* ...with kept blocks in it: never freed (R11w) */
/* Left for good by a close that failed (never freed). Remembered only so
 * that leak checkers see the blocks as reachable; the latest few. */
#define KEPT_MAX 8                  /* (4 until 2026-11-15: the tests' fifth outgrew it) */
static void *volatile kept_mem[KEPT_MAX];
static unsigned kept_n;
/* ---- per-port state (static, CPU only) ----------------------------------------- */

enum { P_FREE = 0, P_ATTACHING, P_OPEN, P_CLOSING, P_QUIET };

struct os_port {
    volatile uint8_t st;            /* P_*: FREE->ATTACHING->OPEN by attach, ->CLOSING->FREE
                                       by whoever wins close_tok */
    volatile uint8_t close_tok;     /* swapped to 1 by the one context that closes */
    volatile uint8_t out_busy;      /* an OUT is taken: in flight, or waiting (out_pend) */
    volatile uint8_t out_pend;      /* R11w: an OUT from MAIN waits for the IN completion
                                       to send it (swapped to 0 by the one that sends) */
    volatile uint8_t in_start;      /* inside the class's start(): control() allowed */
    struct os_mem *m;               /* its memory block while attached */
    uint16_t pend_len;              /* the waiting OUT's length (its bytes in m->out) */
    uint32_t pend_poll;             /* polls when it was handed over */
    volatile uint32_t in_ok_n;      /* IN completions with data, this attach (USB writes) */
    volatile uint32_t cb_ok_n, cb_bad_n;    /* OUTs sent from the IN completion (USB writes) */
    volatile uint8_t cb_last;       /* ... the latest usbd_transfer status */
    uint32_t seen_in_ok, in_seen_poll;      /* MAIN: the IN completions seen, and when */
    uint32_t seen_cb_ok, seen_cb_bad;
    uint8_t  kept_bits, pend_dropped;       /* the last close: kept (bit 0 IN, 1 OUT) */
    uint8_t  out_failed;            /* there is an OUT endpoint but no working pipe */
    uint8_t  cal_tried;             /* control() already re-ran calibrate() this attach */
    uint8_t  stale;                 /* MAIN gave up on a silent IN pipe */
    uint16_t silent;                /* polls since the IN pipe's last error, no report */
    volatile uint8_t err_flag;      /* the IN pipe has erred (USB writes) ... */
    volatile uint32_t err_rep;      /* ... when port_reports was this */
    uint32_t out_stamp;             /* polls when the OUT in flight was queued */
    uint8_t  id;
    uint8_t  kind;
    uint8_t  out_ep;
    uint8_t  in_ep;
    uint8_t  ifno, ifcls;           /* bInterfaceNumber / Class (set_report: HID only) */
    uint16_t out_maxpkt;            /* the OUT endpoint's wMaxPacketSize */
    uint16_t in_len;                /* IN transfer length = wMaxPacketSize */
    uint16_t vid, pid;              /* the uaa's, for calibrate() */
    device_t self;                  /* the OS's interface-level device */
    os_dev   dev;
    os_iface iface;
    /* Completions, counted by the callbacks (USB task or IRQ: they write no
     * trace record), recorded by MAIN at its next poll (note_completions). */
    volatile uint32_t gen;          /* attach count of this port (USB writes) */
    volatile uint32_t out_ok_n, out_bad_n, in_bad_n;
    volatile uint8_t  out_bad_last, in_bad_last;
    uint32_t seen_gen, seen_ok, seen_bad, seen_in;  /* MAIN only */
};

static struct os_port ports[USBPAD_MAX_PORTS];
static struct usbpad_xport xports[USBPAD_MAX_PORTS];
static volatile uint32_t port_reports[USBPAD_MAX_PORTS], port_in_errors[USBPAD_MAX_PORTS];
static volatile uint32_t port_out_errors[USBPAD_MAX_PORTS];

/* ---- shared flags ----------------------------------------------------------------- */

static usbshim_t *shim;
static os_cb volatile cb_in, cb_out;/* usbshim_callback(os_cb_in/os_cb_out): what the
                                       OS gets, never os_cb_in/os_cb_out themselves.
                                       Read once per use into a local (a USB task
                                       can be preempted between its check and the
                                       call); shutdown leaves them set (retired
                                       trampolines stay callable), only init
                                       clears them */
static volatile uint8_t up;         /* registered and not shutting down (USB reads) */
static volatile uint8_t closing;    /* shutdown in progress (USB reads) */
static volatile uint8_t cb_retired; /* shutdown retired the trampolines (init clears) */
static volatile uint8_t cable_busy; /* MAIN's sample of nspire_link_cable_present() */
static volatile uint8_t ctl_conv;   /* USBPAD_OS_CTL_* */
static volatile uint8_t have_out;   /* all OUT calls resolved */
static volatile uint32_t busy;      /* match/attach/detach running (USB writes) */
static volatile uint8_t activity;   /* USB sets, MAIN clears */
static const char *status_text;     /* why init failed */
static struct usbpad_os_info info;
static struct usbpad_os_config config = { .want_live = 0, .replug_hint = 1 };
static void retire_kept(int usb);

/* MAIN writes (the USB side reads polls to time-stamp a probe) */
static volatile uint32_t polls;
static uint32_t reg_poll;
static unsigned busy_left;
static uint8_t offered, hint_done;

/* Device-level probe bookkeeping for the power heuristic: USB writes, MAIN
 * reads (and sets probe_told, only while no callback runs, like the replug
 * hint in os_poll). */
static os_dev volatile probe_dev;
static volatile uint8_t probe_saw_iface, probe_told, probe_judge;
static volatile uint16_t probe_vid, probe_pid;
static volatile uint32_t probe_stamp;

#ifdef USBPAD_HOST_TEST
static const struct usbpad_class *const *test_tab;
static unsigned test_n;
void usbpad_os_test_classes(const struct usbpad_class *const *tab, unsigned n)
{
    test_tab = tab;
    test_n = tab ? n : 0;
}
void (*usbpad_os_test_preempt)(unsigned where);
#define PREEMPT_POINT(w) do { if (usbpad_os_test_preempt) usbpad_os_test_preempt(w); } while (0)
#else
#define PREEMPT_POINT(w) ((void) 0)
#endif

void usbpad_os_get_config(struct usbpad_os_config *cfg)
{
    if (cfg)
        *cfg = config;
}

void usbpad_os_set_config(const struct usbpad_os_config *cfg)
{
    if (cfg)
        config = *cfg;
}

/* 2026-11-17 (usbshim_awake.h): the OS's USB kept awake while the program
 * runs. on: the changes of the OS's code in (before the first device is
 * offered: a hub with nothing on it is suspended a second after its
 * attach); 0: the OS's words back (the program's last USB step at its
 * exit, after every driver's shutdown: a close on a suspended bus is what
 * the changes keep away). Not tied to usbpad_init()/usbpad_shutdown(): the
 * sound and the drive drivers need the bus awake as much. Returns the
 * changes now in (USBSHIM_AWAKE_* bits), -1: not the OS whose code is
 * known, nothing was written. */
int usbpad_os_awake(int on)
{
#ifdef HAVE_AWAKE
    int r = usbshim_awake_set(on);
#else
    int r = -1;
    (void) on;
#endif
    info.awake = (int8_t) r;
    return r;
}

int usbpad_os_awake_state(void)
{
#ifdef HAVE_AWAKE
    int r = usbshim_awake_state();
#else
    int r = -1;
#endif
    info.awake = (int8_t) r;
    return r;
}

const struct usbpad_os_info *usbpad_os_info(void)
{
    unsigned i;
    info.reports = info.in_errors = info.out_errors = 0;
    for (i = 0; i < USBPAD_MAX_PORTS; i++) {
        info.reports += port_reports[i];
        info.in_errors += port_in_errors[i];
        info.out_errors += port_out_errors[i];
    }
    info.ctl_conv = ctl_conv;
    info.have_out = have_out;
    info.registered = shim != NULL;
    info.busy = busy;
    return &info;
}

/* Atomic exchange for flags two contexts may race on (single core: SWPB on
 * ARMv5 is atomic against IRQs and task switches). */
static uint8_t xchg8(volatile uint8_t *p, uint8_t v)
{
#if defined(__arm__)
    uint32_t old;
    __asm__ __volatile__("swpb %0, %2, [%1]" : "=&r"(old) : "r"(p), "r"((uint32_t) v) : "memory");
    return (uint8_t) old;
#else
    return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST);
#endif
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t) (p[0] | p[1] << 8);
}

/* ---- bring-up trace (usbpad.h, struct usbpad_trace) ------------------------------ */

/* usb: the USB task's ring (attach, detach, start()'s transfers), else
 * MAIN's ('M', or task 'C' for what a completion callback counted). Not
 * inlined: one call per record keeps the 30-odd record sites small. */
static __attribute__((noinline)) void tr_ids(int usb, uint16_t vid, uint16_t pid, int port,
                                             uint8_t step, uint8_t ep, int err, unsigned arg,
                                             char task)
{
    struct usbpad_trace_in r;
    r.vid = vid;
    r.pid = pid;
    r.step = step;
    r.ep = ep;
    r.port = (int8_t) port;
    r.task = task;
    r.err = (int16_t) (err > 32767 ? 32767 : err < -32768 ? -32768 : err);
    r.arg = (uint16_t) (arg > 0xFFFF ? 0xFFFF : arg);
    if (usb)
        usbpad_trace_usb(&r);
    else
        usbpad_trace_main(&r);
}

static __attribute__((noinline)) void tr(const struct os_port *p, int usb, uint8_t step,
                                         uint8_t ep, int err, unsigned arg)
{
    tr_ids(usb, p->vid, p->pid, p->id, step, ep, err, arg, 'M');
}

/* ---- resolving (MAIN, init) -------------------------------------------------------- */

static uintptr_t resolve_one(unsigned i)
{
#ifdef _TINSPIRE
    uintptr_t a = 0;
    switch (i) {                    /* the swi number is an immediate: one case each */
#define X(id, nr, name, req) case F_##id: if (_nl_hassyscall(nr)) OS_ADDR(nr, a); break;
    OS_FNS(X)
#undef X
    default:
        break;
    }
    return (a & 3) ? 0 : a;         /* ARM code is word aligned */
#else
    if (!usbpad_os_fake_has || !usbpad_os_fake_addr || !usbpad_os_fake_has(fn_nr[i]))
        return 0;
    return usbpad_os_fake_addr(fn_nr[i]);
#endif
}

static int resolve(void)
{
    unsigned i;
    info.missing = 0;
    for (i = 0; i < F_COUNT; i++) {
        fn_addr[i] = resolve_one(i);
        info.addr[i] = (uint32_t) fn_addr[i];
        if (!fn_addr[i] && fn_required[i] && !info.missing)
            info.missing = fn_nr[i];
    }
    if (info.missing)
        return 0;
#define BIND(field, id) api.field = (__typeof__(api.field)) fn_addr[F_##id]
    BIND(ivars, IVARS);
    BIND(iface_desc, IFACE_DESC);
    BIND(config_desc, CONFIG_DESC);
    BIND(do_request, DO_REQUEST);
    BIND(open_pipe_intr, OPEN_PIPE_INTR);
    BIND(abort_pipe, ABORT_PIPE);
    BIND(close_pipe, CLOSE_PIPE);
    BIND(iface2dev, IFACE2DEV);
    BIND(iface2ep, IFACE2EP);
    BIND(xfer_status, GET_XFER_STATUS);
    BIND(open_pipe, OPEN_PIPE);
    BIND(alloc_xfer, ALLOC_XFER);
    BIND(free_xfer, FREE_XFER);
    BIND(setup_xfer, SETUP_XFER);
    BIND(transfer, TRANSFER);
    BIND(dev_desc, DEV_DESC);
    BIND(errstr, ERRSTR);
#undef BIND
    have_out = api.open_pipe && api.alloc_xfer && api.free_xfer && api.setup_xfer && api.transfer;
    return 1;
}

/* ---- describing an interface (USB) ---------------------------------------------- */

#define SYNTH_MAX (9 + 9 + 7 * 15)

/* A configuration holding just this interface and its endpoints, for an OS
 * whose usbd_get_config_descriptor() isn't the whole set (UNVERIFIED either
 * way). No HID descriptor: fill_ifc() marks hid_report_len unknown. */
static const uint8_t *synth_cfg(os_iface iface, const uint8_t *id, uint8_t *buf, unsigned *len)
{
    unsigned n = 18, i;
    memset(buf, 0, 9);
    buf[0] = 9;
    buf[1] = USBPAD_DT_CONFIG;
    buf[4] = 1;                     /* bNumInterfaces */
    buf[5] = 1;                     /* bConfigurationValue */
    buf[7] = 0x80;                  /* bmAttributes: bus powered */
    memcpy(buf + 9, id, 9);
    for (i = 0; api.iface2ep && i < id[4] && n + 7 <= SYNTH_MAX; i++) {
        const uint8_t *e = api.iface2ep(iface, i);
        if (!ram_ok(e, 7, 1) || e[0] < 7 || e[1] != USBPAD_DT_ENDPOINT)
            break;
        memcpy(buf + n, e, 7);
        buf[n] = 7;
        n += 7;
    }
    buf[2] = (uint8_t) n;
    buf[3] = (uint8_t) (n >> 8);
    *len = n;
    info.synth_cfg++;
    return buf;
}

/* ---- what the OS offers (USB) --------------------------------------------------- */

/* One match/attach call's device, read with the OS's own calls on the
 * handles in the attach arguments, every pointer checked before use. */
struct offer {
    const struct usbpad_os_uaa *u;  /* the attach arguments (checked) */
    os_dev dev;                     /* checked, or NULL */
    os_iface iface;                 /* checked; NULL = device-level offer */
    const uint8_t *dd;              /* device descriptor (checked), or NULL */
    const uint8_t *id;              /* interface descriptor (checked), or NULL */
    uint16_t vid, pid, rel;         /* the device descriptor's; else the arguments' */
    uint16_t uvid, upid;            /* the arguments' words 3-4 */
    uint8_t flags;                  /* USBPAD_OS_MF_* */
    uint8_t ifaceno, cls, sub, proto;
};

/* The latest dump's device, so each device is dumped once (USB task only).
 * Keyed on the arguments' vid:pid too, and forgotten at every detach: after
 * an unplug the OS's heap is likely to give the next device the same
 * handle (an 8BitDo switched to another mode comes back as another pid). */
static device_t dumped_self;
static os_dev dumped_dev;
static uint16_t dumped_vid, dumped_pid;

static void copy_words(uint32_t *to, const void *from, unsigned n)
{
    const volatile uint32_t *s = from;
    unsigned i;
    for (i = 0; i < n; i++)
        to[i] = s[i];
}

/* An offer we can't identify: the raw words around it, for the next
 * hardware run (bounded: 4 x 16 words, the latest device only). */
static void take_dump(device_t self, const void *args, os_dev dev, os_iface iface, int why,
                      uint16_t vid, uint16_t pid)
{
    struct usbpad_os_dump *d = &info.dump;
    const void *at[4];
    unsigned i;

    /* Once per device: its offers (device level, each interface, the
     * generic pass) share the handle and the arguments' vid:pid; without
     * a handle, per device_t. */
    if (d->n && (dev ? dev == dumped_dev : self == dumped_self) && vid == dumped_vid &&
        pid == dumped_pid)
        return;
    dumped_self = self;
    dumped_dev = dev;
    dumped_vid = vid;
    dumped_pid = pid;
    at[0] = self;
    at[1] = args;
    at[2] = dev;
    at[3] = iface;
    d->read = 0;
    for (i = 0; i < 4; i++) {
        d->at[i] = (uint32_t) (uintptr_t) at[i];
        if (ram_ok(at[i], USBPAD_OS_DUMP_WORDS * 4, WORD_ALIGN)) {
            copy_words(d->w[i], at[i], USBPAD_OS_DUMP_WORDS);
            d->read |= (uint8_t) (1u << i);
        } else {
            memset(d->w[i], 0, sizeof d->w[i]);
        }
    }
    d->why = (int8_t) why;
    usbpad_barrier();
    d->n++;
}

/* The first readable offer of the run, as raw words (the layout's witness). */
static void take_witness(device_t self, const struct offer *o)
{
    struct usbpad_os_witness *w = &info.witness;
    if (w->taken || !ram_ok(o->u, 12 * 4, WORD_ALIGN))
        return;
    w->self = (uint32_t) (uintptr_t) self;
    w->args = (uint32_t) (uintptr_t) o->u;
    w->iface = o->iface != NULL;
    w->dd_off = o->dd && o->dev ? (int32_t) ((uintptr_t) o->dd - (uintptr_t) o->dev) : INT32_MIN;
    copy_words(w->w, o->u, 12);
    usbpad_barrier();
    w->taken = 1;
}

/* Read the offer behind self: 0, or a USBPAD_OS_NO_* reason. Order: the
 * device_t, the arguments device_get_ivars gives for it, the handles in
 * them, then the OS's descriptors for those handles. Nothing is read or
 * handed to the OS before it is checked (ram_ok); vendor and product come
 * from the device descriptor when the OS gives one (the arguments' words
 * are kept for the ring). */
static int read_offer(device_t self, struct offer *o)
{
    const struct usbpad_os_uaa *u;
    os_dev d2 = NULL;

    memset(o, 0, sizeof *o);
    if (cable_busy)
        o->flags |= USBPAD_OS_MF_CABLE;
    /* device_get_ivars reads the device_t (NDSM: its word 5). */
    if (!ram_ok(self, 6 * 4, WORD_ALIGN)) {
        take_dump(self, NULL, NULL, NULL, USBPAD_OS_NO_ARGS, 0, 0);
        return USBPAD_OS_NO_ARGS;
    }
    u = api.ivars(self);
    if (!ram_ok(u, sizeof *u, PTR_ALIGN)) {
        take_dump(self, u, NULL, NULL, USBPAD_OS_NO_ARGS, 0, 0);
        return USBPAD_OS_NO_ARGS;
    }
    o->u = u;
    o->vid = o->uvid = (uint16_t) u->vendor;    /* until the descriptor says */
    o->pid = o->upid = (uint16_t) u->product;
    o->ifaceno = (uint8_t) u->ifaceno;
    o->dev = u->device;
    o->iface = u->iface;            /* (only shown, until checked) */
    if ((o->dev && !ram_ok(o->dev, 4, WORD_ALIGN)) ||
        (o->iface && !ram_ok(o->iface, 4, WORD_ALIGN))) {
        take_dump(self, u, o->dev, o->iface, USBPAD_OS_NO_HANDLE, o->uvid, o->upid);
        return USBPAD_OS_NO_HANDLE;
    }
    if (o->iface) {
        const uint8_t *id = api.iface_desc(o->iface);
        if (ram_ok(id, 9, 1) && id[0] >= 9 && id[1] == USBPAD_DT_INTERFACE) {
            o->id = id;
            o->ifaceno = id[2];
            o->cls = id[5];
            o->sub = id[6];
            o->proto = id[7];
        }
        /* HIDn's way to the device (via usbd_set_idle); the arguments' otherwise. */
        if (api.iface2dev && ST(api.iface2dev(o->iface, &d2)) == OS_OK &&
            ram_ok(d2, 4, WORD_ALIGN))
            o->dev = d2;
    }
    if (o->dev && api.dev_desc) {
        const uint8_t *dd = api.dev_desc(o->dev);
        if (ram_ok(dd, 18, 1) && dd[0] >= 18 && dd[1] == USBPAD_DT_DEVICE)
            o->dd = dd;
    }
    if (o->dd) {
        o->vid = le16(o->dd + 8);
        o->pid = le16(o->dd + 10);
        o->rel = le16(o->dd + 12);
        o->flags |= USBPAD_OS_MF_DESC;
        if (o->uvid != o->vid || o->upid != o->pid)
            o->flags |= USBPAD_OS_MF_DIFF;
        if (!o->iface) {
            o->cls = o->dd[4];
            o->sub = o->dd[5];
            o->proto = o->dd[6];
        }
    } else {
        o->vid = o->uvid;
        o->pid = o->upid;
        o->rel = (uint16_t) u->release;
    }
    take_witness(self, o);
    if (!o->vid && !o->pid) {
        take_dump(self, u, o->dev, o->iface, USBPAD_OS_NO_ID, o->uvid, o->upid);
        return USBPAD_OS_NO_ID;
    }
    return 0;
}

static int is_ti(const struct offer *o)
{
    return o->vid == USBPAD_VID_TI || o->uvid == USBPAD_VID_TI;
}

/* Fill *ifc for an interface-level offer. synth: SYNTH_MAX bytes of the
 * caller's (it may end up as ifc->cfg). 0 or -1. */
static int fill_ifc(const struct offer *o, struct usbpad_iface *ifc, uint8_t *synth)
{
    const uint8_t *id = o->id, *cfg;
    unsigned len = 0, synthesised = 0;

    memset(ifc, 0, sizeof *ifc);
    if (!id || !o->dev)
        return -1;
    cfg = api.config_desc(o->dev);
    if (ram_ok(cfg, 9, 1) && cfg[0] >= 9 && cfg[1] == USBPAD_DT_CONFIG) {
        len = le16(cfg + 2);
        /* NetBSD: the interface descriptor lies inside dev->cdesc. If it
         * doesn't, this isn't the whole configuration. */
        if (len < 18 || !ram_ok(cfg, len, 1) || (uintptr_t) id < (uintptr_t) cfg ||
            (uintptr_t) id + 9 > (uintptr_t) cfg + len)
            cfg = NULL;
    } else {
        cfg = NULL;
    }
    if (!cfg) {
        cfg = synth_cfg(o->iface, id, synth, &len);
        synthesised = 1;
    }
    ifc->vid = o->vid;
    ifc->pid = o->pid;
    ifc->release = o->rel;
    if (usbpad_desc_iface(cfg, len, id[2], id[3], ifc) != 0)
        return -1;
    /* No HID descriptor in a synthesised configuration: the report
     * descriptor's length is unknown, not zero (zero = "not a HID pad" to
     * class_hid.c, which would then ignore every generic pad, silently);
     * class_hid.c's start() asks the device. */
    if (synthesised && ifc->cls == 3 && ifc->hid_report_len == 0)
        ifc->hid_report_len = USBPAD_HID_LEN_UNKNOWN;
    return 0;
}

static const struct usbpad_class *pick(const struct usbpad_iface *ifc, int *score)
{
#ifdef USBPAD_HOST_TEST
    if (test_tab)
        return usbpad_match_table(test_tab, test_n, ifc, score);
#endif
    return usbpad_match(ifc, score);
}

/* ---- callbacks (USB) ------------------------------------------------------------- */

/* 2026-11-17 (usbshim_explore.h): the controller's bus structure, kept
 * from each device the OS offers (a device's own structure is freed at its
 * detach; the bus's is the controller's), and through it whether a hub's
 * news waits for the OS's explore task: 1, 0, -1 not known (nothing was
 * offered yet, or not the OS whose code is known). One byte read. */
static const void *volatile os_bus;

static void note_bus(os_dev dev)
{
#ifdef HAVE_EXPLORE
    const void *b = usbshim_explore_bus(dev);
    if (b)
        os_bus = b;
#else
    (void) dev;
#endif
}

int usbpad_os_explore_pending(void)
{
#ifdef HAVE_EXPLORE
    return usbshim_explore_pending(os_bus);
#else
    return -1;
#endif
}

/* 2026-11-17 (usbshim_hub.h): the hub on the calculator's port as the OS's
 * hub driver last saw it (1 a hub, 0 none, -1 not known), and the OS's own
 * "explore now" for the bus (0 asked, -1 not known): after it the OS asks
 * every port of every hub again, whatever the hub's status pipe says. */
int usbpad_os_hub_read(struct usbpad_os_hub *out)
{
#ifdef HAVE_HUBTREE
    struct usbshim_hub_info h;
    int r, i;
    if (!out)
        return -1;
    memset(&h, 0, sizeof h);
    r = usbshim_hub_read(os_bus, &h);
    if (r != 1)
        return r;
    out->nports = h.nports;
    out->root_port = h.root_port;
    out->running = h.running;
    out->suspended = h.suspended;
    out->active = h.active;
    for (i = 0; i < USBPAD_OS_HUB_PORTS; i++)
        out->port[i] = i < (int) USBSHIM_HUB_PORTS ? h.port[i] : 0;
    return 1;
#else
    (void) out;
    return -1;
#endif
}

int usbpad_os_hub_explore(void)
{
#ifdef HAVE_HUBTREE
    return usbshim_hub_explore(os_bus);
#else
    return -1;
#endif
}

/* 2026-11-18 (gpSP Hub 5): does the hub on the calculator's port still
 * answer? A request with no data stage that changes nothing a hub uses:
 * ClearHubFeature(C_HUB_LOCAL_POWER) (20 01 0000 0000 0000; the change bit
 * of a local power supply, which the OS's hub driver never reads), to the
 * hub's own device (usbshim_hub_device), WITHOUT waiting: TI's
 * usbd_do_request sleeps until the reply (5 s for a hub that is dead), so
 * the request is a transfer block of our own on the hub's default pipe
 * (usbshim_dev_default_pipe, usbshim_ctl_request), queued from MAIN by
 * usbd_transfer, its time limit HUB_PROBE_MS, its end told by a callback
 * (os_cb_probe) in the OS's interrupt. usbpad_os_hub_probe_start() queues it
 * (0, or -1: can't: no hub, not the known OS, the driver not up, no
 * callback slot); usbpad_os_hub_probe_poll(): 2 under way, 1 answered, 0 not
 * (info.hub_probe_status), -1 none asked. The block is freed by the poll
 * that reads the end (never inside the callback). The OS's pool is cleaned
 * of stale abort marks first (a request at its limit is aborted). */
#define HUB_PROBE_MS 1000u
static const uint8_t hub_probe_req[8] = { 0x20, 0x01, 0, 0, 0, 0, 0, 0 };
static os_cb volatile cb_probe;
static os_xfer volatile probe_xfer;
static volatile uint8_t probe_flight, probe_done, probe_in_cb;
static volatile uint32_t probe_status;
static uint8_t probe_tag;
static os_dev hubprobe_dev;         /* the hub it was sent to (compared, never read) */
static int probe_id;                /* the request's number: a result is read only by its asker */
static void *probe_bus_holder;      /* the bus, for usbd_free_xfer (usbshim_xfer_rehome) */
static void pool_clean(os_dev dev);

static void os_cb_probe(os_xfer xfer, void *priv, unsigned status)
{
    (void) xfer;
    (void) priv;
    probe_in_cb = 1;
    usbpad_barrier();
    probe_status = ST(status);
    usbpad_barrier();
    probe_done = 1;
    probe_flight = 0;
    usbpad_barrier();
    probe_in_cb = 0;
}

/* (the review, 2026-11-18) The block is freed only after its callback,
 * and never through its device: the hub may have left (pulled, swapped,
 * restarted) and the OS freed its device while the request was queued;
 * usbd_free_xfer reaches the controller through block + 60 alone, which is
 * pointed at a word of ours holding the bus first (usbshim_xfer_rehome). Where
 * that can't be done the block is left to the OS (one block), as a shutdown
 * leaves it. */
static void probe_collect(void)
{
    if (probe_xfer && probe_done && !probe_flight && !probe_in_cb) {
        info.hub_probe_status = (int32_t) probe_status;
        if (api.free_xfer)
            api.free_xfer(probe_xfer);  /* (re-homed when it was made) */
        else
            info.hub_probe_left++;
        probe_xfer = NULL;
    }
}

/* A handshake of any kind is an answer (a stall included: the hub is
 * there); only no handshake (a transaction error, 5), no device (9), the
 * time limit (12) or a cancel (19: the hub gone) are none. */
static int probe_answered(uint32_t st)
{
    return st != OS_TIMEOUT && st != USBSHIM_USB_IO_ERROR && st != OS_CANCELLED && st != USBSHIM_USB_NO_DEVICE;
}

int usbpad_os_hub_probe_start(void)
{
#ifdef HAVE_HUBTREE
    os_dev dev;
    os_pipe pipe;
    os_xfer x;
    unsigned s;
    if (!up || closing || !cb_probe || !api.alloc_xfer || !api.setup_xfer || !api.transfer || !api.free_xfer)
        return -1;
    dev = (os_dev) usbshim_hub_device(os_bus);
    if (probe_flight)
        return dev && dev == hubprobe_dev ? probe_id : -2;   /* the one under way answers, for its own hub only */
    probe_collect();
    if (probe_xfer)
        return -2;                  /* (its callback not returned yet: next poll) */
    pipe = dev ? (os_pipe) usbshim_dev_default_pipe(dev) : NULL;
    if (!pipe)
        return -1;
    pool_clean(dev);
    x = api.alloc_xfer(dev);
    if (!x)
        return -1;
    /* (the final check, 2026-11-18) re-homed at once, before it is queued:
     * every reader of block + 60 in TI's code goes no further than the
     * device's first word, the bus (usbd_transfer's buffer path 10a08584,
     * the timeout 10a08040, the abort 10a108f4 that the time limit uses, the
     * free 10a082d8): none needs the device itself. So an abort or a free
     * after the OS freed the hub's device never reads it. */
    probe_bus_holder = (void *) (uintptr_t) os_bus;
    if (usbshim_xfer_rehome(x, &probe_bus_holder) != 0) {
        api.free_xfer(x);           /* (the device is still there now) */
        return -1;
    }
#ifdef HAVE_XFER_MARK
    usbshim_xfer_unmark(x);
#endif
    api.setup_xfer(x, pipe, &probe_tag, NULL, 0, 0, HUB_PROBE_MS, cb_probe);
    if (usbshim_ctl_request(x, hub_probe_req) != 0) {
        api.free_xfer(x);
        return -1;
    }
    info.hub_probes++;
    probe_done = 0;
    probe_xfer = x;
    hubprobe_dev = dev;
    if (++probe_id <= 0)
        probe_id = 1;
    usbpad_barrier();
    probe_flight = 1;
    usbpad_barrier();
    s = ST(api.transfer(x));
    if (s != OS_OK && s != OS_INPROG && probe_flight) {
        /* refused at once: no callback comes */
        probe_status = s;
        probe_flight = 0;
        probe_done = 1;
    }
    return probe_id;
#else
    return -1;
#endif
}

int usbpad_os_hub_probe_poll(int id)
{
    probe_collect();                /* (any poll frees an ended block, whoever asked) */
    if (id <= 0 || id != probe_id)
        return -1;
    if (probe_flight)
        return 2;
    if (!probe_done)
        return -1;
    return probe_answered(probe_status) ? 1 : 0;
}

/* ---- the power on the hub (2026-11-24) ---------------------------------------------
 * What TI's OS keeps of it, read from the CX II OS 6.4.0.74 code (the capture of
 * 109c0000-10a40000 the hub's offsets came from, usbshim_hub.h) and checked
 * against that code at run time (hubpow_known). NetBSD's way, step for step:
 * - usbd_new_device (10a06f98-10a06fb0): a new device's self_powered (+ 12) 0
 *   and its power (+ 14) 100 mA, then its configuration 0 read whole into + 88
 *   (10a094b4: its 9 bytes, then wTotalLength; type 2 checked);
 * - usbd_set_config_index (10a06350): configuration 0 is + 88's (10a0646c);
 *   self-powered when its bmAttributes has bit 6 and not bit 7, or both and
 *   GET_STATUS's self-powered bit (10a0674c: the OS's own request) or, with the
 *   "power claim" quirk, the hub descriptor's per-port switching (10a066bc);
 *   then bMaxPower x 2 against the port's current (10a06494-10a064a8: + 20 the
 *   port, its + 4): above it the configuration is refused (status 8, + 84
 *   cleared, + 88 kept) and no interface is offered (10a0375c); else + 12 and
 *   + 14 are written (10a0652c, 10a06530) and + 84 is the configuration
 *   (usbd_get_config_descriptor: ldr r0, [r0, #84]);
 * - the hub driver's attach (10a04e38-10a05268): the hub descriptor read on its
 *   stack and copied whole (40 bytes) to the hub structure + 8 (10a04fac-10a04fcc;
 *   + 13, bPwrOn2PwrGood, is read from there: 10a05280), the structure kept at
 *   the device's + 96 (10a04fa8), and each port's current (+ 48 + 20 p + 4) 500
 *   mA when the hub's + 12 says self-powered, else 100 mA (10a05250-10a05268).
 *   Nothing adds up what a hub's ports take.
 * A port's device (+ 48 + 20 p + 8) is there before its descriptors are read
 * (+ 88 points at a buffer still being filled while the OS's request runs): a
 * device counts only once the drivers were offered it (pw_seen: its handle and
 * vid:pid at its device-level offer) or the OS set its configuration (+ 84). */
#define PW_SEEN 16
#define TI_DEV_ADDRESS      8
#define TI_DEV_SELF_POWERED 12
#define TI_DEV_CFG0         88
#define TI_DEV_HUB          96
#define TI_HUB_DESC         8
#define TI_HUB_PORTS        48
#define TI_PORT_SIZE        20
#define TI_PORT_POWER       4
#define TI_PORT_DEVICE      8
static struct { os_dev volatile dev; uint16_t vid, pid; } pw_seen[PW_SEEN];
static unsigned pw_next;

/* A device-level offer (USB task): the OS has read its device's descriptors. */
static void pw_note(os_dev dev, uint16_t vid, uint16_t pid)
{
    unsigned i, at = pw_next;
    for (i = 0; i < PW_SEEN; i++)
        if (pw_seen[i].dev == dev) {
            at = i;
            break;
        }
    if (at == pw_next)
        pw_next = (pw_next + 1) % PW_SEEN;
    pw_seen[at].dev = NULL;
    usbpad_barrier();
    pw_seen[at].vid = vid;
    pw_seen[at].pid = pid;
    usbpad_barrier();
    pw_seen[at].dev = dev;
}

#ifdef HAVE_HUBTREE
static int pw_offered(os_dev dev, uint16_t vid, uint16_t pid)
{
    unsigned i;
    for (i = 0; i < PW_SEEN; i++)
        if (dev && pw_seen[i].dev == dev && pw_seen[i].vid == vid && pw_seen[i].pid == pid)
            return 1;
    return 0;
}

static int hubpow_known(void)
{
#ifdef _TINSPIRE
    static const struct { uint32_t at, w; } sig[] = {
        { 0x10a06f98u, 0xe3a02064u },   /* usbd_new_device: mov r2, #100 */
        { 0x10a06f9cu, 0xe5c4000cu },   /* strb r0, [r4, #12]: not self-powered (yet) */
        { 0x10a06fa4u, 0xe1c420beu },   /* strh r2, [r4, #14]: 100 mA (for now) */
        { 0x10a06facu, 0xe2842058u },   /* add r2, r4, #88: configuration 0 read into + 88 */
        { 0x10a06fb0u, 0xeb00093fu },   /* bl 10a094b4: its whole set */
        { 0x10a095c4u, 0xe5d01001u },   /* ldrb r1, [r0, #1] */
        { 0x10a095c8u, 0xe3510002u },   /* cmp r1, #2: a configuration descriptor */
        { 0x10a0646cu, 0xe5943058u },   /* usbd_set_config_index: ldr r3, [r4, #88] (configuration 0) */
        { 0x10a06494u, 0xe5942014u },   /* ldr r2, [r4, #20]: the port it is on */
        { 0x10a06498u, 0xe5d3a008u },   /* ldrb sl, [r3, #8]: bMaxPower */
        { 0x10a0649cu, 0xe1d2c0b4u },   /* ldrh ip, [r2, #4]: the port's current */
        { 0x10a064a0u, 0xe1a0a08au },   /* lsl sl, sl, #1: 2 mA units */
        { 0x10a064a4u, 0xe15a000cu },   /* cmp sl, ip */
        { 0x10a064a8u, 0xda00001fu },   /* ble 10a0652c: within it; else refused */
        { 0x10a0652cu, 0xe5c4700cu },   /* strb r7, [r4, #12]: self-powered */
        { 0x10a06530u, 0xe1c4a0beu },   /* strh sl, [r4, #14]: its power */
        { 0x10a04fa8u, 0xe5847060u },   /* the hub's attach: str r7, [r4, #96]: its hub structure */
        { 0x10a04facu, 0xe48c0008u },   /* str r0, [ip], #8: the descriptor copied to + 8... */
        { 0x10a04fb4u, 0xe8b8000fu },   /* ldm r8!, {r0-r3} */
        { 0x10a04fbcu, 0xe8ae000fu },   /* stmia lr!, {r0-r3} */
        { 0x10a04fc0u, 0xe8b8000fu },
        { 0x10a04fc4u, 0xe8ae000fu },
        { 0x10a04fc8u, 0xe8980003u },   /* ldm r8, {r0, r1} */
        { 0x10a04fccu, 0xe88e0003u },   /* stm lr, {r0, r1}: ...40 bytes */
        { 0x10a05250u, 0xe5d4800cu },   /* ldrb r8, [r4, #12]: the hub self-powered? */
        { 0x10a0525cu, 0x13a08f7du },   /* movne r8, #500 */
        { 0x10a05260u, 0x03a01064u },   /* moveq r1, #100 */
        { 0x10a05264u, 0x11c783b4u },   /* strhne r8, [r7, #52]: a port's current (+ 48 + 4) */
        { 0x10a05268u, 0x01c713b4u },   /* strheq r1, [r7, #52] */
        { 0x10a05278u, 0xe5943060u },   /* ldr r3, [r4, #96] */
        { 0x10a05280u, 0xe5d3c00du },   /* ldrb ip, [r3, #13]: bPwrOn2PwrGood: the descriptor at + 8 */
        { 0x10a07b94u, 0xe5900054u },   /* usbd_get_config_descriptor: ldr r0, [r0, #84] */
        { 0x10a07ba4u, 0xe2800040u },   /* usbd_get_device_descriptor: add r0, r0, #64 */
        { 0x10a06680u, 0xe5d42008u },   /* the refusal's message: ldrb r2, [r4, #8]: the address */
    };
    static int8_t known = -1;
    unsigned i;
    if (known >= 0)
        return known;
    known = 1;
    for (i = 0; known && i < sizeof sig / sizeof sig[0]; i++)
        if (*(const volatile uint32_t *) (uintptr_t) sig[i].at != sig[i].w)
            known = 0;
    return known;
#else
    return usbpad_os_fake_hub_struct != NULL;
#endif
}

static const volatile uint8_t *pw_hub_struct(os_dev hubdev)
{
#ifdef _TINSPIRE
    return (const volatile uint8_t *) (uintptr_t) *(const volatile uint32_t *) ((const volatile uint8_t *) hubdev +
                                                                                TI_DEV_HUB);
#else
    return (const volatile uint8_t *) usbpad_os_fake_hub_struct(hubdev);
#endif
}

static const void *pw_ptr(const volatile uint8_t *p)
{
    uintptr_t v;
    memcpy(&v, (const void *) p, sizeof v);     /* (an ARM word there; the fake's 8 bytes) */
    return (const void *) v;
}

/* A device's configuration 0 as the OS read it (+ 88), checked; NULL: none. */
static const uint8_t *pw_cfg0(os_dev dev)
{
    const uint8_t *c;
    if (!ram_ok(dev, TI_DEV_CFG0 + sizeof(void *), WORD_ALIGN))
        return NULL;
    c = pw_ptr((const volatile uint8_t *) dev + TI_DEV_CFG0);
    return ram_ok(c, 9, 1) && c[0] >= 9 && c[1] == USBPAD_DT_CONFIG ? c : NULL;
}
#endif

int usbpad_os_hub_power(struct usbpad_os_hubpow *out)
{
#ifdef HAVE_HUBTREE
    os_dev hub;
    const volatile uint8_t *hs;
    const uint8_t *dd, *c;
    unsigned i, n;

    if (!out)
        return -1;
    memset(out, 0, sizeof *out);
    if (!api.config_desc || !api.dev_desc)
        return -1;
    hub = (os_dev) usbshim_hub_device(os_bus);
    if (!hub) {
        struct usbshim_hub_info h;
        return usbshim_hub_read(os_bus, &h) == 0 ? 0 : -1;
    }
    if (!hubpow_known() || !ram_ok(hub, TI_DEV_HUB + 4, WORD_ALIGN))
        return -1;
    hs = pw_hub_struct(hub);
    if (!ram_ok((const void *) hs, TI_HUB_PORTS, WORD_ALIGN) || !hs[TI_HUB_DESC + 2] || hs[TI_HUB_DESC + 2] > 15 ||
        !ram_ok((const void *) hs, TI_HUB_PORTS + TI_PORT_SIZE * hs[TI_HUB_DESC + 2], WORD_ALIGN))
        return -1;
    dd = api.dev_desc(hub);
    if (ram_ok(dd, 18, 1) && dd[1] == USBPAD_DT_DEVICE) {
        out->vid = le16(dd + 8);
        out->pid = le16(dd + 10);
    }
    out->self_powered = ((const volatile uint8_t *) hub)[TI_DEV_SELF_POWERED] != 0;
    if ((c = pw_cfg0(hub)) != NULL) {
        out->cfg_known = 1;
        out->cfg_attr = c[7];
        out->cfg_ma = (uint16_t) (c[8] * 2u);
    }
    /* the descriptor as the hub answered it (its type: 0x29) */
    if (hs[TI_HUB_DESC + 1] == 0x29 && hs[TI_HUB_DESC] >= 7) {
        out->desc_known = 1;
        out->characteristics = (uint16_t) (hs[TI_HUB_DESC + 3] | hs[TI_HUB_DESC + 4] << 8);
        out->contr_ma = hs[TI_HUB_DESC + 6];
    }
    n = hs[TI_HUB_DESC + 2];
    out->nports = (uint8_t) n;
    if (n > USBPAD_OS_HUBPOW_PORTS)
        n = USBPAD_OS_HUBPOW_PORTS;
    for (i = 0; i < n; i++) {
        const volatile uint8_t *e = hs + TI_HUB_PORTS + TI_PORT_SIZE * i;
        struct usbpad_os_hubpow_port *p = &out->port[i];
        os_dev d = (os_dev) pw_ptr(e + TI_PORT_DEVICE);
        p->budget_ma = (uint16_t) (e[TI_PORT_POWER] | e[TI_PORT_POWER + 1] << 8);
        p->status = (uint16_t) (e[0] | e[1] << 8);
        if (!d)
            continue;
        p->state = USBPAD_OS_PW_COMING;
        if (!ram_ok(d, TI_DEV_CFG0 + sizeof(void *), WORD_ALIGN))
            continue;
        p->address = ((const volatile uint8_t *) d)[TI_DEV_ADDRESS];
        {
            /* (made at the port before its requests: + 88 a buffer being filled, or not yet set) */
            const uint8_t *c0 = (const uint8_t *) pw_ptr((const volatile uint8_t *) d + TI_DEV_CFG0);
            p->cfg_read = (uint8_t) (!c0 ? 0 : ram_ok(c0, 9, 1) && c0[0] >= 9 && c0[1] == USBPAD_DT_CONFIG ? 2 : 1);
        }
        dd = api.dev_desc(d);
        if (!ram_ok(dd, 18, 1) || dd[1] != USBPAD_DT_DEVICE)
            continue;
        p->dd_read = (uint8_t) (le16(dd + 8) || le16(dd + 10) ? 18 : 8);
        p->vid = le16(dd + 8);
        p->pid = le16(dd + 10);
        p->cls = dd[4];
        /* (offered to the drivers, or configured: either comes after its descriptors were read whole; one
         * on the hub before this driver registered is offered to none) */
        if (!pw_offered(d, p->vid, p->pid) && !api.config_desc(d))
            continue;
        if ((c = pw_cfg0(d)) == NULL) {
            p->state = USBPAD_OS_PW_UNREAD;
            continue;
        }
        p->state = USBPAD_OS_PW_KNOWN;
        p->attr = c[7];
        p->ma = (uint16_t) (c[8] * 2u);
        p->configured = api.config_desc(d) != NULL;
    }
    return 1;
#else
    if (out)
        memset(out, 0, sizeof *out);
    return -1;
#endif
}

/* 2026-11-16 (usbshim_xfer.h): the host controller's pool of free transfer
 * blocks, cleaned of the mark an isochronous abort leaves (a USB sound
 * adapter pulled out or stopped: by an older gpSP, the music player, or
 * this run's own before its driver's fix took one off). A marked block
 * taken by a pad's interrupt pipe, a hub's status pipe or one of the OS's
 * own requests hangs the OS task that aborts it: this driver's detach (R11w:
 * "the 8BitDo's unplug broke the OS's USB", the detach that never came
 * back), the OS's removal of a hub, a request's time limit (R12's
 * do_request that never returned). At a new device's first offer (before
 * the OS's hub driver or anyone allocates for it) and at every attach. USB
 * task. Only on the OS build the offsets were read from. */
static void pool_clean(os_dev dev)
{
    note_bus(dev);

#ifdef HAVE_XFER_MARK
    int n = usbshim_xfer_pool_clean(dev);
    info.pool_known = n >= 0;
    if (n > 0)
        info.pool_cleaned += (uint32_t) n;
#else
    (void) dev;
#endif
}

static void enter(void)
{
    busy = busy + 1;                /* single writer: the OS runs these one at a time */
    usbpad_barrier();
    activity = 1;
}

static void leave(void)
{
    usbpad_barrier();
    busy = busy - 1;
}

/* The device behind a device-level-only offer, read when it is judged
 * (backend_os.h, struct usbpad_os_judge): MAIN (the time-out) or the USB
 * task (a second device-level offer), never both for one device
 * (probe_told). The handle may already be freed (pulled out): its words
 * are then stale but still RAM, and only shown. */
static void take_judge(os_dev dev, uint16_t vid, uint16_t pid, uint8_t second)
{
    struct usbpad_os_judge *j = &info.judge;
    const volatile uint8_t *b = (const volatile uint8_t *) dev;

    j->vid = vid;
    j->pid = pid;
    j->dev = (uint32_t) (uintptr_t) dev;
    j->owner = j->drv = 0;
    j->cfg = j->state = 0;
    j->read = 0;
    j->second = second;
    j->verdict = USBPAD_OS_J_UNREAD;
    if (ram_ok(dev, USBPAD_OS_DEV_STATE + 4, WORD_ALIGN)) {
        uintptr_t owner;
        j->read = 1;
        j->cfg = b[USBPAD_OS_DEV_CFG];
        j->state = b[USBPAD_OS_DEV_STATE];
        /* A pointer-sized word (one aligned ARM word on the calculator;
         * the fake's 8-byte pointer on a 64-bit host, hence memcpy). */
        memcpy(&owner, (const void *) (b + USBPAD_OS_DEV_OWNER), sizeof owner);
        j->owner = (uint32_t) owner;
        if (ram_ok((const void *) owner, 4, WORD_ALIGN)) {
            j->read |= 2;
            j->drv = *(const volatile uint32_t *) owner;
        }
        if ((j->read & 2) && j->drv)
            j->verdict = USBPAD_OS_J_CLAIMED;
        else if (!j->cfg && (!owner || (j->read & 2)))
            j->verdict = USBPAD_OS_J_POWER;     /* unconfigured, nothing bound */
        else
            j->verdict = USBPAD_OS_J_OTHER;
    }
    usbpad_barrier();
    j->n++;
}

/* Device-level probe (no interface yet). NetBSD/FreeBSD probe every device
 * at this level, set a configuration (the power check: on failure they stop
 * here), probe each interface, and if nothing claimed one some stacks probe
 * at device level again ("generic"). See the header comment, "Power
 * refusal"; os_poll() judges the time-out case. UNVERIFIED on TI's OS. */
static void device_probe(const struct offer *o)
{
    uint16_t vid = o->vid, pid = o->pid;
    int hub = o->dd && o->dd[4] == 9;
    if (!o->dev || is_ti(o))
        return;
    /* (hub, 2026-11-16) counted for the program: with a hub in, devices come
     * and go behind a root port that says nothing of them */
    if (hub) {
        info.hub_vid = vid;
        info.hub_pid = pid;
        usbpad_barrier();
        info.hubs++;
    } else {
        info.devices++;
    }
    if (o->dev != probe_dev || vid != probe_vid || pid != probe_pid) {
        probe_dev = NULL;           /* MAIN ignores it while this changes */
        usbpad_barrier();
        probe_saw_iface = probe_told = 0;
        probe_vid = vid;
        probe_pid = pid;
        probe_stamp = polls;
        probe_judge = o->dd && !hub;    /* not a hub (unreadable: not judged) */
        usbpad_barrier();
        probe_dev = o->dev;
        return;
    }
    /* (a hub offered a second time is the OS's own business, as its first
     * offer is: the time-out below never judged one, this did) */
    if (!probe_saw_iface && !probe_told && probe_judge) {
        const struct usbpad_known *k = usbpad_known_lookup(vid, pid);
        probe_told = 1;
        take_judge(o->dev, vid, pid, 1);
        usbpad_notice(USBPAD_EV_NEEDS_POWER, k ? k->kind : USBPAD_KIND_NONE, vid, pid);
    }
}

/* What the OS offered and what we answered (plain stores, USB task). o may
 * be NULL (stopping: nothing read) or partly filled (a NO_* reason). */
static void note_match(const struct offer *o, const struct usbpad_iface *ifc, int score)
{
    struct usbpad_os_match *m = &info.match[info.match_n % USBPAD_OS_MATCH_RING];
    memset(m, 0, sizeof *m);
    if (o) {
        m->vid = o->vid;
        m->pid = o->pid;
        m->uaa_vid = o->uvid;
        m->uaa_pid = o->upid;
        m->iface = o->iface != NULL;
        m->ifaceno = o->ifaceno;
        m->cls = ifc ? ifc->cls : o->cls;
        m->sub = ifc ? ifc->subclass : o->sub;
        m->proto = ifc ? ifc->protocol : o->proto;
        m->flags = o->flags;
        m->port = o->u ? (uint8_t) o->u->port : 0;
    } else if (cable_busy) {
        m->flags = USBPAD_OS_MF_CABLE;
    }
    m->score = (int8_t) score;
    usbpad_barrier();
    info.match_n++;
}

/* Interface-level offers only are claimed (HIDn ums.c): a device-level
 * claim would leave the device unconfigured, with no interface to open a
 * pipe on. A TI device is NavNet's. The link cable (cable_busy) no longer
 * blinds match (before match-fix every offer was refused unread then,
 * logged as 0000:0000 -> -1): with the device identified, a calculator is
 * still refused, anything else is not the link's. */
static int os_cb_match(device_t self)
{
    struct offer o;
    struct usbpad_iface ifc;
    uint8_t synth[SYNTH_MAX];
    int score = 0, r;

    enter();
    info.matches++;
    if (up && !closing)
        retire_kept(1);             /* R11w: a detach's kept pipes whose callback came */
    if (!up || closing || info.abort_err || info.close_fail) {
        note_match(NULL, NULL, USBPAD_OS_NO_STOPPING);
        goto out;
    }
    if ((r = read_offer(self, &o)) != 0) {
        if (o.iface)                /* the OS got as far as an interface: */
            probe_saw_iface = 1;    /* not a power refusal */
        note_match(&o, NULL, r);
        goto out;
    }
    if (usbpad_idle_lookup(o.vid, o.pid)) {
        /* (2026-11-22) a receiver waiting for its controller: never claimed,
         * nothing asked of it; its controller's identity comes by itself */
        if (o.iface)
            probe_saw_iface = 1;
        else
            pw_note(o.dev, o.vid, o.pid);
        info.idle_offers++;
        info.idle_vid = o.vid;
        info.idle_pid = o.pid;
        note_match(&o, NULL, USBPAD_OS_NO_IDLE);
        goto out;
    }
    if (!o.iface) {
        pool_clean(o.dev);          /* a new device: before anything is allocated for it */
        pw_note(o.dev, o.vid, o.pid);   /* (its descriptors read: its power counts) */
        device_probe(&o);
        note_match(&o, NULL, is_ti(&o) ? USBPAD_OS_NO_TI : 0);
        goto out;
    }
    probe_saw_iface = 1;
    if (is_ti(&o)) {                /* calculators stay NavNet's */
        note_match(&o, NULL, USBPAD_OS_NO_TI);
        goto out;
    }
    if (fill_ifc(&o, &ifc, synth) == 0) {
        pick(&ifc, &score);
        note_match(&o, &ifc, score);
    } else {
        note_match(&o, NULL, USBPAD_OS_NO_DESC);
    }
out:
    leave();
    return score;                   /* USBPAD_MATCH_* are UMATCH_* values */
}

static void send_waiting(struct os_port *p, struct os_mem *m);

/* priv is the memory block (R11w): a block kept past its detach has no port,
 * and its late completion only says it came (in_live / out_flight). */
static void os_cb_in(os_xfer xfer, void *priv, unsigned status)
{
    struct os_mem *m = priv;
    struct os_port *p;
    uint32_t n;

    m->in_cb = 1;
    usbpad_barrier();
    if (ST(status) == OS_CANCELLED)
        m->in_live = 0;             /* the abort's: the pipe may be closed now */
    p = m->port;
    if (!p || m->state != M_USED) {
        usbpad_barrier();
        m->in_cb = 0;
        return;
    }
    if (ST(status) != OS_OK) {
        info.last_in_status = (uint8_t) ST(status);
        if (ST(status) != OS_CANCELLED) {
            port_in_errors[p->id]++;
            p->in_bad_last = (uint8_t) ST(status);
            usbpad_barrier();
            p->in_bad_n = p->in_bad_n + 1;
            p->err_rep = port_reports[p->id];
            usbpad_barrier();
            p->err_flag = 1;
            usbpad_port_error(p->id);   /* the last report is stale: buttons up */
        }
    } else if (p->st == P_OPEN) {
        n = p->in_len;
        if (api.xfer_status) {
            void *pv = NULL, *bv = NULL;
            uint32_t c = 0;
            uint8_t sv = 0;
            api.xfer_status(xfer, &pv, &bv, &c, &sv);
            if (c <= p->in_len)
                n = c;              /* else garbage: keep the whole packet */
        }
        if (n) {
            if (!info.first_len) {      /* what the first report looked like, once */
                unsigned k;
                for (k = 0; k < sizeof info.first_report && k < n; k++)
                    info.first_report[k] = m->in[k];
                info.first_len = (uint8_t) (n > 255 ? 255 : n);
            }
            usbpad_port_report(p->id, m->in, n);
            port_reports[p->id]++;
            p->in_ok_n = p->in_ok_n + 1;
        }
    }
    /* R11w: an OUT the main task handed over goes now, from the OS's USB
     * task (reading B of the R11w log: usbd_transfer from the main task
     * while that task is in its own work). Not on the abort's CANCELLED
     * completion: the port is closing then. */
    if (p->out_pend && p->st == P_OPEN && !closing && ST(status) != OS_CANCELLED)
        send_waiting(p, m);
    usbpad_barrier();
    m->in_cb = 0;
}

/* out_cb, like in_cb, lets shutdown's pending() see this callback (it may
 * run in the USB task, e.g. a CANCELLED completion after MAIN's abort). Its
 * first store and the return after its last one stay invisible: the drain
 * in os_shutdown() covers those few instructions. */
static void os_cb_out(os_xfer xfer, void *priv, unsigned status)
{
    struct os_mem *m = priv;
    struct os_port *p;
    (void) xfer;
    m->out_cb = 1;
    usbpad_barrier();
    m->out_flight = 0;              /* the transfer is ours again */
    p = m->port;
    if (p && m->state == M_USED) {
        info.out_vid = p->vid;
        info.out_pid = p->pid;
        info.out_ep = p->out_ep;
        if (ST(status) != OS_OK && ST(status) != OS_CANCELLED) {
            port_out_errors[p->id]++;
            info.last_error = (int32_t) ST(status);
            info.out_cb_status = (int32_t) ST(status);
            p->out_bad_last = (uint8_t) ST(status);
            usbpad_barrier();
            p->out_bad_n = p->out_bad_n + 1;
        } else if (ST(status) == OS_OK) {
            info.out_done++;
            p->out_ok_n = p->out_ok_n + 1;
        }
        usbpad_barrier();
        p->out_busy = 0;
    }
    usbpad_barrier();
    m->out_cb = 0;
}

/* What usbd_abort_pipe / usbd_close_pipe said. A close that didn't say
 * success may have left the pipe (and its repeating transfer) alive: the
 * OS would then keep writing our buffers after the program is gone, so
 * os_shutdown() never frees the buffers then. Its completions go to cb_in,
 * the shim's trampoline, which the retire points at a stub. */
static void note_abort(unsigned r)
{
    info.aborts++;
    info.last_abort = (int32_t) ST(r);
    if (ST(r) != OS_OK)
        info.abort_err = (int32_t) ST(r);
}

static void note_close(unsigned r)
{
    info.closes++;
    info.last_close = (int32_t) ST(r);
    if (ST(r) != OS_OK) {
        info.close_err = (int32_t) ST(r);
        info.close_fail++;
    }
}

static void note_free(unsigned r)
{
    info.frees++;
    info.last_free = (int32_t) ST(r);
}

/* A record about a block's pipe (the port may be gone: the block keeps its
 * ids). usb: the USB task's ring, else MAIN's. */
static void rec_mem(const struct os_mem *m, int usb, uint8_t step, uint8_t ep, int err, unsigned arg)
{
    tr_ids(usb, m->vid, m->pid, m->port_id, step, ep, err, arg, 'M');
}

/* R11w (2026-11-15). The pipes of a block, in the sound driver's order
 * (nspire-usbaudio ua_os.c close_stream + free_all, proven on this OS at a
 * detach with transfers in flight): each pipe aborted once; then, and only
 * once its transfer has called back, the OUT transfer freed and the pipe
 * closed (the IN pipe first, then the OUT: R11t's order, its IN close
 * proven three times with an Xbox pad). Nothing is freed or closed while
 * its transfer is the OS's: a pipe whose callback has not come by then is
 * KEPT (the return's bit 0 IN, bit 1 OUT) and this is called again later
 * (later = 1: the RETIRE record). Every abort, free and close is recorded
 * with its status (API 7). An abort that fails leaves its pipe and buffers
 * to the OS for good (abort_err: no more attaches, buffers never freed), as
 * before. */

static unsigned retire_mem(struct os_mem *m, int usb, int later)
{
    unsigned kept = 0, r, c;
    /* After shutdown's retire no completion reaches this code (the shim's
     * stub takes it): an attach that raced the shutdown (its pipes opened
     * after the retire) can't see its callbacks, so a successful abort is
     * taken as done there, R11t's way (the fake's synchronous abort calls
     * back into the stub inside it). */
    int gone = cb_retired;

    if (m->in_pipe) {
        if (!m->in_aborted) {
            uint8_t live = m->in_live;
            r = ST(api.abort_pipe(m->in_pipe));
            note_abort(r);
            rec_mem(m, usb, USBPAD_STEP_ABORT, m->in_ep, (int) r,
                    1u | (unsigned) (live != 0) << 1 | (unsigned) (live && !m->in_live) << 2);
            if (r != OS_OK) {
                rec_mem(m, usb, USBPAD_STEP_CLOSE, m->in_ep, (int) r, 1);
                m->in_pipe = NULL;  /* never closed: the OS keeps it and its buffer */
            } else {
                m->in_aborted = 1;
            }
        }
        if (m->in_pipe) {
            if (m->in_live && !gone) {
                kept |= 1;
            } else {
                c = ST(api.close_pipe(m->in_pipe));
                note_close(c);
                rec_mem(m, usb, USBPAD_STEP_CLOSE, m->in_ep, (int) c, 0);
                m->in_pipe = NULL;
                if (later)
                    rec_mem(m, usb, USBPAD_STEP_RETIRE, m->in_ep, (int) c, 1);
            }
        }
    }
    if (m->out_pipe) {
        if (!m->out_aborted) {
            uint8_t live = m->out_flight;
            r = ST(api.abort_pipe(m->out_pipe));
            note_abort(r);
            m->out_was_live = live;
            if (live)
                info.out_aborted_live++;
            rec_mem(m, usb, USBPAD_STEP_ABORT, m->out_ep, (int) r,
                    (unsigned) (live != 0) << 1 | (unsigned) (live && !m->out_flight) << 2);
            if (r != OS_OK) {
                rec_mem(m, usb, USBPAD_STEP_CLOSE, m->out_ep, (int) r, 1u | (unsigned) (live != 0) << 1);
                m->out_xfer = NULL; /* the OS keeps them (a failed abort: in flight) */
                m->out_pipe = NULL;
            } else {
                m->out_aborted = 1;
            }
        }
        if (m->out_pipe) {
            if (m->out_flight && !gone) {
                kept |= 2;
            } else {
                if (m->out_xfer) {
                    r = ST(api.free_xfer(m->out_xfer));
                    note_free(r);
                    rec_mem(m, usb, USBPAD_STEP_FREE, m->out_ep, (int) r, 0);
                    m->out_xfer = NULL;
                }
                c = ST(api.close_pipe(m->out_pipe));
                note_close(c);
                rec_mem(m, usb, USBPAD_STEP_CLOSE, m->out_ep, (int) c, (unsigned) (m->out_was_live != 0) << 1);
                m->out_pipe = NULL;
                if (later)
                    rec_mem(m, usb, USBPAD_STEP_RETIRE, m->out_ep, (int) c, 2);
            }
        }
    }
    return kept;
}

/* The block back (nothing of the OS's in it), or kept until retire_kept()
 * finds its callbacks came. */
static void let_go_mem(struct os_mem *m, unsigned kept)
{
    m->port = NULL;
    usbpad_barrier();
    if (kept) {
        m->state = M_KEPT;
        info.kept_at_detach++;
        info.kept_now++;
    } else {
        m->state = M_FREE;
    }
}

/* USB task (match, attach, detach) or MAIN (shutdown): kept blocks whose
 * callbacks have come are retired now. */
static void retire_kept(int usb)
{
    unsigned i;
    if (cb_retired)
        return;                     /* their callbacks can't reach us now: kept for good */
    for (i = 0; mem && i < MEM_SLOTS; i++)
        if (mem[i].state == M_KEPT && !mem[i].in_cb && !mem[i].out_cb &&
            retire_mem(&mem[i], usb, 1) == 0) {
            mem[i].state = M_FREE;
            info.retired_late++;
            info.kept_now--;
        }
}

/* A kept block still waits for a callback. */
static int kept_waiting(void)
{
    unsigned i;
    for (i = 0; mem && i < MEM_SLOTS; i++)
        if (mem[i].state == M_KEPT)
            return 1;
    return 0;
}

/* A free block for an attach (USB task), or NULL. */
static struct os_mem *take_mem(void)
{
    unsigned i;
    for (i = 0; mem && i < MEM_SLOTS; i++)
        if (mem[i].state == M_FREE) {
            struct os_mem *m = &mem[i];
            m->in_pipe = m->out_pipe = NULL;
            m->out_xfer = NULL;
            m->in_live = m->out_flight = 0;
            m->in_cb = m->out_cb = 0;
            m->in_aborted = m->out_aborted = m->out_was_live = 0;
            m->state = M_USED;
            return m;
        }
    return NULL;
}

/* Only a successful abort establishes that the OUT xfer is no longer in
 * flight. On failure the OS retains it and the whole DMA allocation;
 * callbacks are retired at shutdown. No port buffers may be reused after
 * any abort/close error, because the old pipe may still reference them. */
/* usb: called in the USB task (detach, attach) rather than MAIN (shutdown),
 * for the trace ring. */
/* Review F2 (2026-11-15): R10a cannot tell whether the host halt 68 ms after
 * the Switch Pro's attach followed the refused attach or the abort of its
 * just-queued OUT. So an abort of an OUT pipe with a transfer still in
 * flight is always recorded (CLOSE, arg bit 1, err the abort's status: 0
 * for success), as is a failed abort (bit 0) or close (neither bit). */
/* (Review F2's CLOSE record for an aborted live OUT stays: its arg bit 1;
 * API 7 adds the ABORT record before it, and a CLOSE for every close.) */
/* The port's block: its pipes retired (retire_mem) and the block given back
 * or kept; an OUT still waiting for the IN completion is dropped (never
 * handed to the OS). Records what it kept in p->kept_bits / pend_dropped. */
static void release_mem(struct os_port *p, int usb)
{
    struct os_mem *m = p->m;
    unsigned kept;
    p->pend_dropped = 0;
    if (xchg8(&p->out_pend, 0)) {
        p->pend_dropped = 1;
        info.out_waiting_dropped++;
        p->out_busy = 0;
    }
    if (!m) {
        p->kept_bits = 0;
        return;
    }
    kept = retire_mem(m, usb, 0);
    p->kept_bits = (uint8_t) kept;
    p->m = NULL;
    let_go_mem(m, kept);
}

/* Close an OPEN or QUIET port and hand it back to the core. Detach (USB) and
 * shutdown (MAIN) may both try: close_tok lets exactly one through. */
static void close_port(struct os_port *p, int usb)
{
    if ((p->st != P_OPEN && p->st != P_QUIET) || xchg8(&p->close_tok, 1))
        return;
    p->st = P_CLOSING;              /* the IN callback stops reporting */
    usbpad_barrier();
    release_mem(p, usb);
    usbpad_port_release(p->id);
    p->self = NULL;
    usbpad_barrier();
    p->st = P_FREE;
}

static void calibrate(struct os_port *p);

static int do_ctl(struct os_port *p, uint8_t type, uint8_t req, uint16_t val, uint16_t idx,
                  void *buf, uint16_t len, unsigned *got, uint8_t step);

static int os_xp_control(void *ctx, uint8_t type, uint8_t req, uint16_t val, uint16_t idx,
                         void *buf, uint16_t len, unsigned *got)
{
    struct os_port *p = ctx;
    if (got)
        *got = 0;
    if (!p || !p->in_start || p->st != P_ATTACHING || closing)
        return USBPAD_EIO;          /* only from start(), in the USB task; never once
                                       shutdown has begun (mem may be gone) */
    return do_ctl(p, type, req, val, idx, buf, len, got, USBPAD_STEP_CONTROL);
}

/* HID SET_REPORT(Output, id buf[0]) on EP0, from start() only (usbpad_internal.h). */
static int os_xp_set_report(void *ctx, const void *buf, unsigned len)
{
    struct os_port *p = ctx;
    const uint8_t *b = buf;
    int r;
    if (!p || !p->in_start || p->st != P_ATTACHING || closing || p->ifcls != 3)
        return USBPAD_ENOTSUP;
    if (!b || !len || len > OUT_BUF)
        return USBPAD_EINVAL;
    r = do_ctl(p, 0x21, 0x09 /* SET_REPORT */, (uint16_t) (0x0200 | b[0]), p->ifno, (void *) b,
               (uint16_t) len, NULL, USBPAD_STEP_SET_REPORT);
    if (r == 0)
        info.set_report_ok++;
    else
        info.set_report_err++;
    return r;
}

/* The request, recorded as step (CONTROL: arg bmRequestType << 8 |
 * bRequest; SET_REPORT: arg = bytes); err the OS's status, or the driver's
 * refusal (< 0) when it never reached the OS. */
static int do_ctl(struct os_port *p, uint8_t type, uint8_t req, uint16_t val, uint16_t idx,
                  void *buf, uint16_t len, unsigned *got, uint8_t step)
{
    struct os_mem *m;
    unsigned s;
    void *data;
    unsigned arg = step == USBPAD_STEP_SET_REPORT ? len : (unsigned) type << 8 | req;

    if (len > CTL_BUF || (len && !buf))
        return USBPAD_EINVAL;
    /* A data stage needs the data form: either buffer is wrong under the
     * other reading (a plain pointer read as a descriptor sends the data to
     * the address in its first word, 0 for a zeroed IN buffer). Unknown
     * (not needed yet, or a probe failed): at most two probes, then refuse. No-data
     * requests (SET_IDLE, SET_INTERFACE) pass NULL and are safe either way. */
    if (len && ctl_conv == USBPAD_OS_CTL_UNKNOWN) {
        while (p->cal_tried < 2 && ctl_conv == USBPAD_OS_CTL_UNKNOWN) {
            p->cal_tried++;
            calibrate(p);
            if (closing)
                return USBPAD_EIO;
        }
        if (ctl_conv == USBPAD_OS_CTL_UNKNOWN) {
            tr(p, 1, step, 0, USBPAD_EIO, arg);    /* not sent: data form unknown */
            return USBPAD_EIO;
        }
    }
    m = p->m;
    if (type & 0x80)
        memset(m->ctl, 0, len);
    else if (len)
        memcpy(m->ctl, buf, len);
    m->req[0] = type;
    m->req[1] = req;
    m->req[2] = (uint8_t) val;
    m->req[3] = (uint8_t) (val >> 8);
    m->req[4] = (uint8_t) idx;
    m->req[5] = (uint8_t) (idx >> 8);
    m->req[6] = (uint8_t) len;
    m->req[7] = (uint8_t) (len >> 8);
    m->ctl_desc.buf = m->ctl;
    m->ctl_desc.zero1 = m->ctl_desc.zero2 = 0;
    data = !len ? NULL : ctl_conv == USBPAD_OS_CTL_DESC ? (void *) &m->ctl_desc : (void *) m->ctl;
    s = ST(api.do_request(p->dev, m->req, data));
    if (closing)                    /* shutdown ran while we waited: back out (m is
                                       kept, see os_shutdown, but core state isn't) */
        return USBPAD_EIO;
    tr(p, 1, step, 0, (int) s, arg);
    /* usbd_do_request has no SHORT_XFER_OK and no count: a short reply is
     * USBD_SHORT_XFER, its data is in place and the rest reads 0. */
    if (s == OS_OK || (s == OS_SHORT && (type & 0x80))) {
        if ((type & 0x80) && len)
            memcpy(buf, m->ctl, len);
        if (got)
            *got = len;
        return 0;
    }
    info.last_error = (int32_t) s;
    return s == OS_STALLED ? USBPAD_ESTALL : s == OS_TIMEOUT ? USBPAD_ETIMEDOUT : USBPAD_EIO;
}

static int submit_out(struct os_port *p, struct os_mem *m, int usb, unsigned len, os_cb done);

/* MAIN: the pad's IN reports flow: a completion not yet noted (the classes'
 * tick() runs before the backend's poll notes them), or one within
 * USBPAD_OS_IN_FLOW_POLLS. */
static int in_flowing(const struct os_port *p)
{
    if (p->seen_gen != p->gen)      /* a new attach MAIN has not noted yet */
        return p->in_ok_n != 0;
    if (p->in_ok_n != p->seen_in_ok)
        return 1;
    return p->in_seen_poll && polls - p->in_seen_poll <= USBPAD_OS_IN_FLOW_POLLS;
}

/* MAIN (tick) or USB (start). Never blocks: one transfer in flight. */
static int os_xp_intr_out(void *ctx, const void *buf, unsigned len)
{
    struct os_port *p = ctx;
    struct os_mem *m;
    uint8_t st = p ? p->st : P_FREE;
    os_cb done = cb_out;            /* NULL only if open_out() opened no pipe */
    /* (TI's usbd_transfer, CX II OS 6.4 code captured 2026-11-14: 19 ABORTED
     * if the pipe is being aborted or the bus is not running, 18 INVALID
     * PARAMETER for a NULL buffer descriptor or data pointer, else the host
     * driver's verdict; queued asynchronously it returns 2 IN PROGRESS, as
     * NetBSD does. It never waits unless the xfer is SYNCHRONOUS (flag 2):
     * no task restriction in the function itself. R10a's 8BitDo LED "out_err
     * 1, last_err 2" was this 2, read with the SDK's NetBSD numbering.) */

    int usb = st == P_ATTACHING;    /* start() in the USB task, else tick() in MAIN */
    int r;

    if (!p || closing || !(st == P_OPEN || (st == P_ATTACHING && p->in_start)))
        return USBPAD_EIO;          /* detached (or not ours): never touch the OS */
    m = p->m;
    if (p->out_failed)
        r = USBPAD_EIO;             /* no pipe, or one that never completes (os_poll) */
    else if (!m || !m->out_xfer)
        r = USBPAD_ENOEP;
    else if (!done)
        r = USBPAD_EIO;             /* a straggler past the next init's clear */
    else if (!buf || !len || len > OUT_BUF)
        r = USBPAD_EINVAL;
    else
        r = 0;
    if (r) {                        /* refused before the OS saw it */
        tr(p, usb, USBPAD_STEP_OUT, p->out_ep, r, len);
        return r;
    }
    if (xchg8(&p->out_busy, 1))
        return USBPAD_EBUSY;        /* not recorded: the classes retry each poll */
    memcpy(m->out, buf, len);
    m->out_desc.buf = m->out;
    m->out_desc.zero1 = m->out_desc.zero2 = 0;
    /* R11w: the main task while the pad's reports flow: the packet waits
     * for the next IN completion, which sends it from the OS's USB task
     * (send_waiting); os_poll sends it from here after
     * USBPAD_OS_OUT_DEFER_POLLS without one (fallback). The attach's (start)
     * packets go at once, from the attach, as before. */
    if (!usb && !config.out_from_main && in_flowing(p)) {
        p->pend_len = (uint16_t) len;
        p->pend_poll = polls;
        p->out_stamp = polls;
        info.out_deferred++;
        tr(p, 0, USBPAD_STEP_OUT_DEFER, p->out_ep, 0, len);
        usbpad_barrier();
        p->out_pend = 1;
        return 0;
    }
    return submit_out(p, m, usb, len, done);
}

/* usbd_setup_xfer + usbd_transfer of the packet in m->out (p->out_busy
 * taken), from the attach (usb) or MAIN, recorded as OUT. */
static int submit_out(struct os_port *p, struct os_mem *m, int usb, unsigned len, os_cb done)
{
    unsigned s;
    uint8_t st = p->st;
    PREEMPT_POINT(USBPAD_OS_PT_OUT);
    /* TI setup_xfer stores this descriptor; transfer dereferences its
     * buffer and two flags (CX II OS 6.4 code, 2026-11-14). */
    m->out_flight = 1;
    usbpad_barrier();
    api.setup_xfer(m->out_xfer, m->out_pipe, m, &m->out_desc, len, 0, OUT_TIMEOUT, done);
    s = ST(api.transfer(m->out_xfer));
    tr(p, usb, USBPAD_STEP_OUT, p->out_ep, (int) s, len);
    if (s != OS_OK && s != OS_INPROG) {
        m->out_flight = 0;
        port_out_errors[p->id]++;
        info.last_error = (int32_t) s;
        info.out_sync_status = (int32_t) s;
        info.out_vid = p->vid;
        info.out_pid = p->pid;
        info.out_ep = p->out_ep;
        if (st == P_ATTACHING)
            info.out_err_start++;
        else
            info.out_err_main++;
        p->out_busy = 0;            /* not queued: no callback will come */
        return USBPAD_EIO;
    }
    if (st == P_ATTACHING)
        info.out_ok_start++;
    else
        info.out_ok_main++;
    p->out_stamp = polls;
    info.out_sent++;
    return 0;
}

/* R11w: inside the IN completion (the OS's USB task, or its interrupt): the
 * packet the main task handed over (os_xp_intr_out) goes now. Callbacks only
 * count (usbpad_internal.h): MAIN records them (note_completions, OUT_CB). */
static void send_waiting(struct os_port *p, struct os_mem *m)
{
    os_cb done = cb_out;
    unsigned s;
    if (!xchg8(&p->out_pend, 0))
        return;                     /* the main task's fallback took it */
    if (!done || !m->out_xfer || !m->out_pipe) {
        p->cb_last = 0xFF;
        p->cb_bad_n = p->cb_bad_n + 1;
        usbpad_barrier();
        p->out_busy = 0;
        return;
    }
    m->out_flight = 1;
    usbpad_barrier();
    api.setup_xfer(m->out_xfer, m->out_pipe, m, &m->out_desc, p->pend_len, 0, OUT_TIMEOUT, done);
    s = ST(api.transfer(m->out_xfer));
    p->cb_last = (uint8_t) s;
    if (s != OS_OK && s != OS_INPROG) {
        m->out_flight = 0;
        port_out_errors[p->id]++;
        p->cb_bad_n = p->cb_bad_n + 1;
        usbpad_barrier();
        p->out_busy = 0;            /* not queued: no callback will come */
        return;
    }
    p->cb_ok_n = p->cb_ok_n + 1;
}

/* Learn usbd_do_request's data form with GET_DESCRIPTOR(DEVICE). The buffer
 * starts with a TI descriptor pointing 512 bytes further on: read as a plain
 * pointer the 18 bytes overwrite the descriptor, read as a descriptor they
 * land at +512. Either way they stay inside our buffer. A failed or
 * unmatched probe leaves ctl_conv UNKNOWN: os_xp_control() then probes once
 * more and refuses data stages (USBPAD_EIO) until a probe succeeds. */
static void calibrate(struct os_port *p)
{
    struct os_mem *m = p->m;
    struct usbpad_os_buf *d = (struct usbpad_os_buf *) (void *) m->ctl;
    const uint8_t *raw = m->ctl, *far = m->ctl + 512;
    unsigned s, i;

    memset(m->ctl, 0, CTL_BUF);
    d->buf = m->ctl + 512;
    d->zero1 = d->zero2 = 0;
    memcpy(m->req, "\x80\x06\x00\x01\x00\x00\x12\x00", 8);
    s = ST(api.do_request(p->dev, m->req, m->ctl));
    info.cal_status = (int32_t) s;
    for (i = 0; i < 4; i++) {       /* what came back, where: if neither reading fits */
        info.cal_raw[i] = raw[i];
        info.cal_far[i] = far[i];
    }
    if (s != OS_OK && s != OS_SHORT) {
        info.last_error = (int32_t) s;
        tr(p, 1, USBPAD_STEP_CTL_FORM, 0, (int) s, ctl_conv);
        return;                     /* inconclusive */
    }
    if (raw[0] == 18 && raw[1] == USBPAD_DT_DEVICE && le16(raw + 8) == p->vid &&
        le16(raw + 10) == p->pid)
        ctl_conv = USBPAD_OS_CTL_RAW;
    else if (far[0] == 18 && far[1] == USBPAD_DT_DEVICE && le16(far + 8) == p->vid &&
             le16(far + 10) == p->pid)
        ctl_conv = USBPAD_OS_CTL_DESC;
    tr(p, 1, USBPAD_STEP_CTL_FORM, 0, ctl_conv == USBPAD_OS_CTL_UNKNOWN ? USBPAD_EIO : (int) s,
       ctl_conv);
}

/* The interrupt OUT pipe: usbd_open_pipe (the OS's usbd_open_pipe_ival with
 * USBD_DEFAULT_INTERVAL, i.e. the endpoint's own bInterval: captured code,
 * 2026-11-14) on the interface's first interrupt OUT endpoint, exclusive,
 * and one xfer for it. Recorded as OUT_OPEN either way. */
/* (2026-12-02, usbshim_halt.h) TI's open of an interrupt pipe sends the device
 * CLEAR_FEATURE(HALT) with a 5 s limit and gives the pipe up, the endpoint
 * left IN USE for good, when that one request gets no answer: the 8BitDo
 * 2dc8:310b behind the owner's hub 214b:7260 in 4 attaches of 7 (r13, the
 * CX's r19 evening, Nov 26: "in_open ep84: OS 12 timed out", then "OS 8
 * busy"; Dec 2 the same), never on the adapter's own port. The OS configured
 * the device for this attach moments before (its toggles at DATA0): the
 * open goes without the request, as a bulk pipe's does on TI's OS and every
 * pipe's on Linux. In only for the open itself (other drivers' opens, the
 * Bluetooth dongle's event pipe opened again on the same configuration,
 * keep the OS's request); an OS whose code is not the one read: the OS's
 * open as before, the retry below its fallback. Returns 1 when it went in. */
static int nohalt_begin(void)
{
#ifdef HAVE_NOHALT
    int r = usbshim_nohalt_set(1);
    info.nohalt = (int8_t) r;
    return r == 1;
#else
    info.nohalt = -1;
    return 0;
#endif
}

static void nohalt_end(int in, unsigned s)
{
#ifdef HAVE_NOHALT
    if (in) {
        (void) usbshim_nohalt_set(0);
        if (s == OS_OK)
            info.open_nohalt++;
    }
#else
    (void) in;
    (void) s;
#endif
}

static void open_out(struct os_port *p, uint8_t ep)
{
    struct os_mem *m = p->m;
    unsigned s;
    int nh;
    m->out_pipe = NULL;
    if (!have_out) {
        tr(p, 1, USBPAD_STEP_OUT_OPEN, ep, USBPAD_ENOEP, 0);
        return;                     /* intr_out says ENOEP */
    }
    if (!cb_out) {                  /* no trampoline for its completion: */
        p->out_failed = 1;          /* no pipe, intr_out says EIO */
        tr(p, 1, USBPAD_STEP_OUT_OPEN, ep, USBPAD_ENOMEM, 0);
        return;
    }
    nh = nohalt_begin();
    s = ST(api.open_pipe(p->iface, ep, OS_EXCLUSIVE, &m->out_pipe));
    nohalt_end(nh, s);
    /* (2026-11-21, r19-usb) TI's open sends the device CLEAR_FEATURE(HALT)
     * for the endpoint, with its 5 s limit, and says TIMEOUT when no answer
     * came. r19's CX (OS 4.5, the 8BitDo 2dc8:310b behind a hub, USB sound
     * streaming on it): "out_open ep05: OS 12 timed out" after 5 s, and the
     * device's next requests, the IN pipe's open with its own CLEAR_FEATURE
     * among them, answered at once; without its OUT pipe the pad never sent
     * a report (23 s, its LED packet never went). r13's CX II had the IN
     * open time out the same way, the pad given up. So once more, at once:
     * one more request when it answers, at most another 5 s in this attach
     * when it doesn't (the trace has both tries). */
    if (s == OS_TIMEOUT && !closing) {
        tr(p, 1, USBPAD_STEP_OUT_OPEN, ep, (int) s, 0);
        info.open_timeouts++;
        m->out_pipe = NULL;
        nh = nohalt_begin();
        s = ST(api.open_pipe(p->iface, ep, OS_EXCLUSIVE, &m->out_pipe));
        nohalt_end(nh, s);
        if (s == OS_OK && m->out_pipe)
            info.open_retried_ok++;
    }
    if (s != OS_OK || !m->out_pipe) {
        m->out_pipe = NULL;
        p->out_failed = 1;
        tr(p, 1, USBPAD_STEP_OUT_OPEN, ep, s != OS_OK ? (int) s : USBPAD_EIO, 0);
        return;
    }
    m->out_xfer = api.alloc_xfer(p->dev);
#ifdef HAVE_XFER_MARK
    /* (its own block too: fresh from the pool, nothing aborts it yet; its
     * transfers have a 500 ms limit, whose abort a stale mark would hang) */
    if (m->out_xfer && usbshim_xfer_unmark(m->out_xfer))
        info.pool_cleaned++;
#endif
    if (!m->out_xfer) {
        /* Nothing was queued on it: no abort needed. A close that says no is
         * counted (note_close: shutdown then keeps the buffers, attach takes
         * no more pads) and traced, as every other close (review F6; API 7:
         * every close is recorded). */
        unsigned c = ST(api.close_pipe(m->out_pipe));
        note_close(c);
        tr(p, 1, USBPAD_STEP_CLOSE, ep, (int) c, 0);
        m->out_pipe = NULL;
        p->out_failed = 1;
        tr(p, 1, USBPAD_STEP_OUT_OPEN, ep, USBPAD_ENOMEM, 0);
        return;
    }
    tr(p, 1, USBPAD_STEP_OUT_OPEN, ep, 0, p->out_maxpkt);
}

/* The OS offered an interface our match took, and the attach can't give it
 * a port: keep it all the same, with nothing open (a device nobody claims
 * preceded R10a's host halt, 2026-11-14), and say why. Detach finds no port
 * for it: nothing to close. */
static int keep_unclaimed(uint16_t vid, uint16_t pid, uint8_t kind, uint8_t step, int err)
{
    info.kept_unclaimed++;
    tr_ids(1, vid, pid, -1, USBPAD_STEP_QUIET, 0, err, step, 'M');
    usbpad_notice_ex(USBPAD_EV_UNSUPPORTED, kind, vid, pid, step, 0, err);
    return 0;
}

/* THE RULE (2026-11-15, R11u): once our match has said yes, the attach says
 * success, always. R11u's CX II (OS 6.4.0.74) offered a USB sound card's
 * volume-key HID interface (0d8c:0014 if3, score 5); its attach returned
 * ENXIO after the generic class read a report descriptor with no gamepad in
 * it, and for the remaining 705 s of the session the OS offered nothing
 * more (matches=5 attaches=1 throughout, six later plug-ins enabled and
 * never offered) until the adapter came out. R10a fits (the Switch Pro's
 * refused attach, the 8BitDo's refused if2, nothing offered after). A match
 * that says 0 is harmless: the OS calls no attach then.
 *
 * An attach whose offer our match could not have taken (shutting down, an
 * offer unreadable here, device level, a calculator: match answers 0 to
 * each, so TI's OS does not call this for them), or one that comes while
 * shutdown runs: kept with nothing at all (no port, no pipe; its detach
 * finds nothing to close). */
static int keep_nothing(uint16_t vid, uint16_t pid, uint8_t step, int err)
{
    info.kept_odd++;
    if (!closing)
        tr_ids(1, vid, pid, -1, USBPAD_STEP_QUIET, 0, err, step, 'M');
    return 0;
}

static void note_not_pad(const struct usbpad_iface *ifc)
{
    info.not_pad_vid = ifc->vid;
    info.not_pad_pid = ifc->pid;
    info.not_pad_if = ifc->number;
    info.not_pad_cls = ifc->cls;
    info.not_pad_sub = ifc->subclass;
    info.not_pad_proto = ifc->protocol;
    usbpad_barrier();
    info.not_pads++;
}

/* The class looked (generic HID: a report descriptor without a joystick or
 * gamepad collection) and said "not a game controller" (ENOTSUP), nothing
 * of ours in flight. Until R11u this was handed back to the OS (ENXIO), and
 * that one refusal stopped the OS's offers for the session. Now it is kept,
 * quiet, and costs nothing from here: its port goes back to the core at once
 * (no slot, no report ring), the OUT pipe opened for start() is closed
 * (idle: no transfer was queued on it), no IN pipe, no OS time asked for, no
 * event (it is not a failure; usbpad_os_info()->not_pads says it). Its
 * detach finds no port: nothing to close. */
static int keep_not_pad(struct os_port *p, int port, const struct usbpad_iface *ifc)
{
    release_mem(p, 1);
    note_not_pad(ifc);
    tr(p, 1, USBPAD_STEP_QUIET, 0, USBPAD_ENOTSUP, USBPAD_STEP_START);
    p->self = NULL;
    usbpad_port_release(port);
    usbpad_barrier();
    p->st = P_FREE;
    return 0;
}

static int attach_body(device_t self)
{
    struct offer o;
    const struct usbpad_class *cls;
    struct usbpad_iface ifc;
    uint8_t synth[SYNTH_MAX];
    struct os_port *p;
    struct os_mem *m;
    int port, score = 0, r;
    unsigned s;
    int in_timed_out = 0, nh;
    uint8_t fail_step = USBPAD_STEP_NONE;
    os_cb in_done;
    os_pipe in_pipe = NULL;
    int out_later = 0;

    info.attach_step = USBPAD_OS_A_NONE;
    info.attach_err = OS_ENXIO;
    /* Not ours to hold, and our match said 0 to each of these (so the OS
     * should not be here): kept with nothing, never refused (keep_nothing). */
    if (!up || closing || info.abort_err || info.close_fail)
        return keep_nothing(0, 0, USBPAD_STEP_NONE, USBPAD_ENODEV);
    if (read_offer(self, &o) != 0 || !o.iface || is_ti(&o))
        return keep_nothing(o.vid, o.pid, USBPAD_STEP_DESC, USBPAD_EINVAL);
    /* From here on our match said yes, and every path returns 0 (THE RULE,
     * above keep_nothing): a pad whose bring-up fails is kept quiet (P_QUIET,
     * or with no port at all), what is not a game controller is kept with
     * nothing open (keep_not_pad), and a shutdown that runs meanwhile gives
     * the port back and still says success. (R10a, 2026-11-14: the Switch
     * Pro's one refused attach, the OS halted its host 68 ms later.) */
    if (fill_ifc(&o, &ifc, synth) != 0 || !(cls = pick(&ifc, &score)) || score <= 0)
        return keep_unclaimed(o.vid, o.pid, USBPAD_KIND_NONE, USBPAD_STEP_DESC, USBPAD_EINVAL);
    pool_clean(o.dev);              /* (2026-11-16) before the pipes take their blocks */
    info.attach_step = USBPAD_OS_A_FILL;
    info.ifc_vid = ifc.vid;
    info.ifc_pid = ifc.pid;
    info.ifc_in = ifc.in.addr;
    info.ifc_out = ifc.out.addr;
    info.ifc_maxpkt = ifc.in.maxpkt;
    info.ifc_hidlen = ifc.hid_report_len;
    if ((port = usbpad_port_claim()) < 0) {
        info.attach_err = port;     /* every port taken */
        return keep_unclaimed(ifc.vid, ifc.pid, cls->kind, USBPAD_STEP_CLAIM, port);
    }
    info.attach_step = USBPAD_OS_A_CLAIM;
    p = &ports[port];
    /* R11w: a free memory block (a detached pad's kept one is not reused
     * until its late callback came: retire_kept, at this attach's entry). */
    if (p->st != P_FREE || !(m = take_mem())) {    /* (the first: can't happen) */
        usbpad_port_release(port);
        info.attach_err = USBPAD_ENOMEM;
        return keep_unclaimed(ifc.vid, ifc.pid, cls->kind, USBPAD_STEP_CLAIM, USBPAD_ENOMEM);
    }
    m->vid = ifc.vid;
    m->pid = ifc.pid;
    m->in_ep = ifc.in.addr;
    m->out_ep = ifc.out.addr;
    m->port_id = (int8_t) port;
    m->port = p;
    p->m = m;
    p->close_tok = 0;
    p->out_busy = 0;
    p->out_pend = 0;
    p->pend_len = 0;
    p->pend_poll = 0;
    p->in_ok_n = p->cb_ok_n = p->cb_bad_n = 0;
    p->cb_last = 0;
    p->in_seen_poll = 0;
    p->kept_bits = p->pend_dropped = 0;
    p->out_failed = 0;
    p->cal_tried = 0;
    p->stale = 0;
    p->silent = 0;
    p->err_flag = 0;
    p->out_stamp = 0;
    p->id = (uint8_t) port;
    p->kind = cls->kind;
    p->out_ep = ifc.out.addr;
    p->out_maxpkt = ifc.out.maxpkt;
    p->in_ep = ifc.in.addr;
    p->ifno = ifc.number;
    p->ifcls = ifc.cls;
    p->in_len = ifc.in.maxpkt;
    p->vid = ifc.vid;
    p->pid = ifc.pid;
    p->self = self;
    p->dev = o.dev;
    p->iface = o.iface;
    p->out_ok_n = p->out_bad_n = p->in_bad_n = 0;
    p->out_bad_last = p->in_bad_last = 0;
    m->in_pipe = m->out_pipe = NULL;
    usbpad_barrier();
    p->gen = p->gen + 1;            /* MAIN starts counting this attach's completions */
    p->st = P_ATTACHING;
    tr(p, 1, USBPAD_STEP_CLAIM, 0, 0, cls->kind);

    if (ifc.in.maxpkt == 0 || ifc.in.maxpkt > IN_BUF) {
        fail_step = USBPAD_STEP_DESC;   /* no IN transfer we could size */
        info.attach_err = USBPAD_EINVAL;
        tr(p, 1, USBPAD_STEP_DESC, ifc.in.addr, USBPAD_EINVAL, ifc.in.maxpkt);
        usbpad_notice_ex(USBPAD_EV_UNSUPPORTED, cls->kind, ifc.vid, ifc.pid, USBPAD_STEP_DESC,
                         ifc.in.addr, USBPAD_EINVAL);
        goto fail;
    }
    /* The IN pipe can't be opened safely without a trampoline: give up
     * before start() talks to the pad. Unreachable with the real shim (a
     * fresh block has USBSHIM_CALLBACKS = 4 slots, we take 2). */
    if (!(in_done = cb_in)) {
        fail_step = USBPAD_STEP_IN_OPEN;
        info.attach_err = USBPAD_ENOMEM;
        tr(p, 1, USBPAD_STEP_IN_OPEN, ifc.in.addr, USBPAD_ENOMEM, 0);
        usbpad_notice_ex(USBPAD_EV_UNSUPPORTED, cls->kind, ifc.vid, ifc.pid, USBPAD_STEP_IN_OPEN,
                         ifc.in.addr, USBPAD_ENOMEM);
        goto fail;
    }

    /* A class with no control data requests needs no calibration. In
     * particular Sony USB input and Switch input must not wait on an
     * optional GET_DESCRIPTOR before the IN pipe can open. */
    info.attach_step = USBPAD_OS_A_CAL;
    if (closing)                    /* shut down while we were in the OS */
        goto fail;
    out_later = config.in_first && cls->kind == USBPAD_KIND_XINPUT && ifc.out.addr;
    if (ifc.out.addr && !out_later)
        open_out(p, ifc.out.addr);
    p->in_start = 1;
    r = usbpad_port_start(port, &ifc, &xports[port]);
    p->in_start = 0;
    info.attach_step = USBPAD_OS_A_START;
    /* The kind start() settled on (a DualSense, not the Sony class's
     * default DS4) for the trace and the notices (2026-11-15). */
    if (usbpad_port_kind(port) != USBPAD_KIND_NONE)
        p->kind = usbpad_port_kind(port);
    if (!closing)
        tr(p, 1, USBPAD_STEP_START, 0, r, p->kind);
    if (r < 0 || closing) {
        info.attach_err = r < 0 ? (int32_t) r : OS_ENXIO;
        fail_step = USBPAD_STEP_START;
        goto fail;
    }
    PREEMPT_POINT(USBPAD_OS_PT_OPEN_IN);
    m->in_desc.buf = m->in;
    m->in_desc.zero1 = m->in_desc.zero2 = 0;
    m->in_live = 1;                 /* from the open on, its repeating transfer is the OS's */
    nh = nohalt_begin();
    s = ST(api.open_pipe_intr(p->iface, ifc.in.addr, OS_SHORT_OK, &in_pipe, m, &m->in_desc,
                              p->in_len, in_done, OS_DEF_IVAL));
    nohalt_end(nh, s);
    /* (r19-usb) TI's TIMEOUT for the IN pipe too (r13's CX II, the same pad
     * behind the hub: "in_open ep84: OS 12 timed out", given up): once more,
     * as open_out does */
    if (s == OS_TIMEOUT && !closing) {
        tr(p, 1, USBPAD_STEP_IN_OPEN, ifc.in.addr, (int) s, p->in_len);
        info.open_timeouts++;
        in_timed_out = 1;
        in_pipe = NULL;
        nh = nohalt_begin();
        s = ST(api.open_pipe_intr(p->iface, ifc.in.addr, OS_SHORT_OK, &in_pipe, m, &m->in_desc,
                                  p->in_len, in_done, OS_DEF_IVAL));
        nohalt_end(nh, s);
        if (s == OS_OK && in_pipe)
            info.open_retried_ok++;
    }
    info.attach_step = USBPAD_OS_A_OPEN_IN;
    if (s != OS_OK || !in_pipe) {
        int e = s != OS_OK ? (int) s : USBPAD_EIO;
        /* On CX II the OS frees its pipe after a failed ClearEndpointHalt but
         * can leave the endpoint busy. A later submission error can also leave
         * an already-closed pipe in the output argument. Only a successful open
         * gives us a pipe to close. Keep the timeout as the failure's cause. */
        int cause = in_timed_out && s == USBSHIM_USB_BUSY ? OS_TIMEOUT : e;
        m->in_live = 0;
        info.last_error = cause;
        info.attach_err = cause;
        fail_step = USBPAD_STEP_IN_OPEN;
        if (!closing) {
            tr(p, 1, USBPAD_STEP_IN_OPEN, ifc.in.addr, e, p->in_len);
            usbpad_notice_ex(USBPAD_EV_UNSUPPORTED, p->kind, ifc.vid, ifc.pid,
                             USBPAD_STEP_IN_OPEN, ifc.in.addr, cause);
        }
        goto fail;
    }
    m->in_pipe = in_pipe;
    usbpad_barrier();
    /* (2026-11-22) in_first: the X-input pad's OUT pipe now, the IN one open,
     * before it goes live (its tick's LED command finds the pipe) */
    if (out_later && !closing) {
        tr(p, 1, USBPAD_STEP_IN_OPEN, ifc.in.addr, (int) s, p->in_len);   /* (in the order made) */
        open_out(p, ifc.out.addr);
    }
    p->st = P_OPEN;
    usbpad_port_live(port);
    info.attach_step = USBPAD_OS_A_LIVE;
    info.attach_err = 0;
    if (closing) {
        close_port(p, 1);           /* shutdown ran while we were in the OS: it may have missed us */
        return 0;
    }
    if (!out_later)
        tr(p, 1, USBPAD_STEP_IN_OPEN, ifc.in.addr, (int) s, p->in_len);
    tr(p, 1, USBPAD_STEP_LIVE, 0, 0, p->kind);
    return 0;

fail:
    if (closing) {
        /* Shutdown ran while we were in the OS: the port goes back (shutdown
         * closes only OPEN and QUIET ports, and waits for this ATTACHING
         * one), the attach still says success (an error would be TI's one
         * refusal too; detach then reaches the retired stub). */
        release_mem(p, 1);
        p->self = NULL;
        usbpad_port_release(port);
        usbpad_barrier();
        p->st = P_FREE;
        return 0;
    }
    if (info.attach_err == USBPAD_ENOTSUP && !p->out_busy)
        return keep_not_pad(p, port, &ifc);
    if (info.attach_err == USBPAD_ENOTSUP)
        note_not_pad(&ifc);         /* not a pad either, but an OUT of its start() is
                                       still the OS's: kept below until detach */
    {
        /* A recognised pad whose bring-up failed stays ours until detach,
         * quiet: no IN pipe, no reports. Nothing is aborted inside the
         * attach (R10a's d74a333 aborted the Switch Pro's just-queued OUT
         * here, then refused: the OS halted its host 68 ms later); the OUT
         * pipe, and a transfer still in flight on it, are closed at detach
         * (or shutdown), as a live pad's are. The core claim is kept, so
         * its id can't be reused while this device_t stays bound. */
        p->st = P_QUIET;
        usbpad_port_quiet(port);    /* its class line in the diag (review F5) */
        info.quiet_attaches++;
        info.quiet_step = fail_step;
        info.quiet_err = info.attach_err;
        tr(p, 1, USBPAD_STEP_QUIET, 0, (int) info.attach_err, fail_step);
        return 0;
    }
}

/* Every path of attach_body() returns 0; this returns 0 whatever it says, so
 * that no later change can bring a refused attach back (THE RULE). */
static int os_cb_attach(device_t self)
{
    enter();
    info.attaches++;
    if (!closing)
        retire_kept(1);             /* R11w: a detach's kept pipes whose callback came */
    (void) attach_body(self);
    leave();
    return 0;
}

static int os_cb_detach(device_t self)
{
    unsigned i;
    enter();
    info.detaches++;
    dumped_dev = NULL;              /* the next device may get this handle (F5) */
    dumped_self = NULL;
    for (i = 0; i < USBPAD_MAX_PORTS; i++) {
        struct os_port *p = &ports[i];
        if ((p->st == P_OPEN || p->st == P_QUIET) && p->self == self) {
            if (p->dev == probe_dev)
                probe_dev = NULL;
            /* arg (review F2): bit 0 quiet, bit 1 an OUT still in flight
             * (R11w: the OS's: queued, not called back; one still waiting
             * for the IN completion is the DETACH_END's bit 2), bits 2-15
             * the polls since it was queued (capped). */
            if (!closing) {
                int live = p->m && p->m->out_flight;
                uint32_t age = live ? polls - p->out_stamp : 0, in_age, reps;
                if (live)
                    info.detach_out_live++;
                tr(p, 1, USBPAD_STEP_DETACH, live ? p->out_ep : 0, 0,
                   (unsigned) (p->st == P_QUIET) | (unsigned) (live != 0) << 1 |
                   (unsigned) (age > 0x3FFF ? 0x3FFF : age) << 2);
                in_age = p->in_seen_poll ? polls - p->in_seen_poll : 0x1FFF;
                reps = p->in_ok_n;
                close_port(p, 1);
                if (p->kept_bits)
                    info.detach_late++;
                /* R11w: the detach's end: what was kept for later, an OUT
                 * dropped before the OS had it, the pad's last report */
                tr(p, 1, USBPAD_STEP_DETACH_END, 0, (int) (reps > 32767 ? 32767 : reps),
                   (unsigned) p->kept_bits | (unsigned) (p->pend_dropped != 0) << 2 |
                   (unsigned) (in_age > 0x1FFF ? 0x1FFF : in_age) << 3);
            } else {
                close_port(p, 1);   /* lost to shutdown: it closes (see "Shutdown") */
            }
            break;
        }
    }
    if (!closing)
        retire_kept(1);             /* R11w: kept pipes whose callback came meanwhile */
    leave();
    return 0;
}

/* ---- MAIN ------------------------------------------------------------------------- */

static int cable_present(void)
{
    return nspire_link_cable_present ? nspire_link_cable_present() != 0 : 0;
}

static int do_register(void)
{
    usbshim_t *s;
#ifdef USBPAD_HOST_TEST
    if (!HAVE_SHIM())
        return USBPAD_ENOTSUP;
#endif
    up = 1;                         /* the OS may call back from inside */
    usbpad_barrier();
    s = usbshim_register("usbpad", os_cb_match, os_cb_attach, os_cb_detach, SOFTC_SIZE);
    if (!s) {
        up = 0;
        status_text = "Not enough memory for USB pads";
        return USBPAD_ENOMEM;
    }
    /* Both from a fresh block: 2 of its USBSHIM_CALLBACKS slots. An attach
     * the OS might run from inside usbshim_register (not known to happen:
     * usbshim.h, a device plugged before registering isn't offered) sees
     * cb_in NULL and refuses, as with a full block. */
    cb_in = usbshim_callback(s, os_cb_in);
    cb_out = usbshim_callback(s, os_cb_out);
    cb_probe = usbshim_callback(s, os_cb_probe);   /* (2026-11-18: the hub probe's end; a third slot of 4) */
    info.callbacks = (uint8_t) ((cb_in ? 1 : 0) | (cb_out ? 2 : 0));
    usbpad_barrier();
    shim = s;
    reg_poll = polls;
    /* Kept for the diag only: what it means on TI's OS is unknown (PAD-4). */
    info.reg_result = usbshim_os_result(shim);
    return 0;
}

static int pending(void);

/* usbshim_usb_status_abi() through errstr_seen(): the shim's check stops at
 * the first name that differs, so the last index asked for is the one that
 * failed (review F3, 2026-11-15). The only capture is CX II OS 6.4.0.74's
 * table (bounded, 0..20): on another OS a name that differs, or a pointer
 * that is NULL or outside RAM, is recorded (abi_bad, abi_got) and never
 * read past; the diag's status_abi line says which, so a CX or OS 6.2 run
 * shows why it has no pads. MAIN, init. */
static unsigned abi_last;
static const char *abi_last_s;

static const char *errstr_seen(unsigned i)
{
    const char *s = api.errstr(i);
    abi_last = i;
    abi_last_s = s;
    return ram_ok(s, 80, 1) ? s : NULL;     /* usbshim_usb_status_word reads <= 80 */
}

static int status_abi_ok(void)
{
    unsigned k;
    abi_last = 0;
    abi_last_s = NULL;
    if (usbshim_usb_status_abi(errstr_seen))
        return 1;
    info.abi_bad = (int8_t) abi_last;
    info.abi_unreadable = !ram_ok(abi_last_s, 80, 1);
    for (k = 0; !info.abi_unreadable && k + 1 < sizeof info.abi_got && abi_last_s[k]; k++)
        info.abi_got[k] = (char) (abi_last_s[k] >= 0x20 && abi_last_s[k] < 0x7F ? abi_last_s[k] : '?');
    info.abi_got[k] = 0;
    return 0;
}

static int os_init(unsigned flags)
{
    unsigned i;
    (void) flags;
    status_text = NULL;
    if (zombie_mem) {               /* the last shutdown couldn't wait for a callback */
        if (pending()) {
            status_text = "USB is still busy: try again";
            return USBPAD_EBUSY;
        }
        if (info.close_fail || info.abort_err || zombie_keep)
            kept_mem[kept_n++ % KEPT_MAX] = zombie_mem;
        else
            free(zombie_mem);
        zombie_mem = NULL;
        zombie_keep = 0;
        mem = NULL;
    }
    memset(ports, 0, sizeof ports);
    memset((void *) pw_seen, 0, sizeof pw_seen);   /* (a new registration: the last one's handles are stale) */
    pw_next = 0;
    {
        int8_t awake = info.awake;      /* (usbpad_os_awake() may come first) */
        memset(&info, 0, sizeof info);
        info.awake = awake;
    }
    info.reg_result = INT32_MIN;
    info.abi_bad = -1;
    info.cal_status = -1;
    info.out_sync_status = info.out_cb_status = -1;
    info.last_abort = info.last_free = info.last_close = -1;
    for (i = 0; i < USBPAD_MAX_PORTS; i++) {
        port_reports[i] = port_in_errors[i] = port_out_errors[i] = 0;
        xports[i].ctx = &ports[i];
        xports[i].control = os_xp_control;
        xports[i].intr_out = os_xp_intr_out;
        xports[i].set_report = os_xp_set_report;
    }
    shim = NULL;
    cb_in = cb_out = cb_probe = NULL;
    probe_xfer = NULL;
    probe_flight = probe_done = probe_in_cb = 0;
    hubprobe_dev = NULL;
    up = closing = 0;
    cb_retired = 0;
    busy = 0;
    activity = 0;
    ctl_conv = USBPAD_OS_CTL_UNKNOWN;
    probe_dev = NULL;
    polls = reg_poll = 0;
    busy_left = 0;
    offered = hint_done = 0;
#ifdef USBPAD_HOST_TEST
    if (!HAVE_SHIM() || !usbpad_os_fake_has) {
        status_text = "No USB host stack here";   /* host build without tests/os_fake */
        return USBPAD_ENOTSUP;
    }
#endif
    if (!resolve()) {
        status_text = "This OS lacks USB driver calls";
        return USBPAD_ENOTSUP;
    }
    if (!status_abi_ok()) {
        status_text = "This OS uses an unknown USB status ABI";
        return USBPAD_ENOTSUP;
    }
    mem_raw = malloc(sizeof(struct os_mem) * MEM_SLOTS + 31);
    if (!mem_raw) {
        status_text = "Not enough memory for USB pads";
        return USBPAD_ENOMEM;
    }
    mem = (struct os_mem *) (((uintptr_t) mem_raw + 31) & ~(uintptr_t) 31);
    memset(mem, 0, sizeof(struct os_mem) * MEM_SLOTS);
    /* Registered at once, link cable or not (match-fix): a driver
     * registered later is never offered a device already plugged in, and
     * gpSP's link says "cable" from Link being picked until it gives up
     * (36 s in the SEAM1 log). A calculator offered meanwhile is refused by
     * its identity (TI vendor), not by the cable flag. */
    cable_busy = (uint8_t) cable_present();
    if (do_register() != 0) {
        free(mem_raw);
        mem_raw = NULL;
        mem = NULL;
        return USBPAD_ENOMEM;
    }
    return 0;
}

/* A USB callback may still be inside our code. */
static int pending(void)
{
    unsigned i;
    if (busy)
        return 1;
    for (i = 0; i < USBPAD_MAX_PORTS; i++)
        if (ports[i].st == P_ATTACHING)
            return 1;
    for (i = 0; mem && i < MEM_SLOTS; i++)
        if (mem[i].in_cb || mem[i].out_cb)
            return 1;
    if (!cb_retired && (probe_flight || probe_in_cb))
        return 1;                   /* (2026-11-18) the hub probe's end is still to come (at
                                       most its 1 s limit; once retired it reaches the stub,
                                       its block left to the OS: one block) */
    return 0;
}

int usbpad_os_idle_info(uint16_t vid, uint16_t pid, const char **name, const char **wait)
{
    const struct usbpad_idle *d = usbpad_idle_lookup(vid, pid);
    if (name)
        *name = d ? d->name : NULL;
    if (wait)
        *wait = d ? d->wait : NULL;
    return d != NULL;
}

int usbpad_os_shutdown_pending(void)
{
    return closing && pending();
}

static void close_all(void)
{
    unsigned i;
    for (i = 0; i < USBPAD_MAX_PORTS; i++)
        if (ports[i].st == P_OPEN || ports[i].st == P_QUIET)
            close_port(&ports[i], 0);
}

/* Shutdown. Order (usbshim.h): close every pipe, then retire. MAIN can
 * preempt the USB task anywhere (it runs at a higher priority), e.g. an
 * attach waiting in usbd_do_request; that attach sees `closing` when it
 * resumes and backs out, but only if it gets the CPU before the program
 * exits: with the sleep_tick hook, shutdown sleeps (up to ~0.5 s for short
 * callbacks, ~7 s for an attach) until no callback is inside our code.
 * Without it, or if that time runs out, the
 * OS-visible buffers are kept rather than freed (info.leaked; the next init
 * frees them once no callback is inside, and returns USBPAD_EBUSY until
 * then), a straggling start()'s control()/intr_out() calls fail with
 * USBPAD_EIO (core has reset the port under it), and a callback that
 * resumes after the program exits would run freed code. The caller must
 * check usbpad_os_shutdown_pending(), keep the image resident while true,
 * and give the OS a final drain once it clears. A start() blocked in
 * the OS longer than the wait (control() has no bound of its own: the OS's
 * default timeout, UNVERIFIED on TI, NetBSD's is 5 s) ends up the same way.
 * pending() can't see a callback preempted in the few instructions between
 * the shim's trampoline and its first store (busy/in_cb/out_cb), or after
 * its last one: so after the retire, shutdown always sleeps
 * USBPAD_OS_DRAIN_TICKS more (with sleep_tick), whatever pending() says.
 * An attach blocked in usbd_do_request is the one wait that is long: with
 * sleep_tick, shutdown waits for it up to USBPAD_OS_ATTACH_TICKS (above
 * any control time-out we know of), telling the program through
 * usbpad_set_wait_hook() once it passes SHUTDOWN_TICKS; control requests
 * made after `closing` return USBPAD_EIO at once, so one time-out is the
 * most it waits. If a usbd_close_pipe did not say success the buffers are
 * not freed at all (info.leaked 2).
 * Residual race, not handled: a detach that runs while shutdown is inside
 * usbd_abort_pipe for the same device (if the OS sleeps there) loses
 * close_tok and returns at once; the OS then frees the device under the
 * pending close. */
#define SHUTDOWN_TICKS 50

/* A callback that may be blocked in the OS: an attach (its control
 * requests wait the OS's own time-out). Anything else pending() sees is
 * ours, running, and out within a few instructions. */
static int attach_in_os(void)
{
    unsigned i;
    if (busy)
        return 1;
    for (i = 0; i < USBPAD_MAX_PORTS; i++)
        if (ports[i].st == P_ATTACHING)
            return 1;
    return 0;
}

static void os_shutdown(void)
{
    void (*sleep_tick)(void) = usbpad_prog_hooks.sleep_tick;
    unsigned tries;
    int registered = shim != NULL;  /* never registered: no callback */
    int announced = 0;
    if (!mem)
        return;
    closing = 1;
    usbpad_barrier();
    for (tries = 0;; tries++) {
        /* An attach blocked in a control request: it returns into this
         * program's code (freed once we exit), so wait it out, up to the
         * bound above any control time-out; the other callbacks 0.5 s.
         * R11w: a kept block's late callback is waited for as long, then
         * left to the retired stub (its buffers never freed); the caller's
         * bound (config.shutdown_ticks) caps every wait. */
        unsigned limit = attach_in_os() ? USBPAD_OS_ATTACH_TICKS : SHUTDOWN_TICKS;
        if (config.shutdown_ticks && limit > config.shutdown_ticks)
            limit = config.shutdown_ticks;
        if (!attach_in_os())
            close_all();
        retire_kept(0);
        probe_collect();
        if ((!pending() && !kept_waiting()) || !sleep_tick || tries >= limit)
            break;
        if (tries >= SHUTDOWN_TICKS && !announced) {
            announced = 1;
            if (usbpad_prog_hooks.waiting)
                usbpad_prog_hooks.waiting();
        }
        sleep_tick();
    }
    info.shutdown_ticks = (uint16_t) (tries > 0xFFFF ? 0xFFFF : tries);
    /* Every pipe we know of is closed by now (unless an attach stayed blocked
     * in the OS), and their abort/close completions have run into
     * os_cb_in/os_cb_out: only now do the trampolines go to the stubs. */
    retire_kept(0);
    if (shim)
        usbshim_retire(shim);       /* the block is leaked on purpose (usbshim.h) */
    cb_retired = 1;
    up = 0;
    if (!attach_in_os())
        close_all();                /* anything that got in before the retire (its
                                       completions now land in the stub: harmless) */
    for (tries = 0; !pending() && registered && sleep_tick && tries < USBPAD_OS_DRAIN_TICKS; tries++)
        sleep_tick();               /* a task preempted just past a trampoline,
                                       or in an epilogue: unseen by pending() */
    if (pending()) {
        info.leaked = 1;            /* freed by the next init once it's safe; */
        zombie_mem = mem_raw;       /* mem stays: a callback that resumes late */
        zombie_keep = (uint8_t) kept_waiting();
    } else if (info.close_fail || info.abort_err || kept_waiting()) { /* still finds its buffers */
        kept_mem[kept_n++ % KEPT_MAX] = mem_raw;
        info.leaked = 2;            /* a close that didn't say success: the pipe may live on and
                                       the OS keep writing these buffers: never freed (the next
                                       init allocates its own) */
    } else {
        free(mem_raw);
        info.leaked = 0;
        mem = NULL;
    }
    mem_raw = NULL;
    shim = NULL;
    /* cb_in/cb_out stay: they point into the retired block, never freed,
     * where they now reach the stub. A USB task preempted between its
     * `closing` check and handing one to the OS (attach_body, intr_out)
     * may resume after this; NULL there would be a jump to 0 on its
     * abort's CANCELLED completion. */
    /* closing stays 1 until the next init: a callback that resumes late
     * backs out instead of opening pipes on a stopped backend. */
}

/* MAIN, per poll, for an open port: an OUT that never completes, an IN pipe
 * that went silent after an error. Neither calls the OS: aborting a pipe
 * from the main task with the program's interrupts masked is not known to
 * be safe (shutdown does it with them on), and both have a visible,
 * reversible outcome instead: the class's OUT calls fail (it fails the pad
 * or stops sending), or the port is failed (usbpad_port_fail). Either way
 * the event is USBPAD_EV_FAILED (usbpad_port_stalled), not UNSUPPORTED.
 * Replugging the pad starts over. */
/* The OUT half, for OPEN and QUIET ports alike (review F4, 2026-11-15): a
 * quiet pad's OUT that never completes would otherwise ask for OS time every
 * poll until unplug. out_failed only stops the asking (a quiet port sends
 * nothing more anyway); the transfer itself stays the OS's until detach or
 * shutdown aborts it. The core is told only about a live port. */
static int watch_out(struct os_port *p)
{
    if (!(p->out_busy && !p->out_failed && polls - p->out_stamp > USBPAD_OS_OUT_POLLS))
        return 0;
    p->out_failed = 1;              /* intr_out says USBPAD_EIO from now on */
    info.out_stuck++;
    tr(p, 0, USBPAD_STEP_OUT_STUCK, p->out_ep, USBPAD_ETIMEDOUT, USBPAD_OS_OUT_POLLS);
    return 1;
}

static void watch_port(struct os_port *p)
{
    if (watch_out(p))
        usbpad_port_stalled(p->id); /* if the class fails the pad for it: FAILED */
    /* An error and no report since it (a pad that is merely idle sends
     * none, so the error is what makes the silence mean something). */
    if (p->err_flag && port_reports[p->id] == p->err_rep) {
        if (!p->stale && ++p->silent > USBPAD_OS_STALE_POLLS) {
            p->stale = 1;
            info.in_stale++;
            tr(p, 0, USBPAD_STEP_IN_STALE, p->in_ep, USBPAD_EIO, p->in_bad_last);
            usbpad_port_fail(p->id, USBPAD_EIO);
        }
    } else {
        p->silent = 0;
    }
}

/* MAIN, every poll: what the completion callbacks counted since the last
 * poll, as trace records (task 'C'): every failed OUT / IN completion (the
 * latest status, how many), and the first OK_TRACED good OUT completions of
 * each attach (enough to show OUT works; then only the counters). */
#define OK_TRACED 8
static void note_completions(struct os_port *p)
{
    uint32_t g = p->gen, ok, bad, in;
    usbpad_barrier();
    ok = p->out_ok_n;
    bad = p->out_bad_n;
    in = p->in_bad_n;
    usbpad_barrier();
    if (g != p->seen_gen) {
        p->seen_gen = g;            /* a new attach: its counters start at 0 */
        p->seen_ok = p->seen_bad = p->seen_in = 0;
        p->seen_in_ok = p->seen_cb_ok = p->seen_cb_bad = 0;
    }
    /* R11w: the IN completions (the reports flow: OUTs wait for the next
     * one) and the OUTs sent from inside them (OUT_CB, task 'C') */
    {
        uint32_t iok = p->in_ok_n, cok = p->cb_ok_n, cbad = p->cb_bad_n;
        if (iok != p->seen_in_ok) {
            if (iok > p->seen_in_ok)
                info.in_ok += iok - p->seen_in_ok;
            p->seen_in_ok = iok;
            p->in_seen_poll = polls ? polls : 1;
        }
        if (cok >= p->seen_cb_ok && cbad >= p->seen_cb_bad &&
            (cok != p->seen_cb_ok || cbad != p->seen_cb_bad)) {
            info.out_ok_cb += cok - p->seen_cb_ok;
            info.out_err_cb += cbad - p->seen_cb_bad;
            info.out_sent += cok - p->seen_cb_ok;
            tr_ids(0, p->vid, p->pid, p->id, USBPAD_STEP_OUT_CB, p->out_ep, p->cb_last,
                   (cok - p->seen_cb_ok) + (cbad - p->seen_cb_bad), 'C');
        }
        p->seen_cb_ok = cok;
        p->seen_cb_bad = cbad;
    }
    if (ok < p->seen_ok || bad < p->seen_bad || in < p->seen_in) {
        p->seen_ok = ok;            /* reset by an attach whose gen we haven't seen yet */
        p->seen_bad = bad;
        p->seen_in = in;
        return;
    }
    if (bad != p->seen_bad)
        tr_ids(0, p->vid, p->pid, p->id, USBPAD_STEP_OUT_DONE, p->out_ep, p->out_bad_last,
               bad - p->seen_bad, 'C');
    if (ok != p->seen_ok && p->seen_ok < OK_TRACED)
        tr_ids(0, p->vid, p->pid, p->id, USBPAD_STEP_OUT_DONE, p->out_ep, 0, ok - p->seen_ok, 'C');
    if (in != p->seen_in)
        tr_ids(0, p->vid, p->pid, p->id, USBPAD_STEP_IN_ERR, p->in_ep, p->in_bad_last,
               in - p->seen_in, 'C');
    p->seen_ok = ok;
    p->seen_bad = bad;
    p->seen_in = in;
}

static int os_poll(void)
{
    unsigned i;
    int want = 0, live = 0, probe;

    polls++;
    cable_busy = (uint8_t) cable_present();
    if (!shim)                      /* not initialised (init registers or fails) */
        return 0;
    if (cable_busy && !busy) {      /* the link has the port and its OS time, */
        for (i = 0; i < USBPAD_MAX_PORTS; i++)  /* unless a pad got in anyway */
            if (ports[i].st == P_OPEN || ports[i].st == P_ATTACHING || ports[i].st == P_QUIET)
                break;
        /* ...or a device offered at device level waits to be judged (it is
         * not a calculator: device_probe() skips TI). Without this, a pad
         * refused while Link looks (SEAM1: 36 s) had no notice until the
         * flag dropped (match-fix review F4). */
        if (i == USBPAD_MAX_PORTS && !(probe_dev && probe_judge && !probe_saw_iface && !probe_told)) {
            activity = 0;
            busy_left = 0;
            return 0;
        }
    }
    /* A device-level probe that no interface probe followed (see "Power
     * refusal"): the OS needs time to get that far, then it's judged. */
    if (probe_dev && probe_judge && !probe_saw_iface && !probe_told) {
        /* The port says nothing is on it any more (the device was pulled
         * before its interface probe: our detach never runs for it):
         * nothing to tell, no OS time to ask for. */
        if (!busy && usbpad_prog_hooks.port_probe && usbpad_prog_hooks.port_probe() == 0)
            probe_told = 1;
    }
    if (probe_dev && probe_judge && !probe_saw_iface && !probe_told) {
        want = 1;
        if (!busy && polls - probe_stamp >= USBPAD_OS_POWER_POLLS) {
            const struct usbpad_known *k = usbpad_known_lookup(probe_vid, probe_pid);
            probe_told = 1;
            take_judge(probe_dev, probe_vid, probe_pid, 0);
            usbpad_notice(USBPAD_EV_NEEDS_POWER, k ? k->kind : USBPAD_KIND_NONE,
                          probe_vid, probe_pid);
        }
    }
    if (activity) {
        activity = 0;
        offered = 1;
        busy_left = USBPAD_OS_BUSY_POLLS;
    }
    if (busy_left) {                /* enumeration / attach under way: it needs OS time */
        busy_left--;
        want = 1;
    }
    for (i = 0; i < USBPAD_MAX_PORTS; i++) {
        live |= ports[i].st == P_OPEN || ports[i].st == P_QUIET;
        want |= (ports[i].out_busy && !ports[i].out_failed) || ports[i].st == P_ATTACHING;
        note_completions(&ports[i]);
        /* R11w: an OUT handed to the IN completion that no IN completion
         * took in USBPAD_OS_OUT_DEFER_POLLS (the pad went quiet): sent from
         * here after all (the fallback; OUT record, task M). */
        if (ports[i].st == P_OPEN && ports[i].out_pend && ports[i].m &&
            polls - ports[i].pend_poll >= USBPAD_OS_OUT_DEFER_POLLS && cb_out &&
            xchg8(&ports[i].out_pend, 0)) {
            info.out_fallback++;
            (void) submit_out(&ports[i], ports[i].m, 0, ports[i].pend_len, cb_out);
        }
        if (ports[i].st == P_OPEN)
            watch_port(&ports[i]);
        else if (ports[i].st == P_QUIET)
            (void) watch_out(&ports[i]);
    }
    if (busy)
        want = 1;
    if (live) {
        /* Detach runs in the OS USB task, like attach: without this a pad
         * pulled out mid-game would keep its last buttons held, and a
         * second pad (hub) would never attach, while the program never
         * sleeps (gpSP with os_time=0). */
        if (config.want_live || polls % USBPAD_OS_LIVE_EVERY == 0)
            want = 1;
    } else {
        probe = usbpad_prog_hooks.port_probe ? usbpad_prog_hooks.port_probe() : -1;
        if (probe != 0 && polls % USBPAD_OS_IDLE_EVERY == 0)
            want = 1;
        /* A pad plugged before we registered, or still held by an earlier
         * run's retired driver, is never offered (usbshim.h). MAIN posts
         * here although usbpad_notice() is the USB side's: only while no
         * callback is in progress, and the USB task (lower priority) can't
         * start one while MAIN runs, so there is still one producer. */
        if (config.replug_hint && !hint_done && polls - reg_poll >= USBPAD_OS_REPLUG_POLLS &&
            !busy) {
            hint_done = 1;
            /* Only when the port surely has something on it (1), or the
             * program gave no probe at all. A probe that can't tell (-1:
             * a CX whose controller is clock-gated, the host end of a
             * link cable) would raise a bogus hint at every launch
             * (gpSP's review, 2026-11-08). */
            if (!offered && (probe == 1 || !usbpad_prog_hooks.port_probe))
                usbpad_notice(USBPAD_EV_REPLUG_NEEDED, USBPAD_KIND_NONE, 0, 0);
        }
    }
    return want ? USBPAD_WANT_OS : 0;
}

static const char *os_status(void)
{
    if (status_text)
        return status_text;
    if (info.abort_err || info.close_fail)
        return "USB cleanup failed: restart this program";
    if (cable_busy)
        return "Link cable in use";
    return NULL;
}

/* usbpad_diag(): usbpad_os_info() as text (MAIN; snprintf is fine here).
 * Cut-off is the contract (snprintf's), so the truncation warning is off. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
static int os_diag(char *buf, unsigned size)
{
    static const char *const conv[3] = { "unknown", "raw", "desc" };
    static const char *const steps[7] = { "none", "fill", "claim", "cal", "start", "open_in",
                                          "live" };
    static const char *const why[7] = { "", "stopping", "TI device", "descriptors unreadable",
                                        "no attach arguments", "bad handle", "no identity" };
    const struct usbpad_os_info *f = usbpad_os_info();
    unsigned i, n = 0;
    char dummy[1], reg[16];
    int r;

    if (!buf || !size) {
        buf = dummy;                /* still count the length */
        size = 1;
    }
#define PUT(...)                                                             \
    do {                                                                     \
        r = snprintf(buf + (n < size ? n : size - 1), n < size ? size - n : 1, \
                     __VA_ARGS__);                                           \
        if (r > 0)                                                           \
            n += (unsigned) r;                                               \
    } while (0)
    if (f->reg_result == INT32_MIN)
        strcpy(reg, "?");
    else
        snprintf(reg, sizeof reg, "%ld", (long) f->reg_result);
    PUT("backend=os registered=%u missing=%u ctl=%s out=%u synth_cfg=%u leaked=%u reg=%s cb=%u\n",
        f->registered, f->missing, conv[f->ctl_conv < 3 ? f->ctl_conv : 0], f->have_out,
        f->synth_cfg, f->leaked, reg, (unsigned) f->callbacks);
    if (f->abi_bad >= 0) {          /* only when init refused the OS's status table */
        PUT("status_abi: usbd_errstr(%d) ", (int) f->abi_bad);
        if (f->abi_unreadable)
            PUT("unreadable (NULL or outside RAM)");
        else
            PUT("'%s'", f->abi_got);
        PUT(" differs from CX II OS 6.4.0.74's table: no pads on this OS until it is captured\n");
    }
    PUT("matches=%lu attaches=%lu detaches=%lu reports=%lu in_err=%lu out_sent=%lu "
        "out_err=%lu last_err=%ld\n",
        (unsigned long) f->matches, (unsigned long) f->attaches, (unsigned long) f->detaches,
        (unsigned long) f->reports, (unsigned long) f->in_errors, (unsigned long) f->out_sent,
        (unsigned long) f->out_errors, (long) f->last_error);
    PUT("attach: step=%s err=%ld ifc=%04x:%04x in=%02x/%u out=%02x hid=%u cal=%ld "
        "raw=%02x%02x%02x%02x far=%02x%02x%02x%02x\n",
        f->attach_step < 7 ? steps[f->attach_step] : "?", (long) f->attach_err,
        (unsigned) f->ifc_vid, (unsigned) f->ifc_pid, (unsigned) f->ifc_in,
        (unsigned) f->ifc_maxpkt, (unsigned) f->ifc_out, (unsigned) f->ifc_hidlen,
        (long) f->cal_status, (unsigned) f->cal_raw[0], (unsigned) f->cal_raw[1],
        (unsigned) f->cal_raw[2], (unsigned) f->cal_raw[3], (unsigned) f->cal_far[0],
        (unsigned) f->cal_far[1], (unsigned) f->cal_far[2], (unsigned) f->cal_far[3]);
    PUT("close: abort=%ld close=%ld fail=%u out_stuck=%lu in_stale=%lu in_status=%u "
        "shut_ticks=%u\n",
        (long) f->abort_err, (long) f->close_err, (unsigned) f->close_fail,
        (unsigned long) f->out_stuck, (unsigned long) f->in_stale, (unsigned) f->last_in_status,
        (unsigned) f->shutdown_ticks);
    if (f->out_ok_start || f->out_err_start || f->out_ok_main || f->out_err_main)
        PUT("out: start ok=%lu refused=%lu, main ok=%lu refused=%lu, done=%lu, refusal=%ld "
            "completion=%ld\n",
            (unsigned long) f->out_ok_start, (unsigned long) f->out_err_start,
            (unsigned long) f->out_ok_main, (unsigned long) f->out_err_main,
            (unsigned long) f->out_done, (long) f->out_sync_status, (long) f->out_cb_status);
    /* R11w (API 7): which task sent the OUTs, what each detach found */
    if (f->out_deferred || f->out_ok_cb || f->out_err_cb || f->detaches || f->aborts)
        PUT("r11w: out in_cb ok=%lu refused=%lu deferred=%lu fallback=%lu dropped=%lu; detaches out_live=%lu "
            "late=%lu; kept=%lu retired=%lu now=%lu; abort/free/close %lu/%lu/%lu last %ld/%ld/%ld; in_ok=%lu\n",
            (unsigned long) f->out_ok_cb, (unsigned long) f->out_err_cb, (unsigned long) f->out_deferred,
            (unsigned long) f->out_fallback, (unsigned long) f->out_waiting_dropped,
            (unsigned long) f->detach_out_live, (unsigned long) f->detach_late,
            (unsigned long) f->kept_at_detach, (unsigned long) f->retired_late, (unsigned long) f->kept_now,
            (unsigned long) f->aborts, (unsigned long) f->frees, (unsigned long) f->closes,
            (long) f->last_abort, (long) f->last_free, (long) f->last_close, (unsigned long) f->in_ok);
    PUT("quiet attaches=%lu last=%s/%ld kept_unclaimed=%lu set_report ok=%lu err=%lu\n",
        (unsigned long) f->quiet_attaches, usbpad_step_name(f->quiet_step), (long) f->quiet_err,
        (unsigned long) f->kept_unclaimed, (unsigned long) f->set_report_ok,
        (unsigned long) f->set_report_err);
    if (f->open_timeouts)               /* 2026-11-21: TI's 5 s open, tried again */
        PUT("pipe opens timed out=%lu, opened at the second try=%lu\n", (unsigned long) f->open_timeouts,
            (unsigned long) f->open_retried_ok);
    if (f->open_nohalt || f->nohalt)    /* 2026-12-02: usbshim_halt.h */
        PUT("pipe opens without TI's halt request=%lu (%s)\n", (unsigned long) f->open_nohalt,
            f->nohalt < 0 ? "not the OS whose code is known: the OS's open" : "the OS's code changed for each open");
    if (f->not_pads || f->kept_odd)     /* 2026-11-15: kept, never refused */
        PUT("not a controller: %lu kept quiet, latest %04x:%04x if%u %02x/%02x/%02x; kept_odd=%lu\n",
            (unsigned long) f->not_pads, (unsigned) f->not_pad_vid, (unsigned) f->not_pad_pid,
            (unsigned) f->not_pad_if, (unsigned) f->not_pad_cls, (unsigned) f->not_pad_sub,
            (unsigned) f->not_pad_proto, (unsigned long) f->kept_odd);
    {
        char cl[600];
        if (usbpad_class_diag(cl, sizeof cl) > 0)
            PUT("%s", cl);
    }
    {
        /* The newest bring-up records (usbpad_trace_next has them all), so a
         * program that only logs this text gets them too. */
        char tl[8 * 100];
        struct usbpad_text t;
        usbpad_text_init(&t, tl, sizeof tl);
        usbpad_trace_diag(&t, 8);
        if (t.len)
            PUT("%s", tl);
    }
    if (f->first_len) {
        PUT("first_report=%u:", (unsigned) f->first_len);
        for (i = 0; i < sizeof f->first_report && i < f->first_len; i++)
            PUT("%02x", (unsigned) f->first_report[i]);
        PUT("\n");
    }
    for (i = 0; i < USBPAD_OS_MATCH_RING && i < f->match_n; i++) {
        const struct usbpad_os_match *m =
            &f->match[(f->match_n - 1 - i) % USBPAD_OS_MATCH_RING];
        int sc = m->score;
        PUT("match[%lu]: %04x:%04x %s if%u %02x/%02x/%02x -> %d",
            (unsigned long) (f->match_n - 1 - i), (unsigned) m->vid, (unsigned) m->pid,
            m->iface ? "iface" : "device", (unsigned) m->ifaceno, (unsigned) m->cls,
            (unsigned) m->sub, (unsigned) m->proto, sc);
        if (sc < 0 && sc >= USBPAD_OS_NO_ID)
            PUT(" (%s)", why[-sc]);
        if (m->score != USBPAD_OS_NO_STOPPING && m->score != USBPAD_OS_NO_ARGS &&
            !(m->flags & USBPAD_OS_MF_DESC))
            PUT(" id=args");        /* no device descriptor: the arguments' words */
        if (m->flags & USBPAD_OS_MF_DIFF)
            PUT(" args=%04x:%04x", (unsigned) m->uaa_vid, (unsigned) m->uaa_pid);
        if (m->flags & USBPAD_OS_MF_CABLE)
            PUT(" cable");
        PUT("\n");
    }
    if (f->witness.taken) {
        const struct usbpad_os_witness *w = &f->witness;
        PUT("offer[first]: %s self=%08lx args=%08lx dd=", w->iface ? "iface" : "device",
            (unsigned long) w->self, (unsigned long) w->args);
        if (w->dd_off == INT32_MIN)
            PUT("none");
        else
            PUT("dev%+ld", (long) w->dd_off);
        PUT(" words:");
        for (i = 0; i < 12; i++)
            PUT(" %08lx", (unsigned long) w->w[i]);
        PUT("\n");
    }
    if (f->dump.n) {
        static const char *const blk[4] = { "self", "args", "dev", "iface" };
        const struct usbpad_os_dump *d = &f->dump;
        unsigned b, k;
        PUT("dump: %lu taken, latest %s\n", (unsigned long) d->n,
            d->why < 0 && d->why >= USBPAD_OS_NO_ID ? why[-d->why] : "?");
        for (b = 0; b < 4; b++) {
            PUT("dump %s@%08lx:", blk[b], (unsigned long) d->at[b]);
            if (!(d->read & (1u << b)))
                PUT(" %s", d->at[b] ? "not read (outside RAM or misaligned)" : "NULL");
            else
                for (k = 0; k < USBPAD_OS_DUMP_WORDS; k++)
                    PUT(" %08lx", (unsigned long) d->w[b][k]);
            PUT("\n");
        }
    }
    if (f->judge.n) {
        static const char *const verdict[4] = {
            "device unread", "an OS driver owns it (claimed? guess)",
            "unconfigured, no driver bound (power refused? guess)", "neither shape"
        };
        const struct usbpad_os_judge *j = &f->judge;
        PUT("judge: %lu, latest %04x:%04x device level only (%s) dev@%08lx", (unsigned long) j->n,
            (unsigned) j->vid, (unsigned) j->pid, j->second ? "second offer" : "time-out",
            (unsigned long) j->dev);
        if (j->read & 1) {
            PUT(" cfg=%u state=%u owner=%08lx", (unsigned) j->cfg, (unsigned) j->state,
                (unsigned long) j->owner);
            if (j->read & 2)
                PUT(" drv=%08lx", (unsigned long) j->drv);
            else
                PUT(" drv=%s", j->owner ? "not read" : "-");
        }
        PUT(" -> %s\n", verdict[j->verdict < 4 ? j->verdict : 0]);
    }
    PUT("addresses:\n");
    for (i = 0; i < F_COUNT; i++)
        PUT("%s%s=%08lx%s", i % 3 ? " " : "", fn_names[i], (unsigned long) f->addr[i],
            i % 3 == 2 || i + 1 == F_COUNT ? "\n" : "");
#undef PUT
    return (int) n;
}
#pragma GCC diagnostic pop

const struct usbpad_backend usbpad_backend_os = {
    "os", USBPAD_FORCE_OS, os_init, os_shutdown, os_poll, os_status, os_diag,
};
