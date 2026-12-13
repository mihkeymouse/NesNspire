/* Pacing and frameskip (pacer.h), from the owner's ndspire: gpSP r19's rule (r19/gpsp nspire_frameskip.c nspire_frameskip_begin_frame,
 * fast_forward_draw, fast_forward_shown). Integer only: one 64-bit divide a second for the HUD, none per frame. */
#include <string.h>
#include "pacer.h"

void pacer_init(pacer_t *p, int manual)
{
    memset(p, 0, sizeof *p);
    p->manual = manual;
    p->floor = PACER_FLOOR_DEFAULT;
    p->n = manual;
    p->draw = 1;
    p->hud_speed = -1;
}

void pacer_resync(pacer_t *p, uint32_t now)
{
    p->last_tick = now;
    p->started = 0;
    p->skipped = 0;
    p->ff_slot_known = 0;
    p->ff_skips = 0;
    p->ff_waited = 0;
    p->hud_t0 = now;
    p->hud_frames = p->hud_drawn = 0;
}

void pacer_set_ff(pacer_t *p, int on, uint32_t now)
{
    p->ff = on != 0;
    pacer_resync(p, now);
    p->draw = 1;
}

void pacer_ff_waited(pacer_t *p, uint32_t ticks) { p->ff_waited += ticks; }

/* automatic's rule applies: the setting Auto, or Off while USB sound plays (gpSP skip_for_sound) */
static int is_auto(const pacer_t *p) { return !p->manual || (p->manual == 1 && p->sound); }

static int floor_of(const pacer_t *p)
{
    if (p->manual == 1) return 1;   /* (Off with sound: one in 2 at the least) */
    return p->floor < 1 ? 1 : p->floor > PACER_FLOOR_MAX ? PACER_FLOOR_MAX : p->floor;
}

/* gpSP fast_forward_draw: a slot each period (manual N: each N periods, and never sooner than its pattern; gpSP
 * draws such a picture a period ahead of its slot to flip it there, which needs its LCD lock). A frame is drawn when
 * skipping it would make the next picture late for its slot (the next frame, after this one's time as a skipped
 * frame, ends after the slot less FF_MARGIN, by the measured costs with twice their spread and the late margin to
 * spare); every frame when a drawn one takes a period. Rule 3 (automatic): a picture that would come gives way when
 * the game is LATE_SKIP behind its clock at full speed, at most the floor in a row. */
static int ff_draw(const pacer_t *p, uint32_t now, int autom)
{
    int cycle = p->manual >= 2 ? p->manual : 1, draw;
    if (cycle > 1 && p->skipped + 1 < cycle) return 0;   /* normal play would skip it */
    uint32_t drawn = p->cost_drawn >> 8;
    if (!p->ff_slot_known || !p->cost_drawn || drawn >= PACER_FRAME_TICKS) draw = 1;
    else {
        /* a skipped frame's cost: measured, else half a drawn one (gpSP: the drawn one less twice the picture's) */
        uint32_t skip = p->cost_skip ? p->cost_skip >> 8 : drawn / 2;
        uint32_t t = now + skip + drawn + (p->spread >> 7) + (p->ff_late_margin >> 8);
        if (drawn + PACER_FF_MARGIN >= PACER_FRAME_TICKS) t += p->spread >> 8;
        draw = (int32_t) (t - (p->ff_slot - PACER_FF_MARGIN)) > 0;
    }
    if (draw && autom && p->late >= (int32_t) PACER_LATE_SKIP && p->skipped < floor_of(p)) draw = 0;
    return draw;
}

/* gpSP's lcd_picture_misses without its LCD lock: a late frame's picture is drawn all the same while drawn frames
 * fit a period with FF_MARGIN to spare (measured) and it is less than a period behind: the frames after it pay the
 * time back (the schedule's debt), as gpSP's pictures after an OS sleep do with a refresh in hand. Without it, an OS
 * sleep inside a frame (up to 10-11.5 ms with USB sound: an OS tick and its own time) left the next picture out at
 * full speed: 1 in 2 in fe_sound's mixing run, 59.9 fps and 42 pictures (gpSP r19-pace's "47 pictures at 60 frames"). */
static int catches_up(const pacer_t *p)
{
    return p->n_drawn >= 8 && (p->cost_drawn >> 8) + PACER_FF_MARGIN < PACER_FRAME_TICKS &&
           p->late < (int32_t) PACER_FRAME_TICKS;
}

/* A picture is left out for the time it gives back: where frames left out were measured to cost about what drawn
 * ones do (within 1 ms), it gives none, and is drawn. (fe_sound's mixing run on the PC: every frame a period, set by
 * the sound's OS time, 400 ticks behind for good after one burst: rule 1 alone left out 1 in 2 for nothing.) Until
 * 8 of each are measured, rule 1 alone. */
static int skip_saves(const pacer_t *p)
{
    return p->n_skip < 8 || p->n_drawn < 8 || p->cost_skip + (PACER_FF_MARGIN << 7) < p->cost_drawn;
}

static int decide(const pacer_t *p, uint32_t now)
{
    int autom = is_auto(p);
    if (p->ff) return ff_draw(p, now, autom);
    /* rule 1: left out only when this frame starts LATE_SKIP or more behind its time, at most the floor in a row */
    if (autom) return p->late < (int32_t) PACER_LATE_SKIP || p->skipped >= floor_of(p) || catches_up(p) || !skip_saves(p);
    if (p->manual <= 1) return 1;
    return p->skipped + 1 >= p->manual;
}

