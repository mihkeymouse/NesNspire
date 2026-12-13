/* Pacing and frameskip: the owner's ndspire pacer (nds4nspire src/app/pacer.c, itself gpSP r19's rule), with the
 * NES's frame period and without the DS core's lookahead.
 *
 * Frames are paced against a schedule of one per NES frame (60.0988 a second): ahead of it, wait for the deadline;
 * behind, never wait, and the next deadline is still the previous one plus a period, so frames that end early pay
 * back the time late ones took. The debt is bounded (PACER_DEBT_FP). Times in 32768 Hz ticks.
 *
 * Which frames are drawn (automatic, the default):
 *  1. Below 60 game frames a second the game's speed comes first, but a picture is left out only when its frame
 *     starts half a frame or more behind the schedule (PACER_LATE_SKIP), one at a time, so only as many as the
 *     shortfall needs; never more than the floor in a row (p->floor: one picture in floor + 1 at the least).
 *  2. From 60 up the pictures come first: normal play draws every frame (nothing is late); fast forward draws a
 *     picture each period (a slot, about 60 a second) and runs as many game frames between them as the rest of the
 *     time holds.
 *  3. Where 60 pictures would hold the game under 60, fast forward keeps a clock at full speed (the schedule, at most
 *     a frame ahead of now) and leaves a picture out by rule 1 against it.
 * Off (manual 1) draws every frame (the game slows if it must). Manual N (2..10) draws one frame in N. */
#ifndef APP_PACER_H
#define APP_PACER_H
#include <stdint.h>

#define PACER_MAX_SKIP 10   /* manual: one frame in 10 at most (the setting frameskip 0..10) */
/* 32768 ticks a second (nes_platform.h's plat_ticks) */
#define TICK_HZ 32768u
/* One NES frame in ticks, 16.16: 32768 / 60.0988 Hz (the NTSC PPU: 5.369318 MHz a pixel, 341 x 262 - 0.5
 * pixels a frame) = 545.24 ticks. */
#define PACER_FRAME_TICKS_FP 35732546u
#define PACER_FRAME_TICKS (PACER_FRAME_TICKS_FP >> 16)   /* 545 */
/* gpSP LATE_SKIP (FRAME_TICKS / 2): a picture is left out when its frame starts this far behind its time (8.3 ms) */
#define PACER_LATE_SKIP (PACER_FRAME_TICKS / 2)
/* The most the pacer stays behind its schedule, 16.16 ticks: two periods (1090.47 ticks, 33.28 ms).
 * Two because (1) the pacer before kept a debt up to 1093 ticks and forgave it whole at 1094, so the longest run of
 * frames back to back that sound and game timing can see stays what it was (1095 ticks against 1093); (2) a game
 * whose picture takes n frames, one heavy
 * and n - 1 light, fits its cycle when the heavy frame's overrun (at most (n - 1) periods) is carried: one period
 * for a 30 Hz game, two for a 20 Hz one; (3) the USB sound ring takes it (primed to 60 ms, dropping past 200 ms:
 * 33.4 ms more fits). A game slower than full speed stays two periods behind, so rule 1 holds it at its floor. */
#define PACER_DEBT_FP (2u * PACER_FRAME_TICKS_FP)
/* The floor's default and range: one picture in 2 at the least by default (the owner's own gpSP setting). */
#define PACER_FLOOR_DEFAULT 1
#define PACER_FLOOR_MAX 9
/* gpSP FF_MARGIN: 2 ms to spare before a fast forward picture's slot */
#define PACER_FF_MARGIN 66u

typedef struct {
    int manual;              /* the setting: 0 auto, 1 off (every frame drawn), 2..10 draw 1 of n */
    int floor;               /* auto: the most pictures left out in a row (1..PACER_FLOOR_MAX) */
    int sound;               /* USB sound plays (app.c, each frame): off is then auto with a floor of 1 */
    int ff;                  /* fast forward (pacer_set_ff) */
    int n;                   /* the 1/n in force, for the HUD and the log: manual's n (off: 1); 0 when automatic */
    int draw;                /* the decision for the next frame (pacer_draw_next) */
    int skipped;             /* frames not drawn since the last drawn one */
    int32_t late;            /* the next frame's start against its time at the last pacer_frame (ticks; > 0 behind) */
    uint32_t last_tick;      /* the frame's release (its cost is measured from here) */
    uint32_t deadline, deadline_frac;   /* when the next frame is due: ticks + 16-bit fraction */
    int started;
    /* measured costs (ticks 8.8, the mean of the first 8, then an eighth of each new one): a frame not drawn, a drawn one, and how far
     * frames fall from them (the mean distance); for the lookahead and fast forward's slots */
    uint32_t cost_skip, cost_drawn, spread;
    uint8_t n_skip, n_drawn, n_spread;   /* how many measured (up to 8: the mean until then) */
    /* fast forward: the next picture's slot, more to spare after a late one (gpSP ff_late_margin, 8.8), frames left
     * out since the last picture, the wait for the LCD before this frame's picture (not the frame's cost) */
    uint32_t ff_slot, ff_late_margin, ff_waited;
    int ff_slot_known, ff_skips;
    /* totals since pacer_init (the log at the game's end): frames, drawn ones, their ticks (pauses resync covered left
     * out) */
    uint32_t tot_frames, tot_drawn;
    uint64_t tot_ticks;
    /* HUD counters over the last second */
    uint32_t hud_t0, hud_frames, hud_drawn;
    int hud_speed, hud_fps10;   /* emulated speed in %, shown pictures a second x 10 */
} pacer_t;

void pacer_init(pacer_t *p, int manual);
/* Called once per emulated frame at vblank, after it was presented (drawn = 1) or not. now = ticks after the
 * frame's work. Returns the tick to wait until (equal to now = no wait; always now in fast forward). Decides the next
 * frame (pacer_draw_next). */
uint32_t pacer_frame(pacer_t *p, int drawn, uint32_t now);
/* 1 when the next frame should be drawn (call after pacer_frame). */
int pacer_draw_next(const pacer_t *p);
/* After a pause (menu, list): forget the deadline so no wait or burst follows. */
void pacer_resync(pacer_t *p, uint32_t now);
/* Fast forward on or off (the key): a new count, as gpSP's nspire_reset_timing after the toggle. */
void pacer_set_ff(pacer_t *p, int on, uint32_t now);
/* Fast forward: the ticks the present waited for the LCD to take the last picture (platform_flip_wait), before this
 * frame's pacer_frame: idle time, not the frame's cost. */
void pacer_ff_waited(pacer_t *p, uint32_t ticks);
#endif
