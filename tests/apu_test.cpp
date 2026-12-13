// The sound chip ( src/InfoNES_pAPU.cpp ) against what the NES's does.
//
//   apu-test [frames] [seeds]        exit 0 = all as expected
//
// 1. Facts: a pulse's pitch, the envelope's steps, the length counter, the sweep ( up to where it mutes, down on
//    either pulse ), the triangle's linear counter, the noise register's cycle lengths and its rate, the DPCM's
//    rate, where in a frame a write is heard, and that a silenced channel's buffer is silent.
// 2. The same chip written a sample at a time ( no spans, no words, the noise register a step at a time ), given
//    the same random writes at random scanlines: every sample of the five channels must be the same.
#define main host_main
#include "host_main.cpp"
#undef main
#include "../src/InfoNES_pAPU.h"

extern BYTE ApuC3Llc, ApuC5DpcmValue;
extern DWORD ApuC4Sr;

#define SAMPLES 735
static BYTE got[5][SAMPLES];
static void tap(int samples, BYTE *w1, BYTE *w2, BYTE *w3, BYTE *w4, BYTE *w5) {
  if (samples != SAMPLES) { fprintf(stderr, "apu-test: %d samples a sync\n", samples); exit(2); }
  memcpy(got[0], w1, SAMPLES); memcpy(got[1], w2, SAMPLES); memcpy(got[2], w3, SAMPLES);
  memcpy(got[3], w4, SAMPLES); memcpy(got[4], w5, SAMPLES);
}

static int bad;
#define EXPECT(cond, ...) do { if (!(cond)) { ++bad; fprintf(stderr, "apu-test: " __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

static BYTE prg[4][0x2000];
static void power() {
  for (int i = 0; i < 4; ++i) ROMBANK[i] = prg[i];
  PPU_Scanline = 0;
  InfoNES_pAPUInit();
}
static void wr(int line, int reg, int value) {      // a write to $4000 + reg at this scanline after the sync
  PPU_Scanline = (WORD)line;
  if (reg == 0x15) ApuWriteControl(0x4015, (BYTE)value); else pAPUSoundRegs[reg](0x4000 + reg, (BYTE)value);
}
static void frame() { PPU_Scanline = 0; InfoNES_pAPUVsync(); }
static int top(int ch, int from, int to) { int m = 0; for (int i = from; i < to; ++i) if (got[ch][i] > m) m = got[ch][i]; return m; }
static int flat(int ch, int from, int to) { for (int i = from; i < to; ++i) if (got[ch][i] != got[ch][from]) return 0; return 1; }
static const int Q[5] = { 0, 183, 367, 551, 735 };  // the quarter frames' samples

static const double CPU_HZ = 1789772.7, FRAME_CPU = 29780.5;

