/* Backend A (the TI-Nspire OS's own USB host stack, through nspire-usbshim):
 * the extras a program or tool may use beyond struct usbpad_backend.
 * Everything here is MAIN-task only. See backend_os.c for how it works and
 * which parts are UNVERIFIED on hardware. */
#ifndef USBPAD_BACKEND_OS_H
#define USBPAD_BACKEND_OS_H

#include <stdint.h>
#include "usbpad_internal.h"

/* Policy, set by the program's glue (gpSP: nspire_input.c) at any time;
 * usbpad_os_get_config() gives the current values to edit. The program's
 * OS-time and port-peek helpers come from usbpad_set_hooks() (usbpad.h):
 * sleep_tick lets shutdown wait for a callback half-way through (see
 * backend_os.c, "Shutdown"), port_probe gates the idle OS-time requests
 * and the replug hint. */
struct usbpad_os_config {
    /* 1: USBPAD_WANT_OS on every poll while a pad is attached, for when
     * reports only arrive while the main task sleeps (gate G2). Default 0:
     * then only once in USBPAD_OS_LIVE_EVERY polls. */
    uint8_t want_live;
    /* 1 (default): post USBPAD_EV_REPLUG_NEEDED once if, REPLUG_POLLS polls
     * after registering, the OS has offered us nothing and port_probe says
     * 1 (or there is none: then it is a plain hint). 0: never. */
    uint8_t replug_hint;
    /* Appended 2026-11-15 (R11w, API level 7). The most OS ticks
     * usbpad_shutdown() waits for callbacks and kept transfers in all,
     * USBPAD_OS_ATTACH_TICKS (an attach blocked in the OS) included: 0 = the
     * defaults (50, 700). gpSP sets ~1.5 s: past it the caller sees
     * usbpad_os_shutdown_pending() and decides (gpSP restarts the
     * calculator rather than unload code the OS may still call). */
    uint16_t shutdown_ticks;
    /* 0 (default): while a pad's IN reports flow (an IN completion within
     * USBPAD_OS_IN_FLOW_POLLS), an OUT from the main task (tick()) is not
     * handed to usbd_transfer there but kept, and sent from inside the next
     * IN completion, in the OS's USB task; from the main task only after
     * USBPAD_OS_OUT_DEFER_POLLS with no IN completion (R11w: reading B,
     * usbd_transfer from the main task while the USB task works). 1: R11w's
     * way (every OUT from the task that asks), for comparison tests. */
    uint8_t out_from_main;
    /* Appended 2026-11-22: 1: a pad of the X-input class gets its interrupt
     * IN pipe before its OUT pipe (the OUT, for its LED command, opened right
     * after the IN, before the pad goes live). The CX's OS 4.5 (gpSP sets it
     * there): one X-input attach behind a hub had its OUT pipe's open time out
     * (5 s, TI's CLEAR_FEATURE(HALT)) and its IN transfer, opened after it,
     * never complete, while the Bluetooth dongle on the same hub, whose
     * interrupt IN is opened with no interrupt OUT before it, worked. Classes
     * whose start() needs the OUT (GIP's power-on) keep the order. */
    uint8_t in_first;
};
/* 2026-11-22: usbpad_os_config.in_first exists. */
#define USBPAD_OS_HAS_IN_FIRST 1
void usbpad_os_get_config(struct usbpad_os_config *cfg);
void usbpad_os_set_config(const struct usbpad_os_config *cfg);

