/* nspire-bt: a USB Bluetooth dongle's HCI (H2: events on the interrupt IN
 * endpoint, ACL data on bulk IN/OUT, commands as class control requests)
 * on the TI-Nspire OS's own USB host stack, through nspire-usbshim.
 *
 * No BTstack in here: hci_transport_nspire_usb.c puts BTstack's
 * hci_transport_t on top, and the host tests drive this layer alone.
 *
 * Contexts. nusb_hci_start, stop, service, send and next, and the info calls, are
 * MAIN only (the program's main loop). The driver's match/attach/detach run
 * in the OS's USB task; the transfer completions run where the OS takes the
 * USB controller's interrupt (whenever MAIN lets interrupts in: an OS
 * sleep, a blocking OS call, an interrupt window). Completions only copy
 * bytes into rings, set flags and count; they call no Ndless syscall (no
 * malloc, no file, no log): every OS function they use was resolved to its
 * address at start. Re-queueing an IN transfer and starting the next queued
 * OUT packet are done inside the completion, the way nspire-usbaudio
 * re-queues its sound and nspire-usbpad sends its OUT packets.
 *
 * The dongle: an interface of class E0/01/01 (or FF/01/01 of a known
 * Bluetooth vendor) with an interrupt IN, a bulk IN and a bulk OUT
 * endpoint. Interface 1 (isochronous SCO) is never taken. A device that
 * was plugged in before nusb_hci_start() is not offered by the OS: it has
 * to be unplugged and plugged in again (nspire-usbshim). */
#ifndef NSPIRE_USB_HCI_H
#define NSPIRE_USB_HCI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* HCI packet types (H4 numbering, as BTstack's). */
#define NUSB_CMD 0x01
#define NUSB_ACL 0x02
#define NUSB_EVT 0x04

/* Sizes. ACL packets in either direction up to NUSB_ACL_MAX bytes (4-byte
 * header included: the controller's ACL data length is at most 1021 on the
 * RTL8761B, 1021 on CSR/Broadcom dongles too). Events up to 257 bytes. */
#ifndef NUSB_ACL_MAX
#define NUSB_ACL_MAX     (4 + 1100)
#endif
#define NUSB_EVT_MAX     (2 + 255)
#define NUSB_CMD_MAX     (3 + 255)
/* Ring sizes (bytes). The event ring takes a burst of LE advertising
 * reports (up to ~45 bytes each, several per 10 ms tick while scanning)
 * and inquiry results between two polls. */
#ifndef NUSB_EVT_RING
#define NUSB_EVT_RING    (12 * 1024)
#endif
#ifndef NUSB_ACL_IN_RING
#define NUSB_ACL_IN_RING (8 * 1024)
#endif
#ifndef NUSB_ACL_OUT_RING
#define NUSB_ACL_OUT_RING (8 * 1024)
#endif
#define NUSB_BIN_XFERS   16          /* bulk IN transfers kept queued (at most; 2 at high speed) */
#define NUSB_SLOTS       4           /* transfer memory blocks: a pulled dongle whose
                                        transfers had not called back keeps its block */

struct nusb_hci_config {
    /* One OS tick with the CPU's interrupts on (TCC_Sleep(1)); used by
     * nusb_hci_stop_within() to wait for the OS. NULL: no waiting. */
    void (*sleep_tick)(void);
    /* MAIN only, one line without '\n' (may be NULL). */
    void (*log)(const char *line);
    /* Milliseconds (for the stuck-OUT watch and the log); may be NULL. */
    uint32_t (*now_ms)(void);
    /* 0 (default): bulk IN transfers are queued again by MAIN, each poll
     * (no usbd_transfer for them inside a completion); 1: from their own
     * completion (as nspire-usbaudio re-queues its sound), and the OUT
     * completion starts the next OUT. */
    uint8_t requeue_in_callback;
    /* 1: MAIN starts its OUT packets itself even while IN data flows (the
     * default hands them to the next IN completion, as nspire-usbpad) */
    uint8_t out_from_main;
    /* 1: the event pipe is not reopened after errors (default: it is) */
    uint8_t no_intr_recover;
    /* Optional: each step of nusb_hci_stop_within_ms(), called BEFORE it
     * runs (its OS calls may block in the OS: the host writes the step's
     * name out at once, so a stop that never comes back leaves it). */
    void (*step)(const char *what);
    /* Optional: each step of MAIN's first look at a new dongle (its rings, its
     * first requests), called before it runs, as step. */
    void (*start_step)(const char *what);
    /* Optional: ms after MAIN sees a new dongle before anything is asked of it (its first requests;
     * nusb_hci_ready waits too); also ended by settle_ms / 10 services (a clock that stands). 0: none. */
    uint16_t settle_ms;
};