static void facts() {
  // --- pitch: period 253 is 1789773 / ( 16 * 254 ) = 440.4 Hz
  power();
  wr(0, 0x15, 0x0f); wr(0, 0, 0xbf); wr(0, 1, 0x08); wr(0, 2, 253); wr(0, 3, 0x08);
  int edges = 0, last = 0, frames = 600;
  for (int f = 0; f < frames; ++f) { frame(); for (int i = 0; i < SAMPLES; ++i) { if (got[0][i] && !last) ++edges; last = got[0][i]; } }
  double want = CPU_HZ / (16 * 254) * frames * FRAME_CPU / CPU_HZ;
  EXPECT(edges > want - 3 && edges < want + 3, "pulse pitch: %d periods in %d frames, %.1f expected", edges, frames, want);
  EXPECT(top(0, 0, SAMPLES) == 255, "pulse at constant volume 15: top %d", top(0, 0, SAMPLES));

  // --- the envelope: period 2, once: silent until the first quarter frame, then 15 for three, 14 for three ... 0
  power();
  wr(0, 0x15, 0x01); wr(0, 0, 0x82); wr(0, 1, 0x08); wr(0, 2, 253); wr(0, 3, 0x08);
  for (int q = 0; q < 56; ++q) {
    if (!(q & 3)) frame();
    int level = q == 0 ? 0 : 15 - (q - 1) / 3;
    if (level < 0) level = 0;
    EXPECT(top(0, Q[q & 3], Q[(q & 3) + 1]) == 0x11 * level, "envelope: quarter frame %d top %d, volume %d expected", q, top(0, Q[q & 3], Q[(q & 3) + 1]), level);
  }
  // looping: after 0 comes 15 again
  power();
  wr(0, 0x15, 0x01); wr(0, 0, 0xa0); wr(0, 1, 0x08); wr(0, 2, 253); wr(0, 3, 0x08);
  for (int q = 0; q < 40; ++q) {
    if (!(q & 3)) frame();
    int level = q == 0 ? 0 : 15 - ((q - 1) & 15);
    EXPECT(top(0, Q[q & 3], Q[(q & 3) + 1]) == 0x11 * level, "envelope loop: quarter frame %d top %d, volume %d expected", q, top(0, Q[q & 3], Q[(q & 3) + 1]), level);
  }

  // --- the length counter: index 3 is 2 half frames, one frame; halted it stays; a channel that is off takes none
  power();
  wr(0, 0x15, 0x01); wr(0, 0, 0x9f); wr(0, 1, 0x08); wr(0, 2, 253); wr(0, 3, 3 << 3);
  frame();
  EXPECT(top(0, 0, SAMPLES) == 255 && ApuC1Atl == 0, "length: frame 0 top %d, counter %d after it", top(0, 0, SAMPLES), ApuC1Atl);
  frame();
  EXPECT(top(0, 0, SAMPLES) == 0, "length: sounds after its 2 half frames");
  wr(0, 0, 0xbf); wr(0, 3, 3 << 3);
  for (int f = 0; f < 10; ++f) frame();
  EXPECT(top(0, 0, SAMPLES) == 255 && ApuC1Atl == 2, "length halted: top %d, counter %d", top(0, 0, SAMPLES), ApuC1Atl);
  wr(0, 0x15, 0x00);
  frame();
  EXPECT(top(0, 0, SAMPLES) == 0 && ApuC1Atl == 0, "channel off: top %d, counter %d", top(0, 0, SAMPLES), ApuC1Atl);
  wr(0, 3, 3 << 3);
  frame();
  EXPECT(top(0, 0, SAMPLES) == 0 && ApuC1Atl == 0, "channel off takes a note: top %d, counter %d", top(0, 0, SAMPLES), ApuC1Atl);
  static const BYTE lengths[32] = { 10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14,
                                    12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30 };
  for (int n = 0; n < 32; ++n) {
    power(); wr(0, 0x15, 0x0f); wr(0, 0, 0x9f); wr(0, 1, 0x08); wr(0, 2, 253); wr(0, 3, n << 3);
    wr(0, 8, 0xff); wr(0, 0x0b, n << 3); wr(0, 0x0c, 0xbf); wr(0, 0x0f, n << 3);
    frame();
    EXPECT(ApuC1Atl == lengths[n] - 2 && ApuC3Atl == lengths[n] && ApuC4Atl == lengths[n], "length %d: %d %d %d after a frame", n, ApuC1Atl, ApuC3Atl, ApuC4Atl);
  }

  // --- the sweep, up by a half every half frame: $100 $180 $240 $360 $510 $798, where the next would not fit
  power();
  wr(0, 0x15, 0x03); wr(0, 0, 0xbf); wr(0, 1, 0x81); wr(0, 2, 0x00); wr(0, 3, 0x01);
  static const int up[4][2] = { { 0x180, 0x240 }, { 0x360, 0x510 }, { 0x798, 0x798 }, { 0x798, 0x798 } };
  for (int f = 0; f < 4; ++f) {
    frame();
    EXPECT((int)ApuPulse[0].Freq == up[f][1], "sweep up: period $%x after frame %d, $%x expected", (int)ApuPulse[0].Freq, f, up[f][1]);
    if (f == 3) EXPECT(top(0, 0, SAMPLES) == 0, "sweep up: sounds at a period that would overflow");
    if (f == 0) EXPECT(top(0, 0, SAMPLES) == 255, "sweep up: silent in the first frame");
  }
  // down by a 4th: the first pulse one further
  power();
  wr(0, 0x15, 0x03);
  for (int ch = 0; ch < 2; ++ch) { wr(0, ch * 4, 0xbf); wr(0, ch * 4 + 1, 0x8a); wr(0, ch * 4 + 2, 0x00); wr(0, ch * 4 + 3, 0x02); }
  frame();
  EXPECT(ApuPulse[0].Freq == 0x200 - 0x80 - 1 - 0x5f - 1 && ApuPulse[1].Freq == 0x200 - 0x80 - 0x60, "sweep down: $%x $%x", (int)ApuPulse[0].Freq, (int)ApuPulse[1].Freq);
  // every 3rd half frame ( period 2 ), and not at all when off or with no shift
  power();
  wr(0, 0x15, 0x03); wr(0, 0, 0xbf); wr(0, 1, 0xa9); wr(0, 2, 0x00); wr(0, 3, 0x02); wr(0, 4, 0xbf); wr(0, 5, 0x09); wr(0, 6, 0x00); wr(0, 7, 0x02);
  for (int f = 0; f < 3; ++f) frame();      // 6 half frames: the 1st ( the divider was 0 ) and the 4th
  EXPECT(ApuPulse[0].Freq == 0xff - 0x7f - 1 && ApuPulse[1].Freq == 0x200, "sweep period: $%x $%x", (int)ApuPulse[0].Freq, (int)ApuPulse[1].Freq);

  // --- a pulse silenced by its period: silence, not the wave of the frame before
  power();
  wr(0, 0x15, 0x01); wr(0, 0, 0xbf); wr(0, 1, 0x08); wr(0, 2, 253); wr(0, 3, 0x08);
  frame();
  wr(0, 2, 3); wr(0, 3, 0x08);
  frame();
  EXPECT(top(0, 0, SAMPLES) == 0, "a pulse at period 3 sounds");
  wr(0, 2, 253);
  frame();
  EXPECT(top(0, 0, SAMPLES) == 255, "a pulse back from period 3 is silent");

  // --- the triangle's linear counter: 4 quarter frames from the first clock on, then it stays where it is
  power();
  wr(0, 0x15, 0x04); wr(0, 8, 0x04); wr(0, 0x0a, 100); wr(0, 0x0b, 0x08);
  frame();
  EXPECT(flat(2, Q[0], Q[1]) && !flat(2, Q[1], Q[2]) && !flat(2, Q[2], Q[3]) && !flat(2, Q[3], Q[4]), "triangle: frame 0");
  frame();
  EXPECT(!flat(2, Q[0], Q[1]) && flat(2, Q[1], Q[4]) && got[2][Q[1]] == got[2][Q[1] - 1], "triangle: stops after 4 quarter frames and holds its level");
  // pitch: period 100 is 1789773 / ( 32 * 101 ) = 553.8 Hz
  power();
  wr(0, 0x15, 0x04); wr(0, 8, 0xff); wr(0, 0x0a, 100); wr(0, 0x0b, 0x08);
  edges = 0; last = 0;
  for (int f = 0; f < frames; ++f) { frame(); for (int i = 0; i < SAMPLES; ++i) { int hi = got[2][i] >= 0x80; if (hi && !last) ++edges; last = hi; } }
  want = CPU_HZ / (32 * 101) * frames * FRAME_CPU / CPU_HZ;
  EXPECT(edges > want - 3 && edges < want + 3, "triangle pitch: %d periods in %d frames, %.1f expected", edges, frames, want);

  // --- the noise register: 32767 steps a cycle, the short one 93 ( or 31 ); its rate: a step every 202 CPU cycles
  for (int tap_bit = 1; tap_bit <= 6; tap_bit += 5) {
    unsigned sr = 1; int n = 0;
    do { sr = (sr >> 1) | (((sr ^ (sr >> tap_bit)) & 1) << 14); ++n; } while (sr != 1);
    EXPECT(n == (tap_bit == 1 ? 32767 : 93), "noise register: a cycle of %d steps with bit %d", n, tap_bit);
  }
  for (int period = 0; period < 16; period += 3) {
    static const int cycles[16] = { 4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068 };
    int f = cycles[period] < 64 ? 3 : 30;
    power();
    wr(0, 0x15, 0x08); wr(0, 0x0c, 0x3f); wr(0, 0x0e, period); wr(0, 0x0f, 0x08);
    for (int i = 0; i < f; ++i) frame();
    unsigned sr = 1; int n = 0;
    while (sr != ApuC4Sr && n < 40000) { sr = (sr >> 1) | (((sr ^ (sr >> 1)) & 1) << 14); ++n; }
    want = f * FRAME_CPU / cycles[period];
    EXPECT(n > want - 2 && n < want + 2, "noise rate at period %d: %d steps in %d frames, %.1f expected", cycles[period], n, f, want);
    EXPECT(top(3, 0, SAMPLES) == 165, "noise at volume 15: top %d", top(3, 0, SAMPLES));
  }

  // --- the DPCM: a bit every 428 CPU cycles at rate 0, every 54 at rate 15; the level moves by 2 a bit
  for (int rate = 0; rate < 16; rate += 15) {
    power();
    memset(prg, 0xff, sizeof prg);
    wr(0, 0x10, rate); wr(0, 0x11, 0x00); wr(0, 0x12, 0x00); wr(0, 0x13, 0xff); wr(0, 0x15, 0x10);
    int f = rate ? 20 : 100;
    for (int i = 0; i < f; ++i) frame();
    int bits = ((0xff << 4) + 1) * 8 - ApuC5DmaLength;
    want = f * FRAME_CPU / (rate ? 54 : 428);
    EXPECT(bits > want - 2 && bits < want + 2, "DPCM rate %d: %d bits in %d frames, %.1f expected", rate, bits, f, want);
    EXPECT(top(4, 0, SAMPLES) == 126, "DPCM: level %d after only 1 bits ( 126 expected )", top(4, 0, SAMPLES));
    memset(prg, 0, sizeof prg);
  }
  // a level written while the channel is off is there
  power();
  wr(0, 0x11, 0x55);
  frame();
  EXPECT(got[4][0] == 0x55 && flat(4, 0, SAMPLES), "DPCM level written: %d", got[4][0]);

  // --- a loaded state: the channels that were on play the notes that were held; a DPCM sample is not started over
  {
    BYTE regs[0x18] = { 0xbf, 0x08, 253, 0x08, 0, 0, 0, 0, 0xff, 0, 100, 0x08, 0, 0, 0, 0, 0x0f, 0x55, 0, 0xff, 0, 0x1d, 0, 0 };
    power();
    wr(0, 0x15, 0x02); wr(0, 4, 0xbf); wr(0, 5, 0x08); wr(0, 6, 253); wr(0, 7, 0x08);
    frame();
    InfoNES_pAPURestore(regs);
    frame();
    regs[0] = 0x9f;                           // ( the same note not held: silent )
    BYTE once[0x18]; memcpy(once, regs, sizeof once);
    regs[0] = 0xbf;
    EXPECT(top(0, 0, SAMPLES) == 255 && top(1, 0, SAMPLES) == 0 && !flat(2, 0, SAMPLES) && top(3, 0, SAMPLES) == 0 && flat(4, 0, SAMPLES) && got[4][0] == 0x55 && ApuC5DmaLength == 0,
           "a loaded state: tops %d %d, triangle %s, noise %d, DPCM %d ( %d left )", top(0, 0, SAMPLES), top(1, 0, SAMPLES), flat(2, 0, SAMPLES) ? "still" : "moving", top(3, 0, SAMPLES), got[4][0], ApuC5DmaLength);
    InfoNES_pAPURestore(once);
    frame();
    EXPECT(top(0, 0, SAMPLES) == 0 && ApuC1Atl == 0, "a loaded state: a note that was not held plays again ( top %d )", top(0, 0, SAMPLES));
  }

  // --- a write at scanline 131 of 262 is heard from the middle of the frame on
  power();
  wr(0, 0x15, 0x01); wr(131, 0, 0xbf); wr(131, 1, 0x08); wr(131, 2, 20); wr(131, 3, 0x08);
  frame();
  int first = 0;
  while (first < SAMPLES && !got[0][first]) ++first;
  EXPECT(first >= 367 && first < 372, "a write at scanline 131: heard from sample %d", first);
}

