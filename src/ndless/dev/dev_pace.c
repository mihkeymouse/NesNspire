/* T5 (dev_pace.h): gpSP r18's OS-point rules. "fs:N" is gpSP 7baa00e
 * nspire_frameskip.c line N; each rule below carries its line. What is not
 * here, and why:
 *  - the per-line watch (nspire_os_watch_line, fs:1060-1076, and its arming
 *    at fs:1123-1126 with nspire_os_watching): PocketSNES has frame points
 *    only (the brief; gpsp-devices.md 6: a sleep inside the 65c816's lines
 *    is unverified with the ARM core and the on-chip SRAM code). A tick
 *    that falls between two points is taken at the next one: the key read's
 *    forced sleep (fs:1110-1115) bounds the pad's gap as in gpSP;
 *  - two reorderings that change nothing but the cost with nothing wanting
 *    the OS: osp_active looks at the wants before it reads the clock, and
 *    the frame's start reads the clock only while something wants a tick
 *    (gpSP reads it at every point). A want that comes mid-frame waits for
 *    the next frame's start, as gpSP's osp_active (its frame start seen
 *    within 3 frames) makes it wait at most that. */
#include "dev_pace.h"
#include "common.h"
#include "nspire.h"
#include "nspire_os.h"

#define OSP_USB_NEED (NSPIRE_TICK_HZ * 45 / 100000)   /* fs:978: 0.45 ms, the USB task's time a report needs */
#define OSP_WAIT_ROOM  66                        /* fs:979: nspire_os_sleep_before's room (nspire_os.c SLEEP_ROOM) */
#define OSP_LONG_TICK  (NSPIRE_TICK_HZ / 200)    /* fs:980: 5 ms: a CX II's tick; a CX's costs little to wait for */
/* PocketSNES (review-audio S8): with frame points only (no per-line watch:
 * gpSP's lines looked every ~60 us, a frame's points three times in 16.6
 * ms) a tick is taken up to OSP_POINT_NEAR away, not only 0.49-0.98 ms
 * (gpSP's window: its lines always met it), and the sound's task asks
 * from OSP_SND_EARLY (an eighth of its force at the most) before gpSP's
 * 'force' (its limit less TASK_WATCH_MS 30 ms: from ~120 ms before a 1 s
 * or 2 s limit). pace_tests: with nspire_audio's
 * forced sleep at its limit, the share of task ticks taken at the points
 * went from 25% (a hub, 1 s) and 40% (none, 2 s) to the figures there. */
#define OSP_POINT_NEAR (NSPIRE_TICK_HZ * 25 / 10000)  /* 2.5 ms */
#define OSP_SND_EARLY  (NSPIRE_TICK_HZ * 90 / 1000)   /* 90 ms */
static u32 osp_force, osp_pad_force, osp_need_at, osp_frame_at;   /* fs:981 */
static int osp_need, osp_frames;                                  /* fs:982 */
static u32 osp_snd_force, osp_snd_at;                             /* fs:985 */
static int osp_snd;                                               /* fs:986 */
static u32 osp_sleeps_n, osp_missed_n;                            /* fs:987 */

void dev_pace_reset(void)
{
  osp_force = osp_pad_force = osp_need_at = osp_frame_at = 0;
  osp_need = osp_frames = 0;
  osp_snd_force = osp_snd_at = 0;
  osp_snd = 0;
  osp_sleeps_n = osp_missed_n = 0;
}

/* fs:993-996: a pad wants the OS (its key read within 4 frames) */
static int osp_pad(u32 now, const struct dev_pace_frame *f)
{
  return osp_need && now - osp_need_at < f->frame_ticks * 4;
}

/* fs:998-1001 */
static int osp_sound(u32 now, const struct dev_pace_frame *f)
{
  return osp_snd && now - osp_snd_at < f->frame_ticks * 4;
}

/* fs:1003-1016: a game's frames run (normal pace, a timer, their start seen
 * within 3 frames: not a menu), and the tick wanted soonest of those who
 * want one (the pad's, the sound's). (PocketSNES: the wants first, so the
 * clock isn't read while nobody wants a tick.) */
static int osp_active(const struct dev_pace_frame *f)
{
  u32 now;
  if (!osp_need && !osp_snd)
    return 0;
  now = nspire_ticks();
  if (!osp_frames || !f->normal || !nspire_timer_runs() || now - osp_frame_at >= f->frame_ticks * 3)
    return 0;
  if (osp_pad(now, f))
    osp_force = osp_sound(now, f) && osp_snd_force < osp_pad_force ? osp_snd_force : osp_pad_force;
  else if (osp_sound(now, f))
    osp_force = osp_snd_force;
  else
    return 0;
  return 1;
}

/* fs:1018-1023 (no line watch to disarm) */
static void osp_sleep(void)
{
  if (nspire_os_sleep())
    osp_sleeps_n++;
}

enum { OSP_UNKNOWN = -1, OSP_AHEAD, OSP_NOW };

