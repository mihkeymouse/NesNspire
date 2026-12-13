/* nspire-bt profiles: the game's sound on its way to the A2DP sink. Pure
 * (no BTstack): time comes in as ms, so tests/profiles/test_audio.c runs it
 * on virtual time.
 *
 *   gpSP (65536 Hz stereo, one GBA frame's worth per call)
 *     -> nbt_audio_write (int16 pairs) or nbt_audio_write_mix (gpSP's mixer
 *        read in place: 12-bit samples clamped and times 16, cleared):
 *        one pass, the resampler (linear, Q16: nspire-usbaudio pcm.c's
 *        rs_run, the one gpSP's USB sound uses) in registers at the rate
 *        control's factor, straight into
 *     -> the ring of stereo frames at the link's rate (44.1 / 48 kHz)
 *     -> nbt_audio_pull, block by block as the media clock says
 *        (nbt_audio_due_blocks) -> SBC (nbt_a2dp.c) -> the air
 *
 * Rate control: gpSP nspire_audio.c rate_update(), the same constants, per
 * write (= per GBA frame: gpSP writes each frame's sound in one call since
 * bt10; bt9's glue wrote it in 512-frame chunks, three "writes" a frame):
 *   - normal speed: factor = 1 + clamp(Kp * e + I, +-0.2%), I += Ki * e,
 *     where e is the ring's fill (averaged) against the target; moves at
 *     most 0.01% a write: the pitch stays steady, the ring is held by the
 *     slow drift term. bt10: more than half the target off (a burst of the
 *     game's catch-up frames, a stall), a catch-up term of up to 1.5% on
 *     top, the factor moving 0.05% a write (no write is left out for it).
 *   - slow game: input below 97% of its nominal rate for 2 s (120 writes),
 *     or 8 writes with the ring under half: the factor follows the game's
 *     speed (0.5% a write), the pitch with it; back at 99% for 2 s: back.
 *   - fast forward: the factor tracks the game's measured speed (up to
 *     16x) with a proportional fill correction, so the sound speeds up with
 *     the game as gpSP's USB sound does.
 *   The game's speed is the input rate measured over the last writes
 *   against in_rate (the ms clock), not GBA frame times: the BT side gets
 *   samples, not frames.
 *   - a write the ring can't hold (it is about to overflow: a link that
 *     takes nothing) is left out whole (a splice: faded, the resampler
 *     keeps its phase; counted as a trim). bt9 left a write out each time
 *     the ring was 3 frames' sound over its target 3 writes running.
 * Underrun: the block takes what the ring has, fades from the last frame to
 * zero over NBT_FADE frames, then silence; the ring must hold its target
 * again before playing resumes, with a NBT_FADE fade-in. No clicks, no
 * pitch change. Pause (mode 0): the ring is emptied; the consumer fades out
 * and plays silence (the sink's clock keeps running, as gpSP's USB sound
 * keeps the device's).
 * Media clock: frames due = (now - t0) * rate + lead; produced frames
 * advance it; a backlog beyond max_backlog (the caller away: a file write)
 * is dropped (late) instead of sent in a burst the sink would overflow on.
 * The frame count is 64-bit and t0 never moves: (now - t0) wraps after 49
 * days of one stream, nothing before (a rebase of a 32-bit count once lost
 * the clock for good when it came after a late poll).
 */
#include <string.h>
#include "nbt_internal.h"

/* ---- resampler: nspire-usbaudio-gpsp src/pcm.c's (same owner, 726d504) ---- */

void nbt_rs_init(struct nbt_resampler *r, uint32_t in_rate, uint32_t out_rate)
{
    uint32_t q, rem, frac = 0, i;

    memset(r, 0, sizeof *r);
    if (!in_rate || !out_rate)
        in_rate = out_rate = 1;
    q = in_rate / out_rate;
    rem = in_rate % out_rate;
    for (i = 0; i < 16; i++) {              /* long division, one bit at a time */
        rem <<= 1;
        frac <<= 1;
        if (rem >= out_rate) {
            rem -= out_rate;
            frac |= 1;
        }
    }
    r->step = (q << 16) | frac;
    if (!r->step)
        r->step = 1;
}