/*-------------------------------------------------------------------*/
/*  The chip a sample at a time                                      */
/*-------------------------------------------------------------------*/
struct RefEnv { int start, div, decay; };
struct RefPulse { int reg[4], len, sweep_div, sweep_reload, freq; struct RefEnv env; uint32_t phase; };
static struct {
  int ctrl;
  struct RefPulse p[2];
  int t_reg[4], t_len, t_lin, t_reload; uint32_t t_phase;
  int n_reg[4], n_len; struct RefEnv n_env; uint32_t n_sr, n_phase;
  int d_reg[4], d_loop, d_byte, d_value, d_freq, d_phase, d_addr, d_cache_addr, d_len, d_cache_len;
} R;
static const uint32_t CPS = 59561u * 32768u / SAMPLES, MAGIC = CPS << 8;
static const BYTE ref_tri[32] = { 0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80, 0x90, 0xa0, 0xb0, 0xc0, 0xd0, 0xe0, 0xf0,
                                  0xff, 0xef, 0xdf, 0xcf, 0xbf, 0xaf, 0x9f, 0x8f, 0x7f, 0x6f, 0x5f, 0x4f, 0x3f, 0x2f, 0x1f, 0x0f };
static const int ref_len[32] = { 10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14, 12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30 };
static const int ref_noise[16] = { 4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068 };
static const int ref_dpcm[16] = { 428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54 };

