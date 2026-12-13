/* What gpSP's device files ask its link (nspire_link.h), in PocketSNES,
 * which has no link cable. "l:N" is gpSP r18 7baa00e nspire_link.c line N.
 *
 * The arbiter (nspire_arbiter.c) was built around a real link: before it
 * cuts the USB bus power to make the OS offer a device again (a bus power
 * cycle, nspire_usbcycle.c), it asks the link whether a calculator could be
 * on the other end. A cycle under a TI calculator (or under the computer's
 * link software) drops that connection; PocketSNES must never do that. The
 * answers below are what tells a TI device on the cable without gpSP's
 * link, not constants:
 *
 *  - gpSP's link knew a calculator from NavNet: its watch's looks list the
 *    nodes the OS has enumerated (l:2949-2971, nspire_link_usb.c:820-913),
 *    and a look right before a cycle must list none (l:2807-2829).
 *    PocketSNES has no NavNet service (it would be the OS calling into it,
 *    and nothing here would use the link). What PocketSNES can see instead
 *    is what the OS offers its USB drivers: the OS offers whatever it
 *    enumerates to every registered driver, and a calculator comes with
 *    TI's vendor id 0451 (gpSP's SEAM1 log: the OS offered the pad driver
 *    "0451:e012", the other calculator; DEVNOTES "Pad match fix"). The pad
 *    driver refuses it by that id (nspire-usbpad's USBPAD_OS_NO_TI, -2) and
 *    the glue's view of the offer (nspire_usbpad_status: offered, vid,
 *    score) says so; the port observer's OS report (nspire_usbport_os_vid)
 *    can name the vid too. That is the TI-device check here (ti_offered).
 *  - gpSP refused a cycle while its watch didn't run ("menus, no link in
 *    this game, or an OS without NavNet", l:2813-2814): with nothing that
 *    could have seen a calculator, nothing is cut. The same here: no
 *    registered USB driver of PocketSNES's (T3: none yet; T4's pad driver)
 *    means no offer can come, so no cycle. A device that was on the port
 *    before PocketSNES started was enumerated with no driver of ours there
 *    and is never offered to one (the very reason for a cycle: S4), so its
 *    id is never known: no cycle either (gpSP's NavNet look would have seen
 *    a calculator there; nothing here can).
 *  - gpSP waited until the watch had looked long enough after the port's
 *    change for a calculator's node to show (2 looks, the last at least
 *    CYCLE_LOOK_MS 2.75 s after the change, the watch running
 *    CYCLE_WATCH_MS 1.5 s, l:2786-2805). Here: the change at least 2.75 s
 *    ago, and the OS given time for its offer since (it enumerates only in
 *    its own time, gpSP's R1: CYCLE_OS_SLEEPS sleeps, the pad glue's forced
 *    tick every 1/30 s over CYCLE_WATCH_MS).
 *  - The cable's plain end (this calculator the USB device, a computer or a
 *    calculator the host) is never cycled anyway: the arbiter's stages run
 *    only at the host's end (nspire_arbiter.c:563) and the cycle refuses the
 *    device's end (nspire_usbcycle.c:211-212, -1).
 *
 * PocketSNES has no link, so: never linked or looking, nothing that a file
 * write could hold up, no fast transport. */
#include <string.h>

#include "common.h"
#include "nspire.h"
#include "nspire_os.h"
#include "nspire_link.h"
#include "nspire_usbport.h"
#include "nspire_padstatus.h"
#include "nspire_padlog.h"
#include "nspire_arbiter.h"

#define TI_VID        0x0451   /* Texas Instruments: every TI calculator, the TI link cables */
#define USBPAD_NO_TI  (-2)     /* nspire-usbpad src/backend_os.h USBPAD_OS_NO_TI (nspire_padstatus.c:20) */
#define CYCLE_LOOK_MS   2750   /* l:2803 */
#define CYCLE_WATCH_MS  1500   /* l:2804 */
#define CYCLE_OS_SLEEPS (CYCLE_WATCH_MS * 30 / 1000)   /* USBPAD_TICK_FORCE (1/30 s) over CYCLE_WATCH_MS: 45 */
#define VIEW_MS         250    /* PADSTATUS_POLL_MS: the driver's view read at most this often while a cycle is due */
#define BEFORE_DRIVER   "the device was on the port before NesNspire's driver registered: the OS never offers it, so " \
                        "nothing could tell a TI calculator"