/* ---- rate control constants: gpSP nspire_audio.c ---- */
#define RC_ONE NBT_RC_ONE
#define RC_MIN (RC_ONE / 4)
#define RC_MAX (RC_ONE * 102 / 100)
#define RC_MAX_FF (RC_ONE * 16)
#define RC_DRIFT 131                /* +-0.2% */
#define RC_KP 33                    /* 0.05% at a fill error of the whole target */
#define RC_KI 1
#define RC_STEP_FULL 7              /* 0.01% a write */
#define RC_STEP_SLOW 328            /* 0.5% a write */
#define RC_SLOW_IN (RC_ONE * 97 / 100)
#define RC_SLOW_OUT (RC_ONE * 99 / 100)
#define RC_HOLD 120                 /* writes (2 s at 60 a second) */
#define SPEED_MIN_MS 100            /* the window must span this much to measure */
#define SPEED_MIN_MS_FF 40          /* (fast forward: seed the factor sooner) */
/* bt10 (the owner's r16 run: "the audio cuts out often", trims=2121): a
 * fill far off the target is brought back by the pitch, not by leaving a
 * frame's sound out. Beyond half the target off, a catch-up term of up to
 * 1.5% (at a whole target off and more) on top of the drift term, the
 * factor moving 0.05% a write toward it (a glide of 3% a second at most:
 * heard as nothing on game music, against the 17 ms hole and its fades a
 * splice made). A splice is left only for a ring about to overflow. */
#define RC_CATCH 983                /* 1.5% */
#define RC_STEP_CATCH 33            /* 0.05% a write */

