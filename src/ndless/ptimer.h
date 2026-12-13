/* The calculator timer's arithmetic (platform_nspire.c), portable so the PC tests can run it (fe_units): which OS
 * setting of the SP804 at 0x900C0000 can be followed ("borrowed"), the count's rate from the CPU-cycle timing, and
 * its counts turned into 32768 Hz ticks with a 32.32 scale (no drift from a truncated factor). */
#ifndef APP_PTIMER_H
#define APP_PTIMER_H
#include <stdint.h>

/* SP804 control bits */
#define SP804_ONESHOT  0x01u
#define SP804_32BIT    0x02u
#define SP804_PERIODIC 0x40u
#define SP804_ENABLE   0x80u

/* As gpSP r19 (R12, DEVNOTES:5603-5615) and PocketSNES timer_nspire.cpp:12-20: a running OS timer is followed only
 * when it counts 32 bits and does not stop (not one-shot), free running, or periodic with a period of 4 s or more
 * (one wrap between two reads at most, which the follower sees). rate: counts a second (0 = not known yet: the
 * period test then fails). */
int ptimer_borrowable(uint32_t control, uint32_t load, uint32_t rate);

/* The count's rate from 'moved' counts over 16,000,000 CPU cycles at mhz MHz: moved * mhz / 16 counts a second.
 * Returns the 32.32 factor from counts to 32768 Hz ticks, or 0 when the timer can't pace (fewer than 100 counts, a
 * rate under 16384 a second, or over 200 MHz). */
uint64_t ptimer_scale(uint32_t moved, uint32_t mhz, uint32_t *rate_out);

/* Follows a down-counting timer: raw is the count now, *last the count at the previous call; periodic timers reload
 * from load after 0 (one wrap at most). Adds the ticks to *ticks with the 32-bit fraction in *frac. */
uint32_t ptimer_follow(uint32_t raw, uint32_t *last, int periodic, uint32_t load, uint64_t scale, uint32_t *frac,
                       uint32_t *ticks);

/* CPU loop turns (SUBS + taken branch, 4 cycles) for d ticks at mhz MHz: the wait when no timer runs. */
uint32_t ptimer_spin_turns(uint32_t d, uint32_t mhz);
#endif
