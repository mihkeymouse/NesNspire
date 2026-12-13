/* The NES sound chip's frames as gpSP's device layer takes a game's sound (dev_compat.h "The game's sound"; gpSP's
 * sound.c is the GBA's mixer): a ring of stereo frames, int16 left and right in 12 bits (the layer clamps to
 * +-2047 and scales by 16), read in place by the vendored one-pass mixer (dev/nspire_audio_mix.h: resampled to the
 * adapter's rate, the volume, into the USB ring) or by Bluetooth's (dev/nspire_bt_glue.c).
 *
 * InfoNES gives a frame's sound as five channels of unsigned bytes (the two pulses and the triangle 0..255, the
 * noise 0..165, the DPCM's level 0..127, which weighs 8 times as much: InfoNES_pAPU.h, APU_MIX; a Disk System game's
 * own channel is added to the DPCM's, 0..63 more): their weighted sum,
 * less its slow average (the sum is never negative: without this the speaker would sit off centre and click at
 * every start and stop), times 2. With the layer's 16 that is tests/host_main.cpp's 32 a step. The layer clamps:
 * a pulse, the triangle and the noise at their loudest together stay inside (2 * 930 against 2047 less the
 * average), a DPCM level thrown from one end to the other does not, as on the NES.
 *
 * The cost (devices_sound_samples, a frame of 735 samples): one loop of five byte loads, a shift, four adds, the average's
 * two shifts and a word store; no call, no division. C99 like the layer: built for the calculator and for the PC
 * tests (tests/frontend). */
#include <string.h>

#include "dev_compat.h"
#include "nes_devices.h"
#include "pacer.h"

/* (dev/nspire_audio.c's rate control takes a game frame as dev_compat.h's FRAME_Q8 ticks) */
typedef char frame_q8_is_the_pacers[FRAME_Q8 == PACER_FRAME_TICKS_FP >> 8 ? 1 : -1];

#define MIX_FRAMES (BUFFER_SIZE / 2)
typedef uint32_t __attribute__((may_alias)) mix_word;   /* a frame: left, right */

static s16 mix_ring[BUFFER_SIZE] __attribute__((aligned(4)));
static u32 mix_base;    /* the oldest frame's first word (even) */
static u32 mix_fill;    /* frames held */
static int32_t mix_dc;  /* the sum's slow average, times 512 */
static int wanted;      /* the layer takes the sound (sound_set_output_enabled) */

u32 sound_frequency = 44173;
u32 sound_output_generation;

/* (InfoNES_pAPU.h's APU_DPCM_WEIGHT_SHIFT: this file is C, that header the emulator's C++) */
#define NES_DPCM_SHIFT 3

#define DC_SHIFT 10   /* the average follows in 1024 samples: under 7 Hz at 44.1 kHz */

void devices_sound_open(int samples_per_frame)
{
  /* the chip makes samples_per_frame a frame, the NES 60.0988 frames a second (pacer.h): 735 a frame is 44173 */
  if (samples_per_frame > 0)
    sound_frequency = (u32)(((uint64_t)samples_per_frame * TICK_HZ * 65536u + PACER_FRAME_TICKS_FP / 2) /
                            PACER_FRAME_TICKS_FP);
  devices_sound_restart();
}

void devices_sound_restart(void)
{
  sound_output_generation++;
  mix_fill = 0;
  mix_dc = 0;
}

int devices_sound_wanted(void)
{
  return wanted;
}

void devices_sound_samples(int count, const uint8_t *w1, const uint8_t *w2, const uint8_t *w3, const uint8_t *w4,
                           const uint8_t *w5)
{
  mix_word *ring = (mix_word *)mix_ring;
  u32 n = count > 0 ? (u32)count : 0, at, run;
  int32_t dc = mix_dc;

  if (!wanted || !n)
    return;
  if (n > MIX_FRAMES)
    n = MIX_FRAMES;
  if (mix_fill + n > MIX_FRAMES)
  {
    /* nobody took the frames before (the layer takes them every frame): the oldest go */
    u32 drop = mix_fill + n - MIX_FRAMES;
    mix_base = (mix_base + 2 * drop) & (BUFFER_SIZE - 1);
    mix_fill -= drop;
  }
  at = ((mix_base >> 1) + mix_fill) & (MIX_FRAMES - 1);
  mix_fill += n;
  while (n)
  {
    mix_word *out = ring + at, *end;
    run = MIX_FRAMES - at < n ? MIX_FRAMES - at : n;
    end = out + run;
    do
    {
      int32_t y = (int32_t)(*w1++ + *w2++ + *w3++ + *w4++ + ((uint32_t)*w5++ << NES_DPCM_SHIFT)) * 512 - dc;
      uint32_t v = (uint32_t)(y >> 8) & 0xFFFFu;
      dc += y >> DC_SHIFT;
      *out++ = v | v << 16;
    } while (out != end);
    at = 0;
    n -= run;
  }
  mix_dc = dc;
}

/* ---- the layer's side (dev_compat.h) ---- */
u32 sound_samples_ready(s16 **buffer, u32 *base)
{
  *buffer = mix_ring;
  *base = mix_base;
  return mix_fill;
}

void sound_samples_taken(u32 frames)
{
  if (frames > mix_fill)
    frames = mix_fill;
  mix_base = (mix_base + 2 * frames) & (BUFFER_SIZE - 1);
  mix_fill -= frames;
}

/* (the layer's three-pass way, when its one pass can't: gpSP's sound.c loop) */
u32 sound_read_samples(s16 *out, u32 frames)
{
  u32 i;

  if (frames > mix_fill)
    frames = mix_fill;
  for (i = 0; i < 2 * frames; i++)
  {
    int32_t v = mix_ring[(mix_base + i) & (BUFFER_SIZE - 1)];
    mix_ring[(mix_base + i) & (BUFFER_SIZE - 1)] = 0;
    if ((v >> 11) != (v >> 31))
      v = (v >> 31) ^ 2047;
    out[i] = (s16)(v * 16);
  }
  sound_samples_taken(frames);
  return frames;
}

void sound_discard_samples(void)
{
  mix_fill = 0;
}

void sound_set_output_enabled(int enabled)
{
  wanted = enabled != 0;
}