/* T4 (review-t3 B-1, B-2): both latches hold for the whole connection, as
 * gpSP's cable_seen does (l:2934): set once, they go only when the port's
 * device has gone. Review-t4 S-3/S-4, gpSP's rule (l:2934-2956): at a port
 * change only when nothing is plugged in or a CX's controller is gated
 * (`!plugged || gated`, not any UNKNOWN: stale registers read UNKNOWN too),
 * and when the device leaves the wires (the pad log's wires_gone, PAD3
 * F1's rule: an adapter or hub left in reads HOST_END all along); the TI
 * latch also not while a hub is in (gpSP recomputes cable_seen at each look
 * and clears it with a hub in: a calculator behind one is offered, and
 * latched again, like any device). */
static int ti_seen;            /* a TI device on the port since it was last empty (l:1295 cable_seen) */
static u32 watch_counter;      /* nspire_usbport_changed_counter at the last look (dev_link_frame) */
static u32 watch_at;           /* the change's tick, as the veto counts it */
static u32 watch_sleeps;       /* nspire_os_sleeps then */
static int before_driver;      /* something was on the port when the pad driver registered: never offered */
static int replug_due;         /* ...and the replug message was asked for (dev_link_replug_due) */
static u32 registered_at;      /* when the driver registered */
static struct pad_driver_view view;
static u32 view_at;
static int view_read;
static u32 wires_gone_seen;    /* nspire_padlog_wires_gone at the last look */
static int by_hand;            /* review-t4 B-1: a cycle the user asked for (the Controller page) */
/* review-t4b S1: a TI device was seen behind the hub in (the TI latch goes
 * every frame while a hub is in, S-3): the hub's restarts (its dead-hub
 * recovery) stay refused until the hub is out (the port empty or gated, or
 * the hub off the wires): a calculator behind it is never cut, even when
 * the latest offer is another device's */
static int ti_behind_hub;

/* PocketSNES: THE HOOK for a device that was on the port before the driver
 * registered (review-t3's recommendation on rule 3). gpSP knew such a
 * device was no calculator from NavNet: its link watch's looks list every
 * node the OS enumerated, whenever it was plugged in (l:2807-2829,
 * nspire_link_usb.c:820-913). PocketSNES has no such look yet: a later task
 * may bring over gpSP's read-only one (TI_NN_CreateOperationHandle,
 * NodeEnumInit, NodeEnumNext for one node, Done) once a hardware run on each
 * model shows it works without TI_NN_StartService. Until then this says
 * "can't tell" and rule 3 refuses every cycle for that device; 1 here (a
 * positive "not a TI device and not a host") would let the arbiter's
 * automatic cycle bring it up. */
static int not_ti_device(void)
{
  return 0;
}

static u32 ms_since(u32 at)
{
  return (u32)((u64)(nspire_ticks() - at) * 1000 / NSPIRE_TICK_HZ);
}

/* l:1247: LINK_OFF always (no link is ever started here). */
enum link_state nspire_link_state(void)
{
  return LINK_OFF;
}

/* What the OS's offers say of the device: TI's id (a calculator). */
static int ti_offered(const struct pad_driver_view *d)
{
  if (d->offered && (d->vid == TI_VID || d->score == USBPAD_NO_TI))
    return 1;
  return nspire_usbport_os() != PORT_OS_NONE && nspire_usbport_os_vid() == TI_VID;
}

static void ti_latch(void)
{
  ti_seen = 1;
}

/* The glue recorded an offer of TI's vid 0451, or the driver refused one as
 * TI's (USBPAD_OS_NO_TI): devices_nspire.c, at each key read, from the
 * driver's ring of offers (review-t3 B-2). */