/* Resolves the OS's USB calls, checks TI's status ABI, allocates the
 * transfer memory (the slots the OS's attach takes: ~12 KB; the rings, 28 KB,
 * come with the first dongle), registers the driver. 0, or < 0 (nusb_hci_problem()
 * says why: an OS call missing, an unknown status ABI, no memory). */
int nusb_hci_start(const struct nusb_hci_config *cfg);

/* Bounded stop: pipes aborted and closed (or left to the OS when their
 * transfers have not come back in time), the driver retired.
 *  0  everything closed and freed;
 *  1  done, but some transfer memory is left to the OS for good (safe to
 *     exit: a late completion lands in the shim's resident stub);
 * -1  a callback of this driver was still inside the OS when the time ran
 *     out (an attach blocked in a request): the driver IS retired, but the
 *     program's code must stay loaded until nusb_hci_stop_pending() is 0
 *     (gpSP restarts the calculator instead). ticks: sleep_tick calls. */
int nusb_hci_stop_within(unsigned ticks);
/* The same, also bounded by ms on the host's clock (cfg.now_ms; the ticks
 * bound stays for a clock that stands): no wait of the stop goes past it,
 * and one that ran out says so in the log. */
int nusb_hci_stop_within_ms(unsigned ticks, unsigned ms);
int nusb_hci_stop_pending(void);
/* (r19-bt) 1: a dongle is attached and its settle (nusb_hci_config.settle_ms) is over. */
int nusb_hci_settled(void);

/* MAIN, every poll: notices attach/detach, learns usbd_do_request's data
 * form after an attach, clears stalls, restarts IN transfers that stopped
 * on an error, starts a queued OUT packet, logs what changed. Returns
 * NUSB_WANT_* flags. Cheap when nothing changed. */
#define NUSB_WANT_TASK 0x01         /* the OS's USB task should run soon (an OS sleep):
                                       a hub's port changed, a dongle comes or goes */
#define NUSB_WANT_IRQ  0x02         /* completions are due (a command waits for its
                                       event, OUT data queued): interrupts on soon */
unsigned nusb_hci_service(void);

/* The attached dongle's generation: changes with each attach, 0 while none
 * is attached. Ready: attached, its pipes open and the control data form
 * known (commands can go). */
uint32_t nusb_hci_generation(void);
int nusb_hci_ready(void);
/* A dongle is attached and this driver has it (its pipes open; 0 once it
 * was given up: its pipes are closed): for a host that must not
 * power-restart the USB port under it (gpSP's pad glue, as
 * nspire_usbaudio_active()). Readable from MAIN at any time. */
int nusb_hci_active(void);
/* Anything of this driver is still the OS's: a dongle attached, a transfer
 * or callback in flight, an attach under way (as usbms_platform_owns_usb()). */
int nusb_hci_owns_usb(void);
/* The OS's USB kept awake for the run (nspire-usbshim usbshim_awake.h; CX II
 * OS 6.4.0.74 only, nothing elsewhere): 1 on, 0 the OS's words back (stop
 * does it too if it was turned on here). */
void nusb_hci_set_awake(int on);