static int32_t clamp32(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static uint32_t ms_frames(uint32_t rate, uint32_t ms)
{
    return (uint32_t) ((uint64_t) rate * ms / 1000u);
}

void nbt_audio_set_latency(struct nbt_audio *a, unsigned latency_ms)
{
    unsigned lead_ms, ring_ms;
    if (latency_ms < 60)
        latency_ms = 60;
    if (latency_ms > 300)
        latency_ms = 300;
    lead_ms = latency_ms * 3 / 10;          /* 100 -> 30 ms sent ahead, 70 in the ring */
    ring_ms = latency_ms - lead_ms;
    a->lead_frames = ms_frames(a->out_rate, lead_ms) + a->lead_extra;
    a->target_frames = ms_frames(a->out_rate, ring_ms);
    if (a->target_frames > NBT_RING_FRAMES * 3 / 4)
        a->target_frames = NBT_RING_FRAMES * 3 / 4;
    a->max_backlog = a->lead_frames + ms_frames(a->out_rate, 120);
}

void nbt_audio_set_lead_extra(struct nbt_audio *a, unsigned frames, unsigned latency_ms)
{
    a->lead_extra = frames;
    nbt_audio_set_latency(a, latency_ms);
}

void nbt_audio_init(struct nbt_audio *a, uint32_t in_rate, uint32_t out_rate, uint8_t channels,
                    unsigned latency_ms)
{
    memset(a, 0, sizeof *a);
    a->in_rate = in_rate ? in_rate : NSPIRE_BT_AUDIO_RATE_IN;
    a->out_rate = out_rate ? out_rate : 44100;
    a->channels = channels == 1 ? 1 : 2;
    a->volume = 256;
    nbt_rs_init(&a->rs, a->in_rate, a->out_rate);
    a->base_step = a->rs.step;
    a->rc_speed = a->rc_game = RC_ONE;
    nbt_audio_set_latency(a, latency_ms);
}

void nbt_audio_reset(struct nbt_audio *a)
{
    a->rd = a->wr;                          /* (single task: no race) */
    if (a->playing)
        a->fade_out = NBT_FADE;             /* the consumer fades the last frame out */
    a->playing = 0;
    a->xfade = 0;
    a->rc_fill_valid = 0;
    a->win_n = 0;
    a->rs.primed = 0;
}

unsigned nbt_audio_ring_used(const struct nbt_audio *a)
{
    return a->wr - a->rd;
}

void nbt_audio_set_mode(struct nbt_audio *a, int mode)
{
    if (mode == a->mode)
        return;
    if (!mode) {
        nbt_audio_reset(a);                 /* the consumer fades out, then silence */
    } else if (a->mode) {
        /* normal <-> fast forward: the ring plays on; the speed estimate
         * starts over for the new pace (gpSP frame_begin). */
        a->win_n = 0;
        a->ff_seeded = 0;
        if (mode == 1) {
            a->rc_slow = 0;
            a->rc_speed = (uint32_t) clamp32(RC_ONE + a->rc_i, RC_MIN, RC_MAX);
        }
    } else {
        /* from a pause (a menu): the speed estimate starts over; back to
         * normal speed, the factor too: a fast forward's (up to 16x) does
         * not come back with it (bt10 review: 10 s of sped-up sound, 30
         * underruns, as it glided back 0.5% a write) */
        a->win_n = 0;
        a->ff_seeded = 0;
        if (mode == 1 && ((int32_t) a->rc_speed > RC_MAX || (int32_t) a->rc_speed < RC_MIN)) {
            a->rc_slow = 0;
            a->rc_speed = (uint32_t) clamp32(RC_ONE + a->rc_i, RC_MIN, RC_MAX);
            a->rs.step = (uint32_t) ((uint64_t) a->base_step * a->rc_speed / RC_ONE);
        }
    }
    a->mode = mode;
}

/* The input's speed against in_rate, Q16; 0 = not measurable yet. */
static uint32_t input_speed(struct nbt_audio *a, uint32_t now)
{
    unsigned n = a->win_n < NBT_RC_WIN ? a->win_n : NBT_RC_WIN, oldest;
    uint32_t span, frames;
    uint64_t v;

    if (n < 2)
        return 0;
    oldest = (a->win_n - n) % NBT_RC_WIN;
    span = now - a->win_t[oldest];
    if (span < (a->mode > 1 ? SPEED_MIN_MS_FF : SPEED_MIN_MS))
        return 0;
    frames = a->in_total - a->win_f[oldest];
    v = (uint64_t) frames * 1000u * RC_ONE / ((uint64_t) span * a->in_rate);
    return v > RC_MAX_FF ? RC_MAX_FF : (uint32_t) v;
}

static uint64_t clock_frames(const struct nbt_audio *a, uint32_t now);

/* bt10 review: frames dropped from the ring's head (the oldest, not played
 * yet): the media clock's late skip (a link that took nothing past the
 * backlog limit while the game wrote on: its backlog in the ring is the
 * skipped time) and a fill twice the target (the bounded trim below). The
 * next frames played cross-fade from the last one played (NBT_FADE frames:
 * no click whether the sink plays the gap or joins the packets). */
static void drop_head(struct nbt_audio *a, uint32_t n)
{
    uint32_t used = nbt_audio_ring_used(a), i;
    if (n > used)
        n = used;
    if (!n)
        return;
    if (a->playing && !a->fade_in) {
        /* the cross-fade's old side: what would have played (the frames
         * from the head on, the dropped ones first), faded out as the new
         * side fades in: no step, no frozen sample */
        for (i = 0; i < NBT_FADE; i++) {
            uint32_t at = (a->rd + i) & (NBT_RING_FRAMES - 1);
            a->xold[2 * i] = i < used ? a->ring[2 * at] : 0;
            a->xold[2 * i + 1] = i < used ? a->ring[2 * at + 1] : 0;
        }
        a->xfade = NBT_FADE;
    }
    a->rd += n;
    a->head_dropped += n;
}

/* gpSP rate_update(), one call a write (a GBA frame's sound): returns 1 to
 * leave this write's sound out (the ring about to overflow). */
static int rate_update(struct nbt_audio *a, uint32_t now, uint32_t level, unsigned frames)
{
    int32_t e = 0, target, step;
    uint32_t sp = input_speed(a, now), t = a->target_frames, out_frames;
    int ff = a->mode > 1, high;

    if (a->playing) {
        a->rc_fill = a->rc_fill_valid ? a->rc_fill + (((int32_t) (level << 4) - (int32_t) a->rc_fill) >> 3)
                                      : level << 4;
        a->rc_fill_valid = 1;
    }
    if (a->rc_fill_valid && t) {
        int64_t t16 = (int64_t) t << 4;
        e = clamp32((int32_t) (((int64_t) a->rc_fill - t16) * RC_ONE / t16), -4 * RC_ONE, 4 * RC_ONE);
        a->rc_i = clamp32(a->rc_i + (int32_t) ((int64_t) clamp32(e, -RC_ONE, RC_ONE) * RC_KI / RC_ONE),
                          -RC_DRIFT, RC_DRIFT);
    }
    if (ff) {
        int32_t corr, diff;
        if (sp) {
            if (!a->ff_seeded) {
                a->rc_game = sp;
                a->ff_seeded = 1;
            } else {
                a->rc_game = (uint32_t) ((int32_t) a->rc_game + (((int32_t) sp - (int32_t) a->rc_game) >> 3));
            }
        } else if (!a->ff_seeded) {
            a->rc_game = a->rc_speed;
        }
        corr = a->rc_fill_valid ? clamp32(clamp32(e, -RC_ONE, RC_ONE) / 5, -RC_ONE / 5, RC_ONE / 3) : 0;
        target = clamp32((int32_t) ((int64_t) a->rc_game * (RC_ONE + corr) / RC_ONE), RC_MIN, RC_MAX_FF);
        diff = target - (int32_t) a->rc_speed;
        if (diff < 0)
            diff = -diff;
        step = diff / 4;
        if (step < RC_STEP_FULL)
            step = RC_STEP_FULL;
    } else {
        int32_t ec = clamp32(e, -RC_ONE, RC_ONE);
        if (sp) {
            if (!a->rc_slow) {
                a->rc_hold = sp < RC_SLOW_IN ? (uint16_t) (a->rc_hold + 1) : 0;
                if (a->rc_hold >= RC_HOLD || (a->rc_hold >= 8 && e < -RC_ONE / 2)) {
                    a->rc_slow = 1;
                    a->rc_hold = 0;
                    a->rc_game = sp;
                }
            } else {
                a->rc_game = (uint32_t) ((int32_t) a->rc_game + (((int32_t) sp - (int32_t) a->rc_game) >> 5));
                a->rc_hold = sp >= RC_SLOW_OUT ? (uint16_t) (a->rc_hold + 1) : 0;
                if (a->rc_hold >= RC_HOLD) {
                    a->rc_slow = 0;
                    a->rc_hold = 0;
                }
            }
        }
        if (a->rc_slow) {
            target = (int32_t) ((int64_t) a->rc_game * (RC_ONE + clamp32(ec / 50, -RC_ONE / 50, RC_ONE / 50)) / RC_ONE);
            step = RC_STEP_SLOW;
        } else {
            int32_t catch_up = 0;
            if (e > RC_ONE / 2 || e < -RC_ONE / 2) {
                /* far off: the catch-up term, 0 at half the target off, RC_CATCH at a whole target */
                int32_t over = e > 0 ? e - RC_ONE / 2 : e + RC_ONE / 2;
                catch_up = clamp32((int32_t) ((int64_t) over * RC_CATCH * 2 / RC_ONE), -RC_CATCH, RC_CATCH);
            }
            target = RC_ONE + clamp32((int32_t) ((int64_t) ec * RC_KP / RC_ONE) + a->rc_i, -RC_DRIFT, RC_DRIFT) +
                     catch_up;
            step = (int32_t) a->rc_speed > RC_ONE + RC_DRIFT + RC_CATCH ||
                   (int32_t) a->rc_speed < RC_ONE - RC_DRIFT - RC_CATCH ? RC_STEP_SLOW
                 : catch_up || (int32_t) a->rc_speed > RC_ONE + RC_DRIFT ||
                   (int32_t) a->rc_speed < RC_ONE - RC_DRIFT ? RC_STEP_CATCH : RC_STEP_FULL;
        }
        target = clamp32(target, RC_MIN, RC_MAX);
    }
    a->rc_speed = (uint32_t) clamp32(target, (int32_t) a->rc_speed - step, (int32_t) a->rc_speed + step);
    a->rs.step = (uint32_t) ((uint64_t) a->base_step * a->rc_speed / RC_ONE);
    if (!a->rs.step)
        a->rs.step = 1;
    /* twice the target and 3 frames' sound over it, 3 writes running (a
     * backlog the catch-up would take half a minute on): back to the target
     * at once, from the head (one cut, cross-faded). What the media clock
     * has due and not pulled yet (a link that takes nothing now: the late
     * skips are its) is not over: it goes as soon as the link takes again. */
    {
        uint32_t backlog = 0, excess;
        if (a->clock_running) {
            uint64_t due = clock_frames(a, now) + a->lead_frames;
            backlog = due > a->sent ? (uint32_t) (due - a->sent) : 0;
        }
        excess = level > t + backlog ? level - t - backlog : 0;
        high = !ff && a->playing && excess > t + 3 * ms_frames(a->out_rate, 17);
        a->rc_hold_high = high ? (uint8_t) (a->rc_hold_high + 1) : 0;
        if (a->rc_hold_high >= 3) {
            a->rc_hold_high = 0;
            a->trims++;
            drop_head(a, excess);
            level -= excess;
        }
    }
    /* the ring about to overflow (the consumer stopped taking: a link that
     * takes nothing, gpSP's pacing gone wrong): this write is left out
     * whole rather than cut where the ring ends (a splice, faded) */
    out_frames = (uint32_t) ((uint64_t) frames * RC_ONE / a->rs.step) + 2;
    if (level + out_frames > NBT_RING_FRAMES - 64) {
        a->trims++;
        return 1;
    }
    return 0;
}

/* A splice (a write left out) without a click: the ring's last frames fade
 * out and the next written ones fade in (a 3 ms dip instead of a step). */
static void splice_fade(struct nbt_audio *a)
{
    unsigned used = nbt_audio_ring_used(a), n = used < NBT_FADE ? used : NBT_FADE, i;
    for (i = 0; i < n; i++) {
        uint32_t w = (a->wr - n + i) & (NBT_RING_FRAMES - 1);
        int32_t g = (int32_t) (n - i);
        a->ring[2 * w] = (int16_t) (a->ring[2 * w] * g / (int32_t) (n + 1));
        a->ring[2 * w + 1] = (int16_t) (a->ring[2 * w + 1] * g / (int32_t) (n + 1));
    }
    a->wfade = NBT_FADE;
}

/* ---- the producer's loop: the resampler in registers, straight into the ring ----
 * (bt10: the 3 passes it was, gpSP's sound_read_samples copy, a resampler
 * (pcm.c's rs_run) into a buffer and that buffer's copy into the ring with a
 * fade test each frame, cost 159 K cycles a GBA frame on the CX II
 * (tests/bt/btbench.py, gpSP); now one, as gpSP's USB sound since speed9a
 * (nspire_audio_mix.h).) The arithmetic is pcm.c's rs_run's: linear, Q16
 * phase, out = prev + ((cur - prev) * (phase >> 1) >> 15); prev and
 * cur - prev in registers. The input
 * is int16 pairs (nspire_bt_audio_write) or gpSP's mixer words, L | R << 16
 * of 12-bit samples, clamped and times 16 as sound_read_samples does, read
 * and cleared in place (nspire_bt_audio_write_mix). Returns 1 when the
 * output span is full with a frame due, 0 when the input is used up. */
struct rs_regs {
    uint32_t phase, step;
    int32_t pl, pr, dl, dr;
};

static inline int32_t mix_in(int32_t v)     /* sound_read_samples's sample: 12 bits, times 16 */
{
    if ((v >> 11) != (v >> 31))
        v = (v >> 31) ^ 2047;
    return v * 16;
}

static int __attribute__((noinline)) run_s16(struct rs_regs *m, const int16_t **pin, const int16_t *in_end,
                                             uint32_t **pout, uint32_t *out_end)
{
    const int16_t *in = *pin;
    uint32_t *out = *pout, phase = m->phase, step = m->step;
    int32_t pl = m->pl, pr = m->pr, dl = m->dl, dr = m->dr;
    int full;
    for (;;) {
        while (phase >= 0x10000u) {
            int32_t cl, cr;
            if (in == in_end) {
                full = 0;
                goto done;
            }
            cl = in[0];
            cr = in[1];
            in += 2;
            pl += dl;
            pr += dr;
            dl = cl - pl;
            dr = cr - pr;
            phase -= 0x10000u;
        }
        do {
            int32_t f;
            if (out == out_end) {
                full = 1;
                goto done;
            }
            f = (int32_t) (phase >> 1);
            *out++ = (uint16_t) (pl + ((dl * f) >> 15)) | (uint32_t) (pr + ((dr * f) >> 15)) << 16;
            phase += step;
        } while (phase < 0x10000u);
    }
done:
    *pin = in;
    *pout = out;
    m->phase = phase;
    m->pl = pl;
    m->pr = pr;
    m->dl = dl;
    m->dr = dr;
    return full;
}

static inline __attribute__((always_inline)) int run_mix_t(struct rs_regs *m, uint32_t **pin, uint32_t *in_end,
                                                            uint32_t **pout, uint32_t *out_end, const int clear,
                                                            const int mono)
{
    uint32_t *in = *pin, *out = *pout, phase = m->phase, step = m->step;
    int32_t pl = m->pl, pr = m->pr, dl = m->dl, dr = m->dr;
    int full;
    for (;;) {
        while (phase >= 0x10000u) {
            uint32_t w;
            int32_t cl, cr;
            if (in == in_end) {
                full = 0;
                goto done;
            }
            w = *in;
            if (clear)
                *in = 0;
            in++;
            pl += dl;
            pr += dr;
            if (__builtin_expect(((w + 0x800u) & 0xF000u) | ((w + 0x08000000u) & 0xF0000000u), 0)) {
                cl = mix_in((int16_t) w);
                cr = mix_in((int32_t) w >> 16);
            } else {
                cl = (int32_t) (w << 16) >> 12;     /* both within 12 bits: times 16 */
                cr = ((int32_t) w >> 12) & ~15;
            }
            dl = cl - pl;
            dr = cr - pr;
            phase -= 0x10000u;
        }
        do {
            int32_t f, ol, orr;
            if (out == out_end) {
                full = 1;
                goto done;
            }
            f = (int32_t) (phase >> 1);
            ol = pl + ((dl * f) >> 15);
            orr = pr + ((dr * f) >> 15);
            if (mono)
                ol = orr = (ol + orr) / 2;      /* (gpSP's Channels: Mono, as its USB sound's) */
            *out++ = (uint16_t) ol | (uint32_t) orr << 16;
            phase += step;
        } while (phase < 0x10000u);
    }
done:
    *pin = in;
    *pout = out;
    m->phase = phase;
    m->pl = pl;
    m->pr = pr;
    m->dl = dl;
    m->dr = dr;
    return full;
}

/* (each set of flags its own loop: no test of them a frame) */
static int __attribute__((noinline)) run_mix(struct rs_regs *m, uint32_t **pin, uint32_t *in_end,
                                             uint32_t **pout, uint32_t *out_end, unsigned flags)
{
    switch (flags & (NSPIRE_BT_MIX_CLEAR | NSPIRE_BT_MIX_MONO)) {
    case NSPIRE_BT_MIX_CLEAR:
        return run_mix_t(m, pin, in_end, pout, out_end, 1, 0);
    case NSPIRE_BT_MIX_CLEAR | NSPIRE_BT_MIX_MONO:
        return run_mix_t(m, pin, in_end, pout, out_end, 1, 1);
    case NSPIRE_BT_MIX_MONO:
        return run_mix_t(m, pin, in_end, pout, out_end, 0, 1);
    default:
        return run_mix_t(m, pin, in_end, pout, out_end, 0, 0);
    }
}

/* Silence in, the resampler at rest (prev and cur 0): zeros out, the phase
 * moved as run_mix moves it, the input neither read again nor written (it
 * is zero already). */
static int __attribute__((noinline)) run_zero(struct rs_regs *m, unsigned *in_left, uint32_t **pout,
                                              uint32_t *out_end)
{
    uint32_t *out = *pout, phase = m->phase, step = m->step;
    unsigned left = *in_left;
    int full;
    for (;;) {
        while (phase >= 0x10000u) {
            if (!left) {
                full = 0;
                goto done;
            }
            left--;
            phase -= 0x10000u;
        }
        do {
            if (out == out_end) {
                full = 1;
                goto done;
            }
            *out++ = 0;
            phase += step;
        } while (phase < 0x10000u);
    }
done:
    *in_left = left;
    *pout = out;
    m->phase = phase;
    return full;
}

static int all_zero(const uint32_t *w, unsigned n)
{
    uint32_t acc = 0;
    unsigned i;
    for (i = 0; i < n; i++)
        acc |= w[i];
    return acc == 0;
}

/* the first input frame primes the resampler (rs_run's way): prev and
 * cur both it, the phase a whole frame on */
static void prime(struct nbt_audio *a, int32_t l, int32_t r)
{
    a->rs.prev[0] = a->rs.cur[0] = (int16_t) l;
    a->rs.prev[1] = a->rs.cur[1] = (int16_t) r;
    a->rs.phase = 0x10000u;
    a->rs.primed = 1;
}

static uint32_t scratch[64];        /* (what a full ring can't take is made here and dropped) */

/* One span of input through the resampler into the ring (src16: int16
 * pairs, else mixer words); what the ring can't hold is dropped (counted) */
static void produce(struct nbt_audio *a, const int16_t *src16, uint32_t *srcw, unsigned frames, unsigned flags)
{
    struct rs_regs m;
    const int16_t *in16 = src16;
    uint32_t *inw = srcw;
    uint32_t wr0 = a->wr;
    uint32_t *ring = (uint32_t *) (void *) a->ring;

    if (!frames)
        return;
    if (!a->rs.primed) {
        if (src16) {
            prime(a, src16[0], src16[1]);
            in16 += 2;
        } else {
            uint32_t w = srcw[0];
            int32_t l = mix_in((int16_t) w), r = mix_in((int32_t) w >> 16);
            if (flags & NSPIRE_BT_MIX_CLEAR)
                srcw[0] = 0;
            prime(a, l, r);
            inw++;
        }
    }
    m.phase = a->rs.phase;
    m.step = a->rs.step;
    m.pl = a->rs.prev[0];
    m.pr = a->rs.prev[1];
    m.dl = a->rs.cur[0] - m.pl;
    m.dr = a->rs.cur[1] - m.pr;
    if (srcw && !(m.pl | m.pr | m.dl | m.dr) && all_zero(inw, (unsigned) (srcw + frames - inw))) {
        /* a silent game: zeros into the ring without the resampler's work
         * (gpSP's btbench, a silent game: 78 K -> ~25 K cycles a frame) */
        unsigned left = (unsigned) (srcw + frames - inw);
        for (;;) {
            uint32_t room = NBT_RING_FRAMES - nbt_audio_ring_used(a), at = a->wr & (NBT_RING_FRAMES - 1), n;
            uint32_t *out, *out0;
            int full;
            if (!room) {
                do {
                    out = scratch;
                    full = run_zero(&m, &left, &out, scratch + 64);
                    a->dropped += (uint32_t) (out - scratch);
                } while (full);
                break;
            }
            n = NBT_RING_FRAMES - at < room ? NBT_RING_FRAMES - at : room;
            out0 = out = ring + at;
            full = run_zero(&m, &left, &out, out0 + n);
            a->wr += (uint32_t) (out - out0);
            if (!full)
                break;
        }
        goto store;
    }
    for (;;) {
        uint32_t room = NBT_RING_FRAMES - nbt_audio_ring_used(a), at = a->wr & (NBT_RING_FRAMES - 1), n;
        uint32_t *out, *out0;
        int full;
        if (!room) {
            /* the ring is full: the rest made and dropped */
            for (;;) {
                out = scratch;
                full = src16 ? run_s16(&m, &in16, src16 + 2 * frames, &out, scratch + 64)
                             : run_mix(&m, &inw, srcw + frames, &out, scratch + 64, flags);
                a->dropped += (uint32_t) (out - scratch);
                if (!full)
                    break;
            }
            break;
        }
        n = NBT_RING_FRAMES - at < room ? NBT_RING_FRAMES - at : room;
        out0 = out = ring + at;
        full = src16 ? run_s16(&m, &in16, src16 + 2 * frames, &out, out0 + n)
                     : run_mix(&m, &inw, srcw + frames, &out, out0 + n, flags);
        a->wr += (uint32_t) (out - out0);
        if (!full)
            break;
    }
store:
    a->rs.phase = m.phase;
    a->rs.prev[0] = (int16_t) m.pl;
    a->rs.prev[1] = (int16_t) m.pr;
    a->rs.cur[0] = (int16_t) (m.pl + m.dl);
    a->rs.cur[1] = (int16_t) (m.pr + m.dr);
    if (a->wfade) {
        /* the frames after a splice fade in */
        uint32_t n = a->wr - wr0, i;
        for (i = 0; i < n && a->wfade; i++) {
            uint32_t w = (wr0 + i) & (NBT_RING_FRAMES - 1);
            int32_t g = NBT_FADE - a->wfade + 1;
            a->ring[2 * w] = (int16_t) (a->ring[2 * w] * g / (NBT_FADE + 1));
            a->ring[2 * w + 1] = (int16_t) (a->ring[2 * w + 1] * g / (NBT_FADE + 1));
            a->wfade--;
        }
    }
}

/* What every write does first: the counters, the rate; 1 to leave it out */
static int write_begin(struct nbt_audio *a, unsigned frames, uint32_t now)
{
    a->in_total += frames;
    a->win_t[a->win_n % NBT_RC_WIN] = now;
    a->win_f[a->win_n % NBT_RC_WIN] = a->in_total;
    a->win_n++;
    if (rate_update(a, now, nbt_audio_ring_used(a), frames)) {
        splice_fade(a);
        return 1;                           /* (the resampler keeps its phase: a splice) */
    }
    return 0;
}

unsigned nbt_audio_write(struct nbt_audio *a, const int16_t *lr, unsigned frames, uint32_t now)
{
    if (!a->mode || !frames)
        return frames;                      /* paused: the sound is not wanted */
    if (!write_begin(a, frames, now))
        produce(a, lr, NULL, frames, 0);
    return frames;
}

unsigned nbt_audio_write_mix(struct nbt_audio *a, uint32_t *w1, unsigned n1, uint32_t *w2, unsigned n2,
                             unsigned flags, uint32_t now)
{
    unsigned i;
    if (!a->mode || !(n1 + n2)) {
        if (flags & NSPIRE_BT_MIX_CLEAR) {  /* (read all the same: the mixer's samples are taken) */
            for (i = 0; i < n1; i++)
                w1[i] = 0;
            for (i = 0; i < n2; i++)
                w2[i] = 0;
        }
        return n1 + n2;
    }
    if (write_begin(a, n1 + n2, now)) {
        if (flags & NSPIRE_BT_MIX_CLEAR) {
            for (i = 0; i < n1; i++)
                w1[i] = 0;
            for (i = 0; i < n2; i++)
                w2[i] = 0;
        }
        return n1 + n2;
    }
    produce(a, NULL, w1, n1, flags);
    produce(a, NULL, w2, n2, flags);
    return n1 + n2;
}

/* ---- consumer ------------------------------------------------------------- */

static void put(struct nbt_audio *a, int16_t *out, unsigned i, int32_t l, int32_t r)
{
    if (a->volume != 256) {
        l = l * a->volume >> 8;
        r = r * a->volume >> 8;
    }
    if (a->channels == 1)
        out[i] = (int16_t) ((l + r) / 2);
    else {
        out[2 * i] = (int16_t) l;
        out[2 * i + 1] = (int16_t) r;
    }
}

/* The common case of a block: playing, the ring holds it, no fade, the
 * volume as it is: copied (or mixed to mono) in words. 1 if silent. */
static int __attribute__((noinline)) pull_fast(struct nbt_audio *a, int16_t *out, unsigned frames)
{
    const uint32_t *ring = (const uint32_t *) (const void *) a->ring;
    uint32_t at = a->rd & (NBT_RING_FRAMES - 1), any = 0, w = 0;
    unsigned done = 0;
    while (done < frames) {
        unsigned n = frames - done, i;
        const uint32_t *src = ring + at;
        if (n > NBT_RING_FRAMES - at)
            n = NBT_RING_FRAMES - at;
        if (a->channels == 2) {
            uint32_t *dst = (uint32_t *) (void *) out + done;
            for (i = 0; i < n; i++) {
                w = src[i];
                any |= w;
                dst[i] = w;
            }
        } else {
            int16_t *dst = out + done;
            for (i = 0; i < n; i++) {
                w = src[i];
                any |= w;
                dst[i] = (int16_t) (((int32_t) (int16_t) w + ((int32_t) w >> 16)) / 2);
            }
        }
        done += n;
        at = (at + n) & (NBT_RING_FRAMES - 1);
    }
    a->rd += frames;
    a->last[0] = (int16_t) w;
    a->last[1] = (int16_t) (w >> 16);
    return any == 0;
}

int nbt_audio_pull(struct nbt_audio *a, int16_t *out, unsigned frames)
{
    unsigned avail = nbt_audio_ring_used(a), n = 0, i;
    int silent = 1;

    a->sent += frames;
    if (!a->playing && a->mode && avail >= a->target_frames && a->target_frames) {
        a->playing = 1;
        a->fade_in = NBT_FADE;
    }
    if (a->playing && !a->fade_in && !a->xfade && a->volume == 256 && avail >= frames && !((uintptr_t) out & 3)) {
        silent = pull_fast(a, out, frames);
        if (silent)
            a->silent_blocks++;
        return silent;
    }
    if (a->playing) {
        n = avail < frames ? avail : frames;
        for (i = 0; i < n; i++) {
            uint32_t rd = (a->rd + i) & (NBT_RING_FRAMES - 1);
            int32_t l = a->ring[2 * rd], r = a->ring[2 * rd + 1];
            if (a->fade_in) {
                int32_t g = NBT_FADE - a->fade_in;
                l = l * g / NBT_FADE;
                r = r * g / NBT_FADE;
                a->fade_in--;
            } else if (a->xfade) {
                /* after frames dropped from the head: what would have played fading out, the new fading in */
                int32_t k = NBT_FADE - a->xfade, g = k + 1;
                l = (a->xold[2 * k] * (NBT_FADE + 1 - g) + l * g) / (NBT_FADE + 1);
                r = (a->xold[2 * k + 1] * (NBT_FADE + 1 - g) + r * g) / (NBT_FADE + 1);
                a->xfade--;
            }
            a->last[0] = (int16_t) l;
            a->last[1] = (int16_t) r;
            if (l || r)
                silent = 0;
            put(a, out, i, l, r);
        }
        a->rd += n;
        if (n < frames) {                   /* ran dry */
            if (a->mode)
                a->underruns++;
            a->playing = 0;
            a->fade_out = NBT_FADE;
        }
    }
    /* the rest: the last frame played fades to zero (over NBT_FADE frames,
     * across blocks if need be), then silence */
    for (i = n; i < frames; i++) {
        int32_t l = 0, r = 0;
        if (a->fade_out) {
            l = a->last[0] * (int32_t) (a->fade_out - 1) / NBT_FADE;
            r = a->last[1] * (int32_t) (a->fade_out - 1) / NBT_FADE;
            if (l || r)
                silent = 0;
            if (!--a->fade_out)
                a->last[0] = a->last[1] = 0;
        }
        put(a, out, i, l, r);
    }
    if (silent)
        a->silent_blocks++;
    return silent;
}

/* ---- media clock ------------------------------------------------------------ */

void nbt_audio_clock_start(struct nbt_audio *a, uint32_t now)
{
    a->clock_running = 1;
    a->t0 = now;
    a->sent = 0;
}

void nbt_audio_clock_stop(struct nbt_audio *a)
{
    a->clock_running = 0;
}

static uint64_t clock_frames(const struct nbt_audio *a, uint32_t now)
{
    return (uint64_t) (uint32_t) (now - a->t0) * a->out_rate / 1000u;
}

unsigned nbt_audio_due_blocks(struct nbt_audio *a, uint32_t now, unsigned block_frames)
{
    uint64_t due;

    if (!a->clock_running || !block_frames)
        return 0;
    due = clock_frames(a, now) + a->lead_frames;
    if (due <= a->sent)
        return 0;
    if (due - a->sent > a->max_backlog) {
        /* the caller was away: drop what is too late to send, keep the lead */
        uint64_t skip = due - a->sent - a->lead_frames;
        uint32_t used = nbt_audio_ring_used(a);
        skip -= skip % block_frames;
        a->sent += skip;
        a->skipped += (uint32_t) skip;
        a->late++;
        /* bt10 review: what the ring holds beyond its target is the skipped
         * time's sound (the game wrote on while the link took nothing):
         * dropped with it, not left for the catch-up's 1.5% (a 300 ms stall
         * kept the ring at 314 ms, 155 after 10 s) */
        {
            /* (the ring keeps its target and what is still due now: the
             * lead, pulled as soon as the link takes again) */
            uint32_t keep = a->target_frames + (uint32_t) (due - a->sent);
            if (used > keep)
                drop_head(a, (uint32_t) (skip < used - keep ? skip : used - keep));
        }
    }
    return (unsigned) ((due > a->sent ? due - a->sent : 0) / block_frames);
}

uint32_t nbt_audio_ring_ms(const struct nbt_audio *a)
{
    return (uint32_t) ((uint64_t) nbt_audio_ring_used(a) * 1000u / a->out_rate);
}

uint32_t nbt_audio_ahead_ms(const struct nbt_audio *a, uint32_t now)
{
    uint64_t c;
    if (!a->clock_running)
        return 0;
    c = clock_frames(a, now);
    return a->sent > c ? (uint32_t) ((a->sent - c) * 1000u / a->out_rate) : 0;
}