/* fs:1031-1058: where the tick to take stands by the OS tick's timer:
 * OSP_NOW the next tick is one to take and as near as the USB task's time
 * allows; OSP_AHEAD one is further on (*in: the most it is off);
 * OSP_UNKNOWN the timer can't be read. *next: the next tick's latest. */
static int osp_state(u32 since, u32 period, uint32_t *in, uint32_t *next)
{
  uint32_t earliest, latest, d, need;
  u32 at;

  need = nspire_os_tick_need(OSP_USB_NEED);
  d = nspire_os_tick_bracket(&earliest, &latest);
  if (!period || !need || !d)
    return OSP_UNKNOWN;
  *next = latest;
  at = since + latest;                 /* the next tick, as 'since' will read then */
  if (at < osp_force)
  {
    *in = latest + (osp_force - at + period - 1) / period * period;
    return OSP_AHEAD;
  }
  /* (gpSP: d == need; the top. The tick within ((d - 1) c, d c]: d c up to
   * OSP_POINT_NEAR, d <= tick_need(NEAR) - 2, 5 counts on a CX II: 2.45 ms) */
  if (d >= need && d + 2 <= nspire_os_tick_need(OSP_POINT_NEAR))
  {
    *in = latest;
    return OSP_NOW;
  }
  /* further than that: this one; nearer: the USB task hasn't the time
   * before it, the one after */
  *in = d > need ? latest : latest + period;
  return OSP_AHEAD;
}

/* fs:1078-1127 */
static void osp_point(int x, const struct dev_pace_frame *f)
{
  uint32_t now = nspire_ticks(), since = nspire_os_since_sleep(), tick_in, period, in = 0, next = 0;
  int st;

  st = nspire_os_next_tick_in(&tick_in, &period) ? osp_state(since, period, &in, &next) : OSP_UNKNOWN;
  if (st == OSP_UNKNOWN)
  {
    /* fs:1084-1091: the timer not read now: the glue's forced sleep */
    if (x == DEV_PACE_KEYS && osp_pad(now, f) && since >= osp_pad_force)
      osp_sleep();
    return;
  }
  if (x == DEV_PACE_KEYS)
  {
    /* fs:1094-1104: the frame's end in normal play: a tick in the wait to
     * come is the wait's */
    if (f->synced)
    {
      s32 wait = (s32)(f->next_frame + f->frame_ticks - now);
      if (wait > 0 && (s32)(next + OSP_WAIT_ROOM) <= wait)
        return;
    }
    /* fs:1105-1116: the pad's force and a tick passed (its tick came
     * untaken): now (the OS's turns never further apart than force + a
     * tick + a frame) */
    if (osp_pad(now, f) && since >= osp_pad_force + period)
    {
      osp_missed_n++;
      osp_sleep();
      return;
    }
  }
  /* fs:1117-1121 */
  if (st == OSP_NOW)
  {
    osp_sleep();
    return;
  }
  /* fs:1122-1126 arm the lines' watch: no lines here (the top) */
  (void)in;
}

/* fs:1129-1140 */
void dev_pace_point(int where, const struct dev_pace_frame *f)
{
  if (where == DEV_PACE_START)
  {
    osp_frames = 1;
    if (osp_need || osp_snd)
      osp_frame_at = nspire_ticks();   /* (PocketSNES: only while a tick is wanted, the top) */
  }
  if (osp_active(f))
    osp_point(where, f);
}

/* fs:1142-1157 */
int dev_pace_os_keys(uint32_t force, const struct dev_pace_frame *f)
{
  uint32_t tick_in, period;

  (void)nspire_os_next_tick_in(&tick_in, &period);
  osp_need = period >= OSP_LONG_TICK && nspire_os_tick_timer();
  osp_pad_force = force;
  osp_need_at = nspire_ticks();
  if (!osp_active(f))
    return 0;
  osp_point(DEV_PACE_KEYS, f);
  return osp_need;   /* (0: the sound's task's ticks only; the glue's own rule for the pad) */
}

/* fs:1159-1166 */
void dev_pace_os_none(void)
{
  osp_need = 0;
}

/* fs:1168-1183 */
int dev_pace_os_task(uint32_t force, const struct dev_pace_frame *f)
{
  uint32_t tick_in, period;

  (void)nspire_os_next_tick_in(&tick_in, &period);
  osp_snd = force && period >= OSP_LONG_TICK && nspire_os_tick_timer();
  osp_snd_force = force - (force / 8 < OSP_SND_EARLY ? force / 8 : OSP_SND_EARLY);   /* (PocketSNES: the top) */
  osp_snd_at = nspire_ticks();
  if (!osp_active(f))
    return 0;
  return osp_snd;
}

/* fs:1185-1190 */
uint32_t dev_pace_sleeps(uint32_t *missed)
{
  if (missed)
    *missed = osp_missed_n;
  return osp_sleeps_n;
}