/* The idle word: 0 while nothing of the driver needs MAIN; the OS's
 * match/attach/detach set it (a plain store). nusb_hci_news() at the start
 * of a poll, nusb_hci_idle_if(that) at its end clears it if the driver is
 * quiet (no dongle, no offer, no callback in the OS) and no news came in
 * between; nusb_hci_wake() sets it from MAIN (the port has work). */
const volatile uint32_t *nusb_hci_idle_word(void);
uint32_t nusb_hci_news(void);
int nusb_hci_idle_if(uint32_t seq);
void nusb_hci_wake(void);
void nusb_hci_idle_clear(void);     /* (the port is dead: nothing will ever need a poll) */
/* 1: no dongle is taken any more (match says no); 0: as usual. */
void nusb_hci_refuse(int on);

/* Nonzero when the attached dongle is not usable (nusb_hci_problem() says
 * why): its event pipe failed after every reopen (1), its transfers keep
 * failing (2). The port gives it up then. */
int nusb_hci_trouble(void);

/* The attached dongle's health as MAIN saw it at its last service() (the
 * port's watchdog). Each wait in ms AND in polls (service() calls): a
 * stretch with no poll (a file write, the menus' own work) counts its time
 * but one poll, so a rule that needs both never fires on MAIN's absence
 * alone. All 0 with no dongle. A power blip that browns out a hub leaves a
 * dongle attached that answers nothing and calls nothing back (the owner's
 * r16 run): only these numbers say so. */
struct nusb_hci_health {
    uint32_t in_quiet_ms, in_quiet_polls;   /* since the last good IN completion (events or ACL) */
    uint8_t  out_waiting;                   /* an ACL OUT transfer is out ... */
    uint32_t out_wait_ms, out_wait_polls;   /* ... and no OUT completion came for this long */
    uint8_t  cmd_waiting;                   /* an HCI command request went out ... */
    uint32_t cmd_wait_ms, cmd_wait_polls;   /* ... and no event came since */
    int8_t   explore;                       /* the OS's "a hub has news" flag: 1 set, 0 clear, -1 not known */
    uint32_t explore_ms, explore_polls;     /* set this long (a hub explore that never runs) */
};
void nusb_hci_health(struct nusb_hci_health *h);
/* Every wait above starts over now (the port: a BTstack power-on, whose
 * first command gets its own time). */
void nusb_hci_health_restart(void);

/* MAIN: the dongle's ACL OUT transfer that never completed is aborted (TI
 * calls it back inside the abort with 19; its block unmarked first); the
 * pipe stays open, the OUT packets queued are dropped. 0 done (or nothing
 * was out), -1 it did not call back (the OS keeps it: the detach or the
 * give-up closes), -2 no dongle, or the detach came meanwhile. */
int nusb_hci_unstick_out(uint32_t gen);
/* MAIN: the active dongle is suspect (hung, given up): a new offer of a
 * dongle takes over from it. Without it a new offer takes over only when it
 * is the same dongle again (its ids and hub port: a hub power-cycled after a
 * brown-out re-offers what is on it, with or without the old one's detach);
 * the old slot is retired by the next service() (its pipes aborted and
 * closed; what does not call back left to the OS), a later detach of it
 * finds nothing to do. */
void nusb_hci_suspect(uint32_t gen, int on);   /* (no-op unless gen is the active dongle's) */
/* MAIN: the dongle of generation gen given up: its pipes aborted and
 * closed, nothing queued again, no command (ready() 0), left alone until its
 * detach; the give-up is its slot's, so a new dongle (a new generation)
 * starts afresh and a closed slot is never revived. A no-op (-1) unless gen
 * is the active dongle's now: one that took over inside an OS call the
 * caller made since it decided is never touched. 0 given up (or already). */
int nusb_hci_give_up(uint32_t gen);

/* HCI command (3-byte header + parameters) as a class request to the
 * interface, synchronous (usbd_do_request with the interrupts on: the OS
 * runs meanwhile, completions too; TI's limit is 5 s). 0, or -1 not ready,
 * -2 the dongle went away during it, -3 the request failed, -4 it timed
 * out. Sent again only if the OS refused it before the bus. Each request's
 * time and status are logged (the first ones, then failed or slow ones). */