static void ref_power() {
  memset(&R, 0, sizeof R);
  R.n_sr = 1;
  R.d_freq = ref_dpcm[0] << 16;
  R.d_addr = R.d_cache_addr = 0xc000;
}
static int ref_muted(const struct RefPulse *p) {
  if (p->freq < 8) return 1;
  return !(p->reg[1] & 8) && p->freq + (p->freq >> (p->reg[1] & 7)) > 0x7ff;
}
static void ref_write(int reg, int v) {
  if (reg < 8) {
    struct RefPulse *p = &R.p[reg >> 2];
    p->reg[reg & 3] = v;
    if ((reg & 3) == 1) p->sweep_reload = 1;
    if ((reg & 3) == 2) p->freq = (p->freq & 0x700) | v;
    if ((reg & 3) == 3) { p->freq = (p->freq & 0xff) | ((v & 7) << 8); if (R.ctrl & (1 << (reg >> 2))) p->len = ref_len[v >> 3]; p->env.start = 1; }
  } else if (reg < 12) {
    R.t_reg[reg & 3] = v;
    if (reg == 11) { if (R.ctrl & 4) R.t_len = ref_len[v >> 3]; R.t_reload = 1; }
  } else if (reg < 16) {
    R.n_reg[reg & 3] = v;
    if (reg == 15) { if (R.ctrl & 8) R.n_len = ref_len[v >> 3]; R.n_env.start = 1; }
  } else if (reg < 20) {
    R.d_reg[reg & 3] = v;
    if (reg == 16) { R.d_freq = ref_dpcm[v & 15] << 16; R.d_loop = v & 0x40; }
    if (reg == 17) R.d_value = (v & 0x7f) >> 1;
    if (reg == 18) R.d_cache_addr = 0xc000 + (v << 6);
    if (reg == 19) R.d_cache_len = ((v << 4) + 1) << 3;
  } else {
    R.ctrl = v;
    if (!(v & 1)) R.p[0].len = 0;
    if (!(v & 2)) R.p[1].len = 0;
    if (!(v & 4)) R.t_len = 0;
    if (!(v & 8)) R.n_len = 0;
    if (!(v & 16)) R.d_len = 0;
    else if (!R.d_len) { R.d_addr = R.d_cache_addr; R.d_len = R.d_cache_len; }
  }
}
static void ref_env(struct RefEnv *e, int reg0) {
  if (e->start) { e->start = 0; e->decay = 15; e->div = reg0 & 15; }
  else if (e->div) --e->div;
  else { e->div = reg0 & 15; if (e->decay) --e->decay; else if (reg0 & 0x20) e->decay = 15; }
}
static void ref_quarter() {
  ref_env(&R.p[0].env, R.p[0].reg[0]); ref_env(&R.p[1].env, R.p[1].reg[0]); ref_env(&R.n_env, R.n_reg[0]);
  if (R.t_reload) R.t_lin = R.t_reg[0] & 0x7f; else if (R.t_lin) --R.t_lin;
  if (!(R.t_reg[0] & 0x80)) R.t_reload = 0;
}
static void ref_half() {
  for (int ch = 0; ch < 2; ++ch) {
    struct RefPulse *p = &R.p[ch];
    if (p->len && !(p->reg[0] & 0x20)) --p->len;
    int shift = p->reg[1] & 7;
    if (!p->sweep_div && (p->reg[1] & 0x80) && shift && !ref_muted(p)) {
      if (p->reg[1] & 8) p->freq -= (p->freq >> shift) + (ch == 0); else p->freq += p->freq >> shift;
    }
    if (!p->sweep_div || p->sweep_reload) { p->sweep_div = (p->reg[1] >> 4) & 7; p->sweep_reload = 0; } else --p->sweep_div;
  }
  if (R.t_len && !(R.t_reg[0] & 0x80)) --R.t_len;
  if (R.n_len && !(R.n_reg[0] & 0x20)) --R.n_len;
}
static void ref_sample(BYTE out[5]) {
  static const uint32_t duty[4] = { 28u << 27, 24u << 27, 16u << 27, 8u << 27 };
  for (int ch = 0; ch < 2; ++ch) {
    struct RefPulse *p = &R.p[ch];
    int vol = (p->reg[0] & 0x10) ? (p->reg[0] & 15) : p->env.decay;
    if (!p->len || !vol || ref_muted(p)) { out[ch] = 0; continue; }
    p->phase = (p->phase + ((MAGIC / (p->freq + 1)) << 1)) & 0x1fffffff;
    out[ch] = (p->phase << 3) < duty[p->reg[0] >> 6] ? 0x11 * vol : 0;
  }
  int tf = ((R.t_reg[3] & 7) << 8) | R.t_reg[2];
  if (R.t_len && R.t_lin && tf >= 2) R.t_phase = (R.t_phase + MAGIC / (tf + 1)) & 0x1fffffff;
  out[2] = ref_tri[R.t_phase >> 24];

  int nvol = 11 * ((R.n_reg[0] & 0x10) ? (R.n_reg[0] & 15) : R.n_env.decay);
  if (!R.n_len || !nvol) out[3] = 0;
  else {
    int period = ref_noise[R.n_reg[2] & 15], steps, tap_bit = (R.n_reg[2] & 0x80) ? 6 : 1;
    if (((uint32_t)period << 16) > CPS) {   // less than a step a sample: 32 bits of fraction
      uint32_t skip = (uint32_t)(((unsigned long long)CPS << 16) / period);
      R.n_phase += skip;
      steps = R.n_phase < skip;
    } else {                                // 16 bits of fraction
      uint32_t frac = (R.n_phase >> 16) + CPS / period;
      steps = frac >> 16;
      R.n_phase = (frac & 0xffff) << 16;
    }
    while (steps--) R.n_sr = (R.n_sr >> 1) | (((R.n_sr ^ (R.n_sr >> tap_bit)) & 1) << 14);
    out[3] = (R.n_sr & 1) ? 0 : nvol;
  }

  if (R.d_len) {
    R.d_phase -= CPS;
    while (R.d_phase < 0) {
      R.d_phase += R.d_freq;
      if (!(R.d_len & 7)) { R.d_byte = prg[(R.d_addr - 0x8000) >> 13][R.d_addr & 0x1fff]; R.d_addr = R.d_addr == 0xffff ? 0x8000 : R.d_addr + 1; }
      if (!--R.d_len) {
        if (R.d_loop) { R.d_addr = R.d_cache_addr; R.d_len = R.d_cache_len; } else break;
      }
      if (R.d_byte & (1 << ((R.d_len & 7) ^ 7))) { if (R.d_value < 0x3f) ++R.d_value; } else if (R.d_value > 0) --R.d_value;
    }
  }
  out[4] = (R.d_reg[1] & 1) + (R.d_value << 1);
}