/* gpSP fast_forward_shown: a picture went out now; the next one's slot. A late one after frames left out for it
 * (more than half a period past its slot) makes the next ones keep more to spare, for a while. */
static void ff_shown(pacer_t *p, uint32_t now)
{
    uint32_t cycle = p->manual >= 2 ? (uint32_t) p->manual : 1;
    if (p->ff_slot_known && p->ff_skips && (int32_t) (now - p->ff_slot) > (int32_t) (PACER_FRAME_TICKS / 2)) {
        p->ff_late_margin += PACER_FF_MARGIN << 8;
        if (p->ff_late_margin > PACER_FF_MARGIN << 10) p->ff_late_margin = PACER_FF_MARGIN << 10;
    } else
        p->ff_late_margin -= p->ff_late_margin >> 5;
    p->ff_skips = 0;
    p->ff_slot = now + cycle * PACER_FRAME_TICKS;
    p->ff_slot_known = 1;
}

/* The schedule and the next frame's decision (pacer_frame without the measures; pacer_draw_ahead runs it on a copy). */
static uint32_t step(pacer_t *p, int drawn, uint32_t now)
{
    int first = !p->started;
    if (first) {
        p->started = 1;
        p->deadline = now;
        p->deadline_frac = 0;
        p->hud_t0 = now;
        p->hud_frames = p->hud_drawn = 0;
    }
    p->skipped = drawn ? 0 : p->skipped + 1;
    if (p->ff) {
        if (drawn) ff_shown(p, now);
        else p->ff_skips++;
    }

    /* the schedule, one frame per 545.24 ticks: the next deadline is the previous one plus a period, late
     * or not. Ahead of it: wait for it. Behind: no wait, so a frame that ends early pays back what a late one cost
     * instead of waiting out its own period. The debt (now past the deadline) is capped at PACER_DEBT_FP: behind by
     * more, the deadline moves up to now minus the bound. The deadline is a tick (wrapping, compared as a signed
     * difference) plus a 16-bit fraction. Fast forward never waits; the schedule is then rule 3's clock at full
     * speed, at most a frame ahead of now (gpSP ff_full_due: time to spare is not banked). */
    if (!first) {   /* the first frame after a start is due now */
        uint32_t s = PACER_FRAME_TICKS_FP + p->deadline_frac;
        p->deadline += s >> 16;
        p->deadline_frac = s & 0xFFFF;
    }
    int64_t debt = (int64_t) (int32_t) (now - p->deadline) * 65536 - p->deadline_frac;   /* 16.16 ticks */
    if (debt > (int64_t) PACER_DEBT_FP) {
        uint32_t lo = PACER_DEBT_FP & 0xFFFF;   /* deadline = now - the bound, to the 16-bit fraction */
        p->deadline = now - (PACER_DEBT_FP >> 16) - (lo != 0);
        p->deadline_frac = (0x10000 - lo) & 0xFFFF;
    } else if (p->ff && debt < -(int64_t) PACER_FRAME_TICKS_FP) {
        p->deadline = now + PACER_FRAME_TICKS;
        p->deadline_frac = 0;
    }
    p->late = (int32_t) (now - p->deadline);
    uint32_t target = p->ff || (int32_t) (p->deadline - now) <= 0 ? now : p->deadline;
    p->last_tick = target;
    p->draw = decide(p, now);
    p->n = is_auto(p) ? 0 : p->manual;
    return target;
}

/* the mean of the first 8, then an eighth of each new one (a first frame unlike the rest fades at once) */
static void avg(uint32_t *a, uint8_t *n, uint32_t v)
{
    if (*n < 8) { *a = (uint32_t) (((uint64_t) *a * *n + v) / (*n + 1u)); (*n)++; }
    else *a = *a - (*a >> 3) + (v >> 3);
}

uint32_t pacer_frame(pacer_t *p, int drawn, uint32_t now)
{
    if (p->started) {
        p->tot_ticks += now - p->last_tick;
        /* this frame's cost from its release, the wait for the LCD (fast forward) left out; a pause that resync
         * missed (a state saved...) is no cost */
        uint32_t dt = now - p->last_tick;
        dt -= p->ff_waited < dt ? p->ff_waited : dt;
        if (dt > TICK_HZ) dt = TICK_HZ;   /* (the pacer before's bound: a second) */
        uint32_t s = dt << 8, *c = drawn ? &p->cost_drawn : &p->cost_skip;
        uint8_t *n = drawn ? &p->n_drawn : &p->n_skip;
        if (*n) avg(&p->spread, &p->n_spread, (s > *c ? s - *c : *c - s) + 1);
        avg(c, n, s);
    }
    p->ff_waited = 0;
    uint32_t target = step(p, drawn, now);
    p->tot_ticks += target - now;

    /* the HUD: emulated speed and shown pictures over about a second; the totals */
    p->tot_frames++;
    p->tot_drawn += drawn != 0;
    p->hud_frames++;
    p->hud_drawn += drawn != 0;
    uint32_t el = now - p->hud_t0;
    if (el >= TICK_HZ) {
        p->hud_speed = (int) (((uint64_t) p->hud_frames * PACER_FRAME_TICKS_FP * 100 / el) >> 16);
        p->hud_fps10 = (int) ((uint64_t) p->hud_drawn * 10 * TICK_HZ / el);
        p->hud_t0 = now;
        p->hud_frames = p->hud_drawn = 0;
    }
    return target;
}

int pacer_draw_next(const pacer_t *p) { return p->draw; }