/* usbpad_poll() cadence (polls, about 60 a second in gpSP). */
#define USBPAD_OS_REPLUG_POLLS 180  /* ~3 s: replug hint */
#define USBPAD_OS_IDLE_EVERY   30   /* ~0.5 s: WANT_OS while nothing is attached */
#define USBPAD_OS_LIVE_EVERY   30   /* ~0.5 s: WANT_OS while a pad is attached,
                                       so the OS USB task runs a detach (or a
                                       second pad's attach) even in a program
                                       that never sleeps otherwise */
#define USBPAD_OS_BUSY_POLLS   30   /* WANT_OS on every poll this long after
                                       any match/attach/detach activity */
#define USBPAD_OS_POWER_POLLS  90   /* ~1.5 s: a device probed at device level
                                       and never at interface level by then
                                       had its configuration refused */
/* OS ticks (sleep_tick calls) shutdown always sleeps after the retire (if
 * it had registered), on top of waiting for callbacks it can see: <= ~0.1 s
 * at exit. */
#define USBPAD_OS_DRAIN_TICKS  10
/* OS ticks shutdown waits for an attach that is blocked in the OS (a
 * control request to a pad that NAKs: NetBSD's default timeout is 5 s,
 * which under gpSP's one tick per sleep is a few hundred ticks; TI's is
 * unknown), instead of the 50 it waits for any other callback. */
#define USBPAD_OS_ATTACH_TICKS 700
/* A pad whose IN pipe reported an error and then sent nothing for this many
 * polls (about 1 s) is given up (usbpad_port_fail, USBPAD_EV_FAILED): its last buttons were
 * released at the first poll after the error. */
#define USBPAD_OS_STALE_POLLS  60
/* An interrupt OUT still in flight after this many polls (about 1.5 s; the
 * OS was asked for a 500 ms time-out, which it may not honour on an
 * interrupt transfer) is given up: intr_out then returns USBPAD_EIO and the
 * class fails the pad (USBPAD_EV_FAILED). Above every class's reply window. */
#define USBPAD_OS_OUT_POLLS    90
/* (R11w, API 7) Reports flow: an IN completion came within this many polls
 * (~0.33 s). An OUT asked for then waits for the next IN completion, at most
 * USBPAD_OS_OUT_DEFER_POLLS (~0.1 s), then goes from the main task. */
#define USBPAD_OS_IN_FLOW_POLLS   20
#define USBPAD_OS_OUT_DEFER_POLLS 6
/* (R11w) Per-port transfer memory: a port's pipes whose callback had not
 * come at its detach are kept (with their buffers) until it comes, so the
 * next pad takes another block: USBPAD_MAX_PORTS + this many. */
#define USBPAD_OS_SPARE_MEM    2

/* Ndless syscall numbers (SDK include/syscall-list.h) of the OS calls this
 * backend resolves to addresses. On the calculator backend_os.c checks them
 * against the SDK's e_* values at compile time. */
#define USBPAD_OS_NR_OPEN_PIPE        227
#define USBPAD_OS_NR_CLOSE_PIPE       228
#define USBPAD_OS_NR_TRANSFER         229
#define USBPAD_OS_NR_ALLOC_XFER       230
#define USBPAD_OS_NR_FREE_XFER        231
#define USBPAD_OS_NR_SETUP_XFER       232
#define USBPAD_OS_NR_GET_XFER_STATUS  234
#define USBPAD_OS_NR_IFACE2EP         235   /* usbd_interface2endpoint_descriptor */
#define USBPAD_OS_NR_ABORT_PIPE       236
#define USBPAD_OS_NR_IFACE2DEV        240   /* usbd_interface2device_handle */
#define USBPAD_OS_NR_OPEN_PIPE_INTR   244
#define USBPAD_OS_NR_DO_REQUEST       245
#define USBPAD_OS_NR_IFACE_DESC       248   /* usbd_get_interface_descriptor */
#define USBPAD_OS_NR_CONFIG_DESC      249   /* usbd_get_config_descriptor */
#define USBPAD_OS_NR_REGISTER         258   /* usb_register_driver (usbshim calls it) */
#define USBPAD_OS_NR_IVARS            260   /* device_get_ivars (the SDK comment
                                               swaps 259/260; the stubs don't) */
#define USBPAD_OS_NR_DEV_DESC         250   /* usbd_get_device_descriptor */
#define USBPAD_OS_NR_ERRSTR           254   /* TI status ABI verification, MAIN only */
#define USBPAD_OS_NFN 18
/* Name of resolved function i (0..USBPAD_OS_NFN-1), "usbd_open_pipe_intr"
 * etc.; NULL past the end. Same order as usbpad_os_info()->addr. */
const char *usbpad_os_fn_name(unsigned i);

/* The OS's attach argument as far as this backend reads it: the SDK's
 * struct usb_attach_arg (usbdi.h), first 8 words only. The OS passes 12
 * words and the SDK struct declares 11 (NDSM:285-286); NDSM's twelve-word
 * block also shows the later words don't follow the SDK's names.
 * Where it comes from (2026-11-11, match-fix): device_get_ivars(self) (OS
 * 6.4 CX II: 0x10476034, IDC "device_get_ivars") returns the word the OS
 * stores in the device_t before it calls match/attach: NDSM's re-probe sets
 * WORD(device_t + 20) to its own 12-word block {port 1, configno, ifaceno,
 * vendor, product, release (the device descriptor's bytes 8-13, i.e. the
 * usbd_device at +72..77), device, iface, 0/1, 0, hub's device_t, -1},
 * calls the OS's probe, then clears the word to 0. HIDn reads uaa->iface
 * (word 7) and calls usbd_get_interface_descriptor on it. So words 0-7 are
 * as below; the pointer itself is only good during the call. This backend
 * no longer trusts the vendor/product words: it reads the device
 * descriptor (usbd_get_device_descriptor) and checks every pointer first
 * (backend_os.c, read_offer). */
struct usbpad_os_uaa {
    int   port, configno, ifaceno, vendor, product, release;
    void *device;                   /* usbd_device_handle */
    void *iface;                    /* usbd_interface_handle; NULL = device-level probe */
};

/* TI's buffer descriptor: usbd_open_pipe_intr takes a pointer to this, not
 * to the data (HIDn ums.c:33,127-135; old Ndless usbdi stubs: "strangely
 * needed by TI's usbd_open_pipe_intr", fields buf, dummy1 = 0, dummy2 = 0). */
struct usbpad_os_buf {
    uint8_t *buf;
    int      zero1, zero2;
};

/* How usbd_do_request takes its data buffer, learnt before the first data
 * request (classes with fixed input layouts need no control probe). */
#define USBPAD_OS_CTL_UNKNOWN 0     /* not probed yet / probe inconclusive: control
                                       requests with a data stage fail (USBPAD_EIO) */
#define USBPAD_OS_CTL_RAW     1     /* a plain pointer (NetBSD) */
#define USBPAD_OS_CTL_DESC    2     /* a TI buffer descriptor {buf, 0, 0}, like
                                       usbd_open_pipe_intr's */

/* Attach progress (usbpad_os_info()->attach_step): the last step reached;
 * attach_err says why it stopped there. */
enum {
    USBPAD_OS_A_NONE = 0,           /* refused before anything (stopping, unidentified, TI) */
    USBPAD_OS_A_FILL,               /* descriptors read */
    USBPAD_OS_A_CLAIM,              /* a core port claimed */
    USBPAD_OS_A_CAL,                /* ctl form probed */
    USBPAD_OS_A_START,              /* class start() ran */
    USBPAD_OS_A_OPEN_IN,            /* IN pipe opened */
    USBPAD_OS_A_LIVE                /* pad is live */
};

/* One match() call the OS made (a ring of the latest, in the USB task). */
#define USBPAD_OS_MATCH_RING 8
/* Negative scores in the ring: why the offer was turned down before (or
 * instead of) asking the classes. Every one answers UMATCH_NONE (0).
 * Until match-fix (2026-11-11) -1 also covered "link cable in use" and "no
 * attach arguments", and such an entry showed 0000:0000 00/00/00: those
 * were the ring's blanks, not values read from the OS. */
#define USBPAD_OS_NO_STOPPING  (-1) /* driver not up, or shutting down */
#define USBPAD_OS_NO_TI        (-2) /* a TI device (vendor 0451): NavNet's */
#define USBPAD_OS_NO_DESC      (-3) /* interface/configuration descriptors unreadable */
#define USBPAD_OS_NO_ARGS      (-4) /* device_get_ivars gave NULL or a pointer
                                       outside RAM / misaligned (dump taken) */
#define USBPAD_OS_NO_HANDLE    (-5) /* the device or interface handle in the
                                       attach arguments is outside RAM or
                                       misaligned (dump taken) */
#define USBPAD_OS_NO_ID        (-6) /* vendor and product 0 in the device
                                       descriptor and the arguments (dump taken) */
#define USBPAD_OS_NO_IDLE      (-7) /* (2026-11-22) a receiver's idle identity
                                       (usbpad_os_idle_info): its controller not
                                       linked yet; it comes back as the pad */
/* usbpad_os_match.flags */
#define USBPAD_OS_MF_CABLE 0x01     /* the link had the cable (nspire_link_cable_present) */
#define USBPAD_OS_MF_DESC  0x02     /* vid:pid from the OS's device descriptor (else
                                       from the attach arguments' words 3-4) */
#define USBPAD_OS_MF_DIFF  0x04     /* the attach arguments said another vid:pid
                                       (uaa_vid:uaa_pid) */
struct usbpad_os_match {
    uint16_t vid, pid;
    uint8_t  iface;                 /* 1 = interface level, 0 = device level */
    uint8_t  ifaceno;               /* the interface's bInterfaceNumber; device
                                       level: the arguments' ifaceno word */
    uint8_t  cls, sub, proto;       /* the interface's; device level: the
                                       device descriptor's bDeviceClass etc. */
    int8_t   score;                 /* what we answered (USBPAD_MATCH_*), or a
                                       USBPAD_OS_NO_* reason */
    uint8_t  flags;                 /* USBPAD_OS_MF_* */
    uint16_t uaa_vid, uaa_pid;      /* the attach arguments' words 3-4 */
    uint8_t  port;                  /* 2026-11-16: the arguments' first word: the port of the
                                       hub the device is on (the root port's is 1). TI's
                                       disconnect and attach code tells its OTG core "the
                                       calculator's own port" by this number alone
                                       (10a05ce0-10a05cf0), so port 1 of any hub counts as it */
};

/* Raw words for the next hardware run (match-fix). The witness: the first
 * offer of the run whose arguments could be read, as words. The dump: the
 * latest offer turned down with NO_ARGS / NO_HANDLE / NO_ID, once per
 * device (self/device pair): 16 words at each of self (the device_t), the
 * attach arguments, the device handle and the interface handle, each read
 * only if it lies inside RAM and is word aligned. */
#define USBPAD_OS_DUMP_WORDS 16
struct usbpad_os_dump {
    uint32_t n;                     /* dumps taken (the latest is kept) */
    int8_t   why;                   /* USBPAD_OS_NO_* */
    uint8_t  read;                  /* bit i: block i was read */
    uint32_t at[4];                 /* self, args, device, interface: the pointers */
    uint32_t w[4][USBPAD_OS_DUMP_WORDS];
};
struct usbpad_os_witness {
    uint8_t  taken;
    uint8_t  iface;                 /* interface level */
    int32_t  dd_off;                /* device descriptor - device handle (NetBSD/NDSM:
                                       64), INT32_MIN = none */
    uint32_t self, args;
    uint32_t w[12];                 /* the attach arguments' 12 words */
};

/* A device offered at device level only (no interface offer followed), as
 * read when the driver judged it and posted USBPAD_EV_NEEDS_POWER (match-fix
 * review F2). Two causes fit that shape: TI's root port refused the
 * configuration's power (NetBSD's set_config failure), or one of the OS's
 * own drivers claimed the device at device level (it has bDeviceClass FF).
 * The usbd_device words below tell them apart if ND Screen Mirror's reading
 * of the structure is right (native_usb_ui.c: byte +9 the current
 * configuration, NDSM:185; WORD(+100) the device_t that owns it, whose
 * word 0 is non-zero when a driver is bound, NDSM:279-281; byte +108 == 2
 * once configured). UNVERIFIED on TI's OS: until a hardware log shows
 * these values for a known case, the verdict is a guess and so is the
 * notice. Each word is read only if it lies in RAM and is aligned. */
enum {
    USBPAD_OS_J_UNREAD = 0,         /* the device handle could not be read */
    USBPAD_OS_J_CLAIMED,            /* owner with a bound driver: an OS driver has it */
    USBPAD_OS_J_POWER,              /* configuration 0, no driver bound: power refused */
    USBPAD_OS_J_OTHER               /* neither shape */
};
struct usbpad_os_judge {
    uint32_t n;                     /* judgements made (the latest is kept) */
    uint16_t vid, pid;
    uint32_t dev;                   /* the device handle */
    uint32_t owner;                 /* WORD(dev + 100) */
    uint32_t drv;                   /* WORD(owner + 0) */
    uint8_t  cfg;                   /* BYTE(dev + 9) */
    uint8_t  state;                 /* BYTE(dev + 108) */
    uint8_t  read;                  /* bit 0: dev's bytes read, bit 1: owner's word */
    uint8_t  verdict;               /* USBPAD_OS_J_* */
    uint8_t  second;                /* 1: a second device-level offer (generic pass),
                                       0: the time-out (USBPAD_OS_POWER_POLLS) */
};
#define USBPAD_OS_DEV_CFG    9      /* byte offsets in TI's usbd_device (NDSM) */
#define USBPAD_OS_DEV_OWNER  100
#define USBPAD_OS_DEV_STATE  108

/* Diagnostics for usbpad-test / logs (H1, H2). Counters run from init.
 * usbpad_diag() (usbpad.h) prints the same as text. */
struct usbpad_os_info {
    uint8_t  registered;            /* driver is registered with the OS */
    uint8_t  ctl_conv;              /* USBPAD_OS_CTL_* */
    uint8_t  have_out;              /* the OS has every interrupt-OUT call */
    uint8_t  leaked;                /* last shutdown left its OS buffers allocated */
    uint16_t missing;               /* first required syscall the OS lacks, 0 = none */
    uint16_t synth_cfg;             /* interfaces whose config descriptor had
                                       to be rebuilt from the interface and
                                       endpoint descriptors */
    uint32_t addr[USBPAD_OS_NFN];   /* resolved OS addresses, 0 = absent */
    uint32_t matches, attaches, detaches;   /* callbacks entered */
    uint32_t reports, in_errors;    /* interrupt-IN completions */
    uint32_t out_sent, out_errors;  /* interrupt-OUT transfers */
    int32_t  last_error;            /* last usbd_status that wasn't success */
    /* Added later (append only). */
    int32_t  reg_result;            /* usb_register_driver's result as usbshim
                                       kept it (usbshim_os_result; not acted
                                       on), INT32_MIN = not registered */
    uint8_t  attach_step;           /* USBPAD_OS_A_*: last attach's furthest step */
    uint8_t  last_in_status;        /* last IN completion that wasn't success */
    uint16_t close_fail;            /* usbd_close_pipe calls that didn't say success */
    int32_t  attach_err;            /* why that attach stopped (0 = live) */
    int32_t  cal_status;            /* calibrate()'s usbd_status, -1 = not run */
    uint8_t  cal_raw[4], cal_far[4];/* its buffer's first bytes at +0 and +512 */
    uint8_t  ifc_in, ifc_out;       /* the last attached interface's endpoints */
    uint16_t ifc_maxpkt, ifc_hidlen, ifc_vid, ifc_pid;  /* hidlen 0xFFFF = unknown */
    int32_t  abort_err, close_err;  /* last non-success usbd_abort_pipe / close_pipe */
    uint32_t out_stuck;             /* OUTs given up (USBPAD_OS_OUT_POLLS) */
    uint32_t in_stale;              /* pads given up after IN errors and silence */
    uint16_t shutdown_ticks;        /* OS ticks the last shutdown waited */
    uint8_t  first_len;             /* the first report seen: its length (cut at 255), */
    uint8_t  first_report[16];      /* and its first bytes */
    uint32_t match_n;               /* match() calls in all; ring[n % RING] is the latest */
    struct usbpad_os_match match[USBPAD_OS_MATCH_RING];
    /* API level 3 */
    uint8_t  callbacks;             /* completion trampolines usbshim gave at
                                       registration: bit 0 IN, bit 1 OUT (3 =
                                       both; without IN no pad attaches,
                                       attach_err USBPAD_ENOMEM) */
    /* match-fix (2026-11-11) */
    struct usbpad_os_witness witness;
    struct usbpad_os_dump dump;
    /* match-fix review F2 (2026-11-11) */
    struct usbpad_os_judge judge;
    /* Interrupt OUT by caller. R10a's status 2 was originally miscounted
     * as an error because SDK/NetBSD enums differ from TI's. These count
     * queued/refused transfers using the captured TI ABI:
     * "start" = a class start() in the OS USB task (attach), "main" = a
     * tick() in the program's main task. */
    uint32_t out_ok_start, out_err_start;   /* usbd_transfer queued / refused */
    uint32_t out_ok_main, out_err_main;
    int32_t  out_sync_status;       /* usbd_transfer's last refusal (-1 = none) */
    int32_t  out_cb_status;         /* last OUT completion that wasn't success (-1 = none) */
    uint32_t out_done;              /* OUT completions with success */
    uint16_t out_vid, out_pid;      /* latest OUT error/completion, not latest attach */
    uint8_t out_ep;
    uint32_t quiet_attaches;        /* failed bring-up retained until unplug */
    /* API level 6 (2026-11-14) */
    uint8_t  quiet_step;            /* the latest quiet attach: USBPAD_STEP_* that failed */
    int32_t  quiet_err;             /* ... and its error (as attach_err) */
    uint32_t kept_unclaimed;        /* attaches kept with no driver port (all taken, or
                                       unreadable at attach): nothing open, nothing to close */
    uint32_t set_report_ok, set_report_err;   /* HID SET_REPORT output reports (start()) */
    /* 2026-11-15 (review F2, F3) */
    int8_t   abi_bad;               /* init's usbd_errstr check: -1 passed (or not run),
                                       else the first status index whose name differs
                                       from the CX II OS 6.4.0.74 capture */
    uint8_t  abi_unreadable;        /* ... its string pointer was NULL or outside RAM */
    char     abi_got[24];           /* ... the OS's name for it (cut), "" if unreadable */
    uint32_t out_aborted_live;      /* OUT pipes aborted with a transfer still in flight
                                       (detach, shutdown): each also a CLOSE trace record */
    /* 2026-11-15 (R11u: one refused attach after a nonzero match and TI's
     * OS offers nothing more on that host session). Every attach now
     * returns success; what is not a game controller is kept, quiet. */
    uint32_t not_pads;              /* interfaces kept as "not a game controller" (the
                                       class said ENOTSUP after its look, e.g. a sound
                                       card's volume keys): no port, no pipe, no OS time */
    uint16_t not_pad_vid, not_pad_pid;  /* the latest of them */
    uint8_t  not_pad_if;            /* ... its bInterfaceNumber */
    uint8_t  not_pad_cls, not_pad_sub, not_pad_proto;   /* ... its class triple */
    uint32_t kept_odd;              /* attaches kept with nothing at all because the offer
                                       could not have been one our match took (stopping,
                                       unreadable, device level, a calculator): before,
                                       these returned ENXIO */
    /* 2026-11-15 (R11w, API level 7): OUT by context, detaches, kept
     * transfers. "cb" = sent from inside the IN completion (the OS's USB
     * task); "deferred" = handed from the main task to the IN completion;
     * "fallback" = a deferred one the main task sent itself after
     * USBPAD_OS_OUT_DEFER_POLLS without an IN completion. */
    uint32_t out_ok_cb, out_err_cb;
    uint32_t out_deferred, out_fallback;
    uint32_t out_waiting_dropped;   /* deferred OUTs a detach found not yet sent */
    uint32_t detach_out_live;       /* detaches that found an OUT in flight */
    uint32_t detach_late;           /* ... where an abort did not call back inside it */
    uint32_t kept_at_detach;        /* memory blocks kept past a detach (callback late) */
    uint32_t retired_late;          /* ... retired once their callback came */
    uint32_t kept_now;              /* ... still kept */
    uint32_t aborts, frees, closes; /* every usbd_abort_pipe / free_xfer / close_pipe */
    uint32_t in_ok;                 /* interrupt-IN completions with data */
    int32_t  last_abort, last_free, last_close;  /* their latest statuses (-1 none) */
    /* 2026-11-16 (hub): what the port carries. The OS offers every device
     * to every driver at device level first, a hub's too (bDeviceClass 9:
     * the r13-hub log's "214b:7260 device 09/00/01"), before its own hub
     * driver takes it; what is behind the hub is offered the same way, on
     * a root port whose registers never move again. */
    uint32_t hubs;                  /* device-level offers of a hub */
    uint16_t hub_vid, hub_pid;      /* ... the latest one */
    uint32_t devices;               /* device-level offers of anything else (not TI's) */
    uint32_t busy;                  /* a match, attach or detach of this driver is running
                                       in the OS's USB task right now (it is the OS's
                                       time that ends it) */
    /* 2026-11-16 (usbshim_xfer.h): TI's stale "being aborted" marks taken
     * off free transfer blocks in the host controller's pool (and off this
     * driver's own OUT block), and whether this OS is the build whose
     * offsets are known (0: nothing is cleaned). */
    uint32_t pool_cleaned;
    uint8_t  pool_known;
    /* 2026-11-17 (usbshim_awake.h): the changes of the OS's code that keep
     * its USB awake, as usbpad_os_awake() last found them (bits; -1 not the
     * OS whose code is known; 0 before the first call: not asked yet). */
    int8_t   awake;
    /* 2026-11-18: usbpad_os_hub_probe()'s count and its last OS status. */
    uint32_t hub_probes;
    int32_t  hub_probe_status;
    uint32_t hub_probe_left;        /* blocks left to the OS (not freed: can't be safely) */
    /* 2026-11-21 (r19-usb): pipe opens TI answered TIMEOUT (12: its
     * CLEAR_FEATURE(HALT) to the endpoint got no answer in its 5 s), each
     * tried once more at once; and how many of those second tries opened. */
    uint32_t open_timeouts, open_retried_ok;
    /* 2026-11-22: offers of a receiver's idle identity (USBPAD_OS_NO_IDLE in
     * the ring), and the latest one's vid:pid. */
    uint32_t idle_offers;
    uint16_t idle_vid, idle_pid;
    /* 2026-12-02 (usbshim_halt.h): pipe opens made with TI's CLEAR_FEATURE(HALT)
     * left out (the controller's endpoints, just configured by the OS), and
     * the change's state at the last open (1 in, 0 the OS's word, -1 not the
     * OS whose code is known: the OS's open as before; 0 before any open). */
    uint32_t open_nohalt;
    int8_t   nohalt;
};
/* 2026-11-22: 1 when vid:pid is a receiver's idle identity (never claimed:
 * its controller is to be switched on), with what it is and what to do; 0
 * not one. Pure, any task. */
int usbpad_os_idle_info(uint16_t vid, uint16_t pid, const char **name, const char **wait);
#define USBPAD_OS_HAS_IDLE 1
/* 2026-11-21: usbpad_os_info()->open_timeouts / open_retried_ok exist. */
#define USBPAD_OS_HAS_OPEN_RETRY 1
/* 2026-12-02: usbpad_os_info()->open_nohalt / nohalt exist. */
#define USBPAD_OS_HAS_NOHALT 1
#define USBPAD_OS_HAS_ABI_REPORT 1
/* 2026-11-16: usbpad_os_info()->hubs and the fields after it exist. */
#define USBPAD_OS_HAS_HUB 1
/* 2026-11-15 (R11w): the fields from out_ok_cb on, the config's
 * shutdown_ticks and out_from_main exist (gpSP's glue reads them). */
#define USBPAD_OS_HAS_R11W 1
/* 2026-11-15: usbpad_os_info()->not_pads and the fields after it exist, and
 * an attach never returns an error (gpSP's glue reads them). */
#define USBPAD_OS_HAS_NOT_PAD 1
const struct usbpad_os_info *usbpad_os_info(void);

/* 2026-11-17: TI's USB stack suspends a hub nothing is active on, and the
 * whole bus with it, a second or two after its attach; a suspended hub has
 * no status pipe (what is plugged into it then is never seen), and a port
 * whose suspended device was pulled never works again until the OTG
 * adapter comes out (nspire-usbshim usbshim_awake.h has the OS's code).
 * usbpad_os_awake(1) keeps the OS's USB awake (three single-word changes of
 * that OS's code, only on the OS build they were read from), (0) puts the
 * OS's words back: the program's first and last USB steps. Both return the
 * changes now in (bits), -1 when this is not that OS (nothing written);
 * usbpad_os_awake_state() only reads. Independent of usbpad_init(). */
int usbpad_os_awake(int on);
int usbpad_os_awake_state(void);
#define USBPAD_OS_HAS_AWAKE 1

/* 2026-11-17: a hub's port changed (a device plugged into it or pulled out)
 * and the OS's USB task has not run since: 1; 0 not; -1 not known (no
 * device was offered yet this run, or not the OS build whose code is known:
 * nspire-usbshim usbshim_explore.h). The OS finds the device in its own
 * task time; a program that gives it little (sound streaming by interrupt
 * windows) gives it more for a second or two from this. One byte read of
 * the OS's memory, from any task. */
int usbpad_os_explore_pending(void);
#define USBPAD_OS_HAS_EXPLORE 1

/* 2026-11-17: the hub on the calculator's port as the OS's hub driver last
 * saw it (nspire-usbshim usbshim_hub.h): its ports' state, a byte each
 * (USBPAD_OS_HUBP_*), and the hub driver's own flags. usbpad_os_hub_read:
 * 1 a hub is there, 0 none, -1 not known (no device was offered yet this
 * run, or not the OS build whose code is known). Reads only, any task.
 * usbpad_os_hub_explore(): the OS's own "explore now" (what a hub's status
 * pipe triggers): its USB task then asks every port of every hub again in
 * its next runs. For a hub that says nothing of a new device. 0 asked, -1
 * not known. From the program's main task (CPU interrupts are masked
 * around the OS's call). */
#define USBPAD_OS_HUB_PORTS 8
#define USBPAD_OS_HUBP_CONNECTED 0x01u
#define USBPAD_OS_HUBP_ENABLED   0x02u
#define USBPAD_OS_HUBP_SUSPENDED 0x04u
#define USBPAD_OS_HUBP_OVERCUR   0x08u
#define USBPAD_OS_HUBP_RESET     0x10u
#define USBPAD_OS_HUBP_POWER     0x20u
#define USBPAD_OS_HUBP_DEVICE    0x40u   /* the OS has a device for the port */
#define USBPAD_OS_HUBP_CHANGE    0x80u   /* a change the OS has not taken */
struct usbpad_os_hub {
    uint8_t nports, root_port, running, suspended, active;
    uint8_t port[USBPAD_OS_HUB_PORTS];
};
int usbpad_os_hub_read(struct usbpad_os_hub *out);
int usbpad_os_hub_explore(void);
#define USBPAD_OS_HAS_HUBTREE 1
/* 2026-11-18: whether the hub on the calculator's port still answers a
 * request (ClearHubFeature(C_HUB_LOCAL_POWER): no data, changes nothing the
 * OS uses), without waiting for it: _start() queues it from the program's
 * main task and returns at once: the request's number (> 0; the one under
 * way for the same hub), -1 can't (no hub, not the known OS, the driver
 * not up), -2 not now (one still under way for another hub: ask again). _poll(id): 2 under way, 1
 * the hub answered (any handshake: a stall too), 0 not (no handshake, its
 * 1 s limit, cancelled: usbpad_os_info()->hub_probe_status), -1 not that
 * request's (another hub's, or none). Every poll frees an ended block.
 * Main task only. */
int usbpad_os_hub_probe_start(void);
int usbpad_os_hub_probe_poll(int id);
#define USBPAD_OS_HAS_HUB_PROBE 3   /* 3: asynchronous, by request number */

/* 2026-11-24: the power on the hub on the calculator's port, as TI's OS keeps
 * it, with no request sent: what each device on it declares (its
 * configuration's bMaxPower, as the OS read it when the device came, kept
 * whether or not the OS then set that configuration), whether the OS found
 * the hub self-powered (its configuration's self-powered bit and, when that
 * configuration says bus-powered too, GET_STATUS's self-powered bit: the
 * OS's own request at the hub's configuration), the current the OS lets
 * each port give (500 mA on a hub it found self-powered, 100 mA on one it
 * did not: it refuses a configuration that declares more than that), and
 * the hub descriptor the OS keeps (wHubCharacteristics: power switching and
 * over-current reporting; bHubContrCurrent). Read from the CX II OS
 * 6.4.0.74 code (backend_os.c, "the power on the hub"); checked against
 * that code at run time. A port's device counts only once the drivers were
 * offered it or the OS set its configuration (before that the OS may still be
 * reading its descriptors).
 * 1 a hub read, 0 no hub, -1 not known (another OS, nothing offered yet, a
 * structure that is not what that code leaves). Reads only, main task. */
#define USBPAD_OS_HUBPOW_PORTS 8
enum {
    USBPAD_OS_PW_EMPTY = 0,         /* nothing on the port */
    USBPAD_OS_PW_COMING,            /* a device the drivers were not offered yet (not counted) */
    USBPAD_OS_PW_KNOWN,             /* its figures below */
    USBPAD_OS_PW_UNREAD             /* a device whose configuration could not be read */
};
struct usbpad_os_hubpow_port {
    uint8_t  state;                 /* USBPAD_OS_PW_* */
    uint8_t  configured;            /* the OS set its configuration (0: not yet, or refused) */
    uint8_t  attr;                  /* its configuration's bmAttributes */
    uint8_t  cls;                   /* bDeviceClass (9: a hub; what is behind it is not told) */
    uint16_t vid, pid;
    uint16_t ma;                    /* bMaxPower x 2: the current it declares */
    uint16_t budget_ma;             /* the current the OS lets the port give */
    /* (2026-11-24) where the OS has got with a device on the port, whatever
     * its state (a COMING one too: what the drivers were not offered yet) */
    uint16_t status;                /* wPortStatus as the hub last answered (0 connected, 1 enabled,
                                       2 suspended, 3 over-current, 4 reset, 8 powered, 9 low speed,
                                       10 high speed) */
    uint8_t  address;               /* the address the OS gave the device (0: none yet) */
    uint8_t  dd_read;               /* its device descriptor: 0 not read, 8 its first 8 bytes, 18 whole */
    uint8_t  cfg_read;              /* its configuration 0: 0 not read, 1 being read, 2 read */
};
struct usbpad_os_hubpow {
    uint16_t vid, pid;              /* the hub's */
    uint8_t  nports;                /* its ports (USBPAD_OS_HUBPOW_PORTS at the most are told) */
    uint8_t  self_powered;          /* the OS's reading: 1 self-powered, 0 not */
    uint8_t  cfg_known;             /* its own configuration read: */
    uint8_t  cfg_attr;              /* ...its bmAttributes */
    uint16_t cfg_ma;                /* ...its bMaxPower x 2 */
    uint8_t  desc_known;            /* the hub descriptor read: */
    uint8_t  contr_ma;              /* ...bHubContrCurrent (mA) */
    uint16_t characteristics;       /* ...wHubCharacteristics */
    struct usbpad_os_hubpow_port port[USBPAD_OS_HUBPOW_PORTS];
};
/* wHubCharacteristics (USB 2.0 11.23.2.1) */
#define USBPAD_HUB_SWITCH(c)    ((c) & 3u)          /* 0 ganged, 1 each port, 2-3 none */
#define USBPAD_HUB_OVERCUR(c)   ((c) >> 3 & 3u)     /* 0 the hub as a whole, 1 each port, 2-3 none */
#define USBPAD_HUB_COMPOUND     0x0004u
int usbpad_os_hub_power(struct usbpad_os_hubpow *out);
#define USBPAD_OS_HAS_HUB_POWER 1

/* After usbpad_shutdown(): a callback is still suspended in this program.
 * Keep the program resident and give the OS time until this returns zero.
 * Then allow USBPAD_OS_DRAIN_TICKS more sleeps for its return instructions.
 * Retiring the trampoline protects future calls, not a call already inside. */
int usbpad_os_shutdown_pending(void);
#define USBPAD_OS_HAS_SHUTDOWN_PENDING 1

#ifdef USBPAD_HOST_TEST
/* Provided by tests/os_fake (weak references here, so the host library links
 * without the fake and the backend then fails init): stand-ins for Ndless's
 * nl_hassyscall() and SYSCALL_ADDRESS(). */
int       usbpad_os_fake_has(unsigned nr);
uintptr_t usbpad_os_fake_addr(unsigned nr);
/* 1 if [p, p + len) is memory the fake OS owns (the calculator build checks
 * SDRAM, 0x10000000-0x13FFFFFF, instead): what read_offer() may read. */
int       usbpad_os_fake_ram(uintptr_t p, unsigned len);
/* (2026-11-24) A hub device's hub structure, TI's device + 96 there
 * (usbpad_os_hub_power): a pointer is 8 bytes on a 64-bit host, which TI's
 * device layout has no room for at that place. NULL: none. */
const void *usbpad_os_fake_hub_struct(const void *dev);
/* Score interfaces against tab (NULL = the class registry). Pair it with
 * usbpad_use_classes() so match and start see the same classes. */
void usbpad_os_test_classes(const struct usbpad_class *const *tab, unsigned n);
/* Called (when set) at the points below on the USB task, standing in for
 * MAIN preempting it there (MAIN runs at a higher priority): a test can run
 * usbpad_shutdown() from it. */
enum {
    USBPAD_OS_PT_OPEN_IN = 1,   /* attach: past its last `closing` check, before
                                   usbd_open_pipe_intr */
    USBPAD_OS_PT_OUT            /* intr_out: past its `closing` check, before
                                   usbd_setup_xfer */
};
extern void (*usbpad_os_test_preempt)(unsigned where);
#endif

#endif