static uint32_t rnd_state;
static uint32_t rnd() { rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 17; rnd_state ^= rnd_state << 5; return rnd_state; }

static long sounding[5], sounding_of;     // frames in which a channel's samples were not all the same
static int differ(int seed, int frames) {
  struct { int sample, reg, value; } ev[64];
  rnd_state = 0x9e3779b9u * (seed + 1);
  for (int b = 0; b < 4; ++b) for (int i = 0; i < 0x2000; ++i) prg[b][i] = (BYTE)rnd();
  power();
  ref_power();
  for (int f = 0; f < frames; ++f) {
    // this frame's writes: mostly a few, now and then many; mostly at the frame's start, the scanlines going up
    int n = rnd() % 8 == 0 ? rnd() % 64 : rnd() % 6, line = 0, spread = rnd() % 3;
    for (int i = 0; i < n; ++i) {
      int reg = rnd() % 16 == 0 ? 0x15 : rnd() % 20, value = rnd() & 0xff;
      if (reg == 0x15 && rnd() % 4) value |= 0x0f;                        // the channels mostly on
      if ((reg == 3 || reg == 7) && rnd() % 2) value &= 0xfb;             // periods that sound
      if ((reg == 1 || reg == 5) && rnd() % 2) value |= 0x08;
      if (reg == 0x13) value &= 0x0f;                                     // samples that end
      if (spread && rnd() % spread == 0) line += rnd() % (spread == 1 ? 12 : 90);
      if (line > 261) line = 261;
      wr(line, reg, value);
      ev[i].sample = (int)(((uint32_t)line * ((SAMPLES << 16) / 262)) >> 16); ev[i].reg = reg; ev[i].value = value;
    }
    frame();
    int e = 0, quarter = 1;
    for (int s = 0; s < SAMPLES; ++s) {
      BYTE out[5];
      for (; e < n && ev[e].sample <= s; ++e) ref_write(ev[e].reg, ev[e].value);
      ref_sample(out);
      for (int ch = 0; ch < 5; ++ch)
        if (out[ch] != got[ch][s]) {
          fprintf(stderr, "apu-test: seed %d frame %d channel %d sample %d: %d, the reference %d\n", seed, f, ch + 1, s, got[ch][s], out[ch]);
          if (ch < 2 && getenv("APU_DEBUG")) {
            fprintf(stderr, "  ref: reg %02x %02x %02x %02x len %d freq %x env %d/%d/%d sweep %d/%d phase %08x\n", R.p[ch].reg[0], R.p[ch].reg[1], R.p[ch].reg[2], R.p[ch].reg[3], R.p[ch].len, R.p[ch].freq, R.p[ch].env.start, R.p[ch].env.div, R.p[ch].env.decay, R.p[ch].sweep_div, R.p[ch].sweep_reload, R.p[ch].phase);
            fprintf(stderr, "  got: reg %02x %02x %02x %02x len %d freq %x env %d/%d/%d sweep %d/%d (state at the frame's end)\n", ApuPulse[ch].Reg[0], ApuPulse[ch].Reg[1], ApuPulse[ch].Reg[2], ApuPulse[ch].Reg[3], ApuPulse[ch].Atl, (int)ApuPulse[ch].Freq, ApuPulse[ch].Env.Start, ApuPulse[ch].Env.Div, ApuPulse[ch].Env.Decay, ApuPulse[ch].SweepDiv, ApuPulse[ch].SweepReload);
            for (int i = 0; i < n; ++i) fprintf(stderr, "  write %d: sample %d reg %02x = %02x\n", i, ev[i].sample, ev[i].reg, ev[i].value);
            fprintf(stderr, "  got from 150:"); for (int i = 150; i < 300; ++i) fprintf(stderr, "%c", got[ch][i] ? '#' : '.'); fprintf(stderr, "\n");
            fprintf(stderr, "  got levels at 150 %d, 190 %d\n", top(ch, 150, 183), top(ch, 183, 240));
            fprintf(stderr, "  got around:"); for (int i = s - 6; i < s + 10; ++i) if (i >= 0 && i < SAMPLES) fprintf(stderr, " %d", got[ch][i]); fprintf(stderr, "\n");
          }
          return 1;
        }
      if (s + 1 == SAMPLES * quarter / 4) { ref_quarter(); if (!(quarter & 1)) ref_half(); ++quarter; }
    }
    for (int ch = 0; ch < 5; ++ch) sounding[ch] += !flat(ch, 0, SAMPLES);
    ++sounding_of;
    if (ApuC1Atl != R.p[0].len || ApuC2Atl != R.p[1].len || ApuC3Atl != R.t_len || ApuC4Atl != R.n_len || ApuC5DmaLength != R.d_len) {
      fprintf(stderr, "apu-test: seed %d frame %d: the counters %d %d %d %d %d, the reference's %d %d %d %d %d\n", seed, f,
              ApuC1Atl, ApuC2Atl, ApuC3Atl, ApuC4Atl, ApuC5DmaLength, R.p[0].len, R.p[1].len, R.t_len, R.n_len, R.d_len);
      return 1;
    }
  }
  return 0;
}

int main(int argc, char **argv) {
  int frames = argc > 1 ? atoi(argv[1]) : 20000, seeds = argc > 2 ? atoi(argv[2]) : 8, differing = 0;
  sound_tap = tap;
  no_hash = 1;
  facts();
  for (int seed = 0; seed < seeds; ++seed) differing += differ(seed, frames);
  printf("apu-test: %d facts wrong; %d seeds of %d frames against the reference, %d differing\n", bad, seeds, frames, differing);
  printf("apu-test: of the frames compared, a channel sounded in %ld%% %ld%% %ld%% %ld%% %ld%%\n", sounding[0] * 100 / sounding_of,
         sounding[1] * 100 / sounding_of, sounding[2] * 100 / sounding_of, sounding[3] * 100 / sounding_of, sounding[4] * 100 / sounding_of);
  return bad || differing ? 1 : 0;
}