int nusb_hci_send_cmd(uint32_t gen, const uint8_t *pkt, unsigned len);
/* ACL packet (4-byte header + data) queued for the bulk OUT pipe: 0, or
 * < 0 (no room: check nusb_hci_acl_room() first; not ready; too long). */
int nusb_hci_send_acl(uint32_t gen, const uint8_t *pkt, unsigned len);
int nusb_hci_acl_room(uint32_t gen, unsigned len);
/* Queued OUT packets not yet completed (0: all sent). */
unsigned nusb_hci_acl_out_pending(void);
/* Received packets wait in the rings (MAIN: whether another pass is worth it). */
int nusb_hci_rx_pending(void);
/* (r19-lat) The i-th received ACL packet of generation gen (0 the oldest)
 * read in place, left in the ring: its bytes (the HCI ACL header first) and
 * length, NULL past the last. MAIN only, between nusb_hci_next() calls. */
const uint8_t *nusb_hci_acl_at(uint32_t gen, unsigned i, unsigned *len);

/* The oldest received packet of generation gen, copied to buf (at most
 * size bytes): its length (> 0) and *type (NUSB_EVT / NUSB_ACL), 0 when
 * none, -1 when the oldest one was longer than size (dropped). Packets of
 * other generations are dropped on the way. */
int nusb_hci_next(uint32_t gen, uint8_t *type, uint8_t *buf, unsigned size);
/* Drops everything received so far. */
void nusb_hci_flush_rx(void);
/* Drops every ACL packet queued for the dongle and not yet started. */
void nusb_hci_flush_out(void);

/* What the attached (or last) dongle is, and the counters. */
struct nusb_hci_info {
    uint16_t vid, pid, release;
    uint8_t  ifno, port;            /* interface number; hub port (the root's is 1) */
    uint8_t  ep_intr, ep_bin, ep_bout;
    uint16_t mps_intr, mps_bin, mps_bout;
    uint8_t  ctl_form;              /* 0 unknown, 1 raw pointer, 2 TI descriptor */
    uint8_t  awake;                 /* usbshim_awake state, 0xFF: not used */
    uint32_t offers, matches, attaches, detaches, quiet_attaches;
    uint32_t events, evt_bytes, acl_in, acl_in_bytes, acl_out, acl_out_bytes, cmds;
    uint32_t evt_drops, acl_in_drops, bad_len;
    uint32_t intr_errors, bin_errors, bout_errors, cmd_errors, stalls_cleared, rearms;
    uint8_t  last_intr_status, last_bin_status, last_bout_status, last_cmd_status;
    uint32_t pool_cleaned, kept_slots, late_callbacks;
    int32_t  os_register_result;
    uint32_t resyncs;               /* partial packets dropped (cut short, an error in one) */
    uint32_t bad_count;             /* completions whose count was beyond the transfer */
    uint32_t detach_left;           /* detaches that found MAIN inside the slot (left KEPT) */
    uint32_t intr_recoveries;       /* event pipe aborted and reopened by MAIN */
    uint32_t requests, cmd_last_ms, cmd_max_ms;   /* HCI command requests, their time */
    uint32_t ram;                   /* bytes the driver holds (slots; + rings from the first dongle) */
    uint32_t out_unsticks;          /* stuck ACL OUT transfers aborted (nusb_hci_unstick_out) */
    uint32_t replaced;              /* offers that took over from a dongle still attached (no detach) */
    uint32_t retired_replaced;      /* ... whose old slot MAIN retired */
    uint32_t nomem_bytes;           /* an allocation that failed (the slots at start, the rings) */
    uint32_t req_limit_ms;          /* a control request's time limit (300, or TI's 5000 without
                                       usbd_do_request_flags) */
};
const struct nusb_hci_info *nusb_hci_info(void);
/* "" or why nothing works (start failed, an attach could not open its pipes,
 * the control data form could not be learnt). */
const char *nusb_hci_problem(void);

#ifdef __cplusplus
}
#endif

#endif