void dev_link_ti_offered(void)
{
  ti_latch();
}

/* l:1333-1336 ("a link up, or the watch saw a calculator or computer on the
 * cable"): a TI device seen since the port was last empty (l:2934). Every
 * arbiter tick asks it: a load. */
int nspire_link_cable_present(void)
{
  return ti_seen;
}

/* l:3060-3065: 1 unless linked or a link pending, which never happens. */
int nspire_link_quiet_for_writes(void)
{
  return 1;
}

/* l:2835-2846 (the Controller page's restart by hand, the pad glue's
 * come-up and dead-hub restarts ask it): the device may be a calculator: it
 * was seen as one, or the OS's offer of it, read now, names TI's id (gpSP:
 * a fresh NavNet look lists a node). Not the veto's timing: the user asked,
 * or the glue judged the device itself. */
int nspire_link_calc_on_cable(void)
{
  if (nspire_link_cable_present())
    return 1;
  /* Review-t4 B-1: the come-up's and the dead hub's restarts (the glue's
   * watch_phy / cu_restart_point / hub recovery -> nspire_arb_comeup_cycle,
   * nspire_arb_hub_cycle) never ask the veto: a device that was in before
   * the driver registered was never offered, so nothing says what it is
   * ("can't tell", rule 3). Only the user's restart by hand, after its
   * question, may cycle it (dev_link_by_hand). */
  if (before_driver && !not_ti_device() && !by_hand)
    return 1;
  if (ti_behind_hub)
    return 1;
  nspire_usbpad_status(&view);
  view_read = 1;
  view_at = nspire_ticks();
  if (ti_offered(&view))
  {
    ti_latch();
    return 1;
  }
  return 0;
}

/* The veto's clock: each change of the port observer's, noted where the
 * observer is polled (devices_nspire.c: between frames, where gpSP's watch
 * runs, l:3102-3106, and in the menus). A compare when nothing changed. */
void dev_link_frame(void)
{
  u32 c = nspire_usbport_changed_counter(), g = nspire_padlog_wires_gone();
  int plugged;

  /* the device off the wires (an adapter or hub left in): gone (S-3) */
  if (g != wires_gone_seen)
  {
    wires_gone_seen = g;
    ti_seen = before_driver = replug_due = ti_behind_hub = 0;
  }
  if (ti_seen && nspire_usbhub_present())
  {
    ti_seen = 0;
    ti_behind_hub = 1;
  }
  if (c == watch_counter)
    return;
  watch_counter = c;
  watch_at = nspire_ticks();
  watch_sleeps = nspire_os_sleeps();
  /* nothing plugged in, or a CX's gated controller (nothing plugged in):
   * what was on it is gone, the latches with it (l:2934-2956, S-4) */
  plugged = nspire_usb_plugged();
  if (plugged == 0 || (plugged < 0 && nspire_usb_gated() > 0))
    ti_seen = before_driver = replug_due = ti_behind_hub = 0;
}

void dev_link_by_hand(int on)
{
  by_hand = on;
}

/* The port's host end with something on it (this calculator the USB
 * host): the glue's usb_port() > 0. A computer's or calculator's cable at
 * this calculator's device end is no device of a driver's (S-1: no replug
 * prompt while charging from a computer, gpSP's R11w). */
static int host_end_plugged(void)
{
  u32 bits;

  if (nspire_usb_plugged() <= 0)
    return 0;
  bits = nspire_usb_bits();
  if (bits & 0x20000000u)
    return !(bits & 0x20u);
  if (bits & 0x10000000u)
    return !(bits & 0x01u);
  return 0;
}

/* The pad driver registered with the OS (devices_start, after
 * nspire_usbpad_start): a device already on the port was enumerated with
 * no driver of PocketSNES's and is never offered (S4); no cycle for it
 * until the port has been empty (rule 3, sticky: review-t3 B-1). */
void dev_link_driver_registered(void)
{
  before_driver = host_end_plugged();
  registered_at = nspire_ticks();
  wires_gone_seen = nspire_padlog_wires_gone();
}

