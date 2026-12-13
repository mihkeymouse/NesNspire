// unit-sources: src/ndless/pacer.c
// unit-flags: -Isrc/ndless
/* The pacer (src/ndless/pacer.h): its schedule and which frames it draws, on a clock the test turns. */
#include "unit.h"
#include "pacer.h"

/* Runs frames: a drawn one costs drawn ticks, one left out skip ticks; the clock then goes to where the pacer
 * says to wait. Counts what happened. */
typedef struct {
  uint32_t now;
  int frames, pictures, waits, most_skipped_in_a_row, in_a_row;
} run_t;

static void run(pacer_t *p, run_t *r, int frames, uint32_t drawn, uint32_t skip) {
  for (int i = 0; i < frames; ++i) {
    int draw = pacer_draw_next(p);
    r->now += draw ? drawn : skip;
    uint32_t target = pacer_frame(p, draw, r->now);
    CHECK((int32_t)(target - r->now) >= 0);                         /* never a time before now */
    CHECK((int32_t)(target - r->now) <= (int32_t)PACER_FRAME_TICKS + 1);   /* never more than a period's wait */
    r->waits += target != r->now;
    r->now = target;
    r->frames++;
    r->pictures += draw;
    r->in_a_row = draw ? 0 : r->in_a_row + 1;
    if (r->in_a_row > r->most_skipped_in_a_row)
      r->most_skipped_in_a_row = r->in_a_row;
  }
}

int main(void) {
  pacer_t p;
  run_t r;

  /* A game with time to spare: every frame drawn, every frame waited for, and 6000 frames take 6000 periods of
   * 545.24 ticks to the tick (the fraction is carried, not dropped). */
  pacer_init(&p, 0);
  memset(&r, 0, sizeof r);
  r.now = 1000;
  pacer_resync(&p, r.now);
  run(&p, &r, 6001, 200, 100);
  CHECK_EQ(r.pictures, 6001);
  CHECK_EQ(r.waits, 6000);   /* the first frame after a start is due at once */
  {
    /* the first frame ends at 1200 and starts the schedule there */
    uint64_t want = 1200 + (((uint64_t)6000 * PACER_FRAME_TICKS_FP) >> 16);
    CHECK(r.now == (uint32_t)want || r.now == (uint32_t)want + 1);
  }

  /* The same across the clock's wrap at 2^32. */
  pacer_init(&p, 0);
  memset(&r, 0, sizeof r);
  r.now = 0xFFFFF000u;
  pacer_resync(&p, r.now);
  run(&p, &r, 600, 200, 100);
  CHECK_EQ(r.pictures, 600);
  CHECK_EQ(r.waits, 599);

  /* Off (manual 1): every frame drawn however slow the game is, and never a wait when it is behind. */
  pacer_init(&p, 1);
  memset(&r, 0, sizeof r);
  pacer_resync(&p, 0);
  run(&p, &r, 500, 900, 300);
  CHECK_EQ(r.pictures, 500);
  CHECK_EQ(r.waits, 0);

  /* Manual 3: one picture in three, exactly. */
  pacer_init(&p, 3);
  memset(&r, 0, sizeof r);
  pacer_resync(&p, 0);
  run(&p, &r, 900, 300, 100);
  CHECK_EQ(r.pictures, 300);
  CHECK_EQ(r.most_skipped_in_a_row, 2);

  /* Automatic, a game whose drawn frame takes 1.3 periods and whose frame left out takes 0.5: pictures are left
   * out, never more than the floor (1) in a row, and the game keeps full speed (two frames take 1.8 periods). */
  pacer_init(&p, 0);
  memset(&r, 0, sizeof r);
  pacer_resync(&p, 0);
  run(&p, &r, 3000, 709, 273);
  CHECK(r.pictures < 3000);
  CHECK(r.pictures >= 1500);
  CHECK_EQ(r.most_skipped_in_a_row, 1);
  {
    uint64_t full = ((uint64_t)3000 * PACER_FRAME_TICKS_FP) >> 16;
    CHECK(r.now <= full + 2 * PACER_FRAME_TICKS + 709);   /* at most the bounded debt behind */
  }

  /* A floor of 3 lets a slower game leave out up to three in a row, never four. */
  pacer_init(&p, 0);
  p.floor = 3;
  memset(&r, 0, sizeof r);
  pacer_resync(&p, 0);
  run(&p, &r, 3000, 1500, 400);
  CHECK_EQ(r.most_skipped_in_a_row, 3);

  /* Automatic, a game that is too slow even without pictures: still one picture in two. */
  pacer_init(&p, 0);
  memset(&r, 0, sizeof r);
  pacer_resync(&p, 0);
  run(&p, &r, 1000, 900, 700);
  CHECK_EQ(r.most_skipped_in_a_row, 1);
  CHECK_EQ(r.waits, 0);

  /* One long stall (a second) in a game with time to spare: the debt is bounded at two periods, so only a few
   * frames run back to back afterwards, not sixty. */
  pacer_init(&p, 1);
  memset(&r, 0, sizeof r);
  pacer_resync(&p, 0);
  run(&p, &r, 100, 200, 100);
  r.now += TICK_HZ;
  {
    int before = r.waits;
    run(&p, &r, 10, 200, 100);
    CHECK(r.waits - before >= 5);   /* 2 periods of debt at 345 ticks gained a frame: paid back in 4 frames */
  }

  /* After a pause the first frame is due at once and the next a period later: no burst, no long wait. */
  pacer_init(&p, 0);
  memset(&r, 0, sizeof r);
  pacer_resync(&p, 0);
  run(&p, &r, 50, 200, 100);
  r.now += 10 * TICK_HZ;   /* the menu was open ten seconds */
  pacer_resync(&p, r.now);
  {
    uint32_t t0 = r.now;
    run(&p, &r, 1, 200, 100);
    CHECK_EQ(r.now, t0 + 200);
    run(&p, &r, 1, 200, 100);
    CHECK_EQ(r.now, t0 + 200 + PACER_FRAME_TICKS);
  }

  /* Fast forward never waits, and still shows pictures. */
  pacer_init(&p, 0);
  memset(&r, 0, sizeof r);
  pacer_resync(&p, 0);
  pacer_set_ff(&p, 1, 0);
  run(&p, &r, 2000, 200, 100);
  CHECK_EQ(r.waits, 0);
  CHECK(r.pictures > 100);
  CHECK(r.pictures < 2000);
  pacer_set_ff(&p, 0, r.now);
  CHECK_EQ(pacer_draw_next(&p), 1);

  /* Off with USB sound playing is automatic with a floor of 1 (the sound must not starve). */
  pacer_init(&p, 1);
  p.sound = 1;
  memset(&r, 0, sizeof r);
  pacer_resync(&p, 0);
  run(&p, &r, 1000, 709, 273);
  CHECK(r.pictures < 1000);
  CHECK_EQ(r.most_skipped_in_a_row, 1);

  return unit_done();
}
