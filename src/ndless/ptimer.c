#include "ptimer.h"

int ptimer_borrowable(uint32_t control, uint32_t load, uint32_t rate)
{
    if (!(control & SP804_ENABLE) || !(control & SP804_32BIT) || (control & SP804_ONESHOT)) return 0;
    if (!(control & SP804_PERIODIC)) return 1;                       /* free running: wraps at 2^32 */
    return rate && (uint64_t) load >= 4ull * rate;                   /* periodic: at least 4 s */
}

uint64_t ptimer_scale(uint32_t moved, uint32_t mhz, uint32_t *rate_out)
{
    uint64_t rate = (uint64_t) moved * mhz / 16;
    if (rate_out) *rate_out = rate > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t) rate;
    /* review-fe2 N9: 16384, not 32768: a true 32,768 Hz count reads 1323 or 1324 over the 16M cycles (32,744 or
     * 32,769 a second) and was refused half the time. scale <= 2^33 then; moved * scale overflows only for a
     * moved over 2^31 between two reads (36 hours at 16 kHz) */
    if (moved < 100 || rate < 16384 || rate > 200000000u) return 0;
    return (32768ull << 32) / rate;
}

uint32_t ptimer_follow(uint32_t raw, uint32_t *last, int periodic, uint32_t load, uint64_t scale, uint32_t *frac,
                       uint32_t *ticks)
{
    uint32_t moved = *last - raw;                                   /* counts down; free running wraps by itself */
    if (periodic && raw > *last) moved = *last + (load - raw) + 1;  /* reloaded from load after 0 */
    *last = raw;
    uint64_t t = (uint64_t) moved * scale + *frac;                  /* moved < 2^32, scale <= 2^32 */
    *ticks += (uint32_t) (t >> 32);
    *frac = (uint32_t) t;
    return *ticks;
}

uint32_t ptimer_spin_turns(uint32_t d, uint32_t mhz)
{
    return (uint32_t) ((uint64_t) d * mhz * 1000000u / 32768u / 4u);
}