/* A device that was in before the driver registered (rule 3), still not
 * offered and no pad in, 2.75 s after the driver registered (the veto's
 * CYCLE_LOOK_MS; the OS's sleeps aren't waited for: this one was
 * enumerated before PocketSNES, and the glue gives the OS its time only
 * while something may still be offered): 1 once, for the replug message
 * (devices_nspire.c, between frames, before the pad status's own "USB
 * problem" toast, 3.5 s at the earliest: one asking message a plug). */
/* (T7: nor while the drive driver has a device: a drive the OS attached) */
int nspire_usbms_active(void) __attribute__((weak));

int dev_link_replug_due(void)
{
  if (!before_driver || replug_due || ms_since(registered_at) < CYCLE_LOOK_MS || nspire_usbpad_offered() ||
      nspire_usbpad_active() || (nspire_usbms_active && nspire_usbms_active()))
    return 0;
  replug_due = 1;
  return 1;
}

/* T7: a device was on the port when the drivers registered and the port
 * hasn't been empty since (rule 3): the drive's status line asks for a
 * replug (devices_drive_status_text), as the game's message does. */
int dev_link_before_driver(void)
{
  return before_driver;
}

/* l:2807-2829: why a bus power cycle could harm a TI device on the cable
 * now, or 0. The arbiter asks with look 0 each frame while a cycle is due
 * (the cheap checks), then with look 1 once everything else says yes (the
 * fresh look, last). change_at: the arbiter's tick of the port's last
 * change that wasn't its own cycle's. */
const char *nspire_link_cycle_veto(uint32_t change_at, int look)
{
  /* l:2811-2812 */
  if (nspire_link_cable_present())
    return "a TI device (vid 0451) is on the cable";
  /* a newer change by the arbiter's clock than the observer's (a device
   * onto the wires of an adapter that stays in: the pad log's count): the
   * OS's time counts from now (later than the change: never too much) */
  if ((s32)(change_at - watch_at) > 0)
  {
    watch_at = change_at;
    watch_sleeps = nspire_os_sleeps();
  }
  /* l:2813-2814: nothing that could have seen a calculator */
  if (look || !view_read || ms_since(view_at) >= VIEW_MS)
  {
    nspire_usbpad_status(&view);
    view_read = 1;
    view_at = nspire_ticks();
  }
  if (view.started <= 0)
    return "no USB driver of NesNspire's is registered with the OS: nothing could tell a TI calculator";
  /* l:2815-2818: long enough since the change for a calculator to be seen */
  if (ms_since(change_at) < CYCLE_LOOK_MS)
    return before_driver ? BEFORE_DRIVER : "not long enough since the port changed for the OS to offer a TI calculator";
  if (nspire_os_sleeps() - watch_sleeps < CYCLE_OS_SLEEPS)
    return before_driver ? BEFORE_DRIVER : "the OS hasn't had the time since the port changed to offer the device";
  /* rule 3, for the whole connection (review-t3 B-1); past the timing that
   * would allow a cycle: the user is asked to replug it (once) */
  if (before_driver && !not_ti_device())
    return BEFORE_DRIVER;
  if (!look)
    return 0;
  /* l:2821-2827: the fresh look, last */
  if (ti_offered(&view))
  {
    ti_latch();
    return "the OS offered a TI device (vid 0451): a calculator";
  }
  return 0;
}

/* nspire_link_usb.c:1382, 1405: PocketSNES has no fast transport. */
int link_cable_fast_up(void)
{
  return 0;
}

void link_cable_fast_drop(const char *why)
{
  (void)why;
}

void dev_link_reset(void)
{
  ti_seen = 0;
  watch_counter = 0;
  watch_at = nspire_ticks();
  watch_sleeps = nspire_os_sleeps();
  before_driver = replug_due = 0;
  wires_gone_seen = nspire_padlog_wires_gone();
  by_hand = ti_behind_hub = 0;
  memset(&view, 0, sizeof(view));
  view_read = 0;
  view_at = 0;
}
