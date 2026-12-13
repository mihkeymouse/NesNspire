/* nes_devices.h on the PC (tests/frontend/run.sh): no calculator, no USB. The frontend's sound path is the real one
 * (src/ndless/nes_sound.c: the mixer's ring the device layer reads); this file stands where the layer's
 * nspire_audio.c stands and does what that does to the frontend: asks for the sound (sound_set_output_enabled)
 * while a pretend adapter streams, the volume isn't 0 and the game runs, takes each frame's samples out of the
 * ring (sound_samples_ready, sound_read_samples) and keeps count of them. It also checks the order of the calls a
 * frame makes (nes_devices.h's rules) and that files are written inside the write bracket.
 *
 * The devices are scripted by the environment, times in ms on the test's clock like the key script's:
 *   FAKE_DEVICES="4000:audio,9000:noaudio"      a sound adapter plugged in at 4 s, pulled at 9 s
 * With FAKE_SOUND_OUT=file the samples taken (16-bit stereo, as the layer would resample them) are written there.
 * At devices_quit a summary goes to the output: "devices: ...". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/ndless/dev_compat.h"
#include "../../src/ndless/nes_devices.h"

uint32_t fake_ms(void);   /* fake_platform.cpp: the test's clock, without moving it */
extern int APU_Mute;      /* the core's (src/InfoNES.cpp) */

#define EVENTS 32
static struct event { uint32_t ms; char what[24]; int done; } events[EVENTS];
static int n_events;

static const struct devices_host *host;
static int started, quit_done;
static int adapter_in, volume = 14, rendering, last_mode;
static FILE *sound_out;

/* what the summary says */
static unsigned long frames, sound_frames, samples, clipped, not_mono, mute_switches, sum_abs;
static unsigned long writes, write_depth_max, polls_game, polls_menu, menu_ticks, pauses, os_times, points[3];
static unsigned long pushed_while_muted, order_errors, ff_sound_frames;
static int peak, per_frame_min = 1 << 30, per_frame_max, write_depth;
static int step;   /* a frame's calls: 0 none yet, 1 frame_end, 2 polled, 3 devices_frame, 4 os_time, 5 started */
static char order_first[96];

static void order_error(const char *what)
{
  if (!order_errors++)
    snprintf(order_first, sizeof(order_first), "%s (after step %d, frame %lu)", what, step, frames);
}

static void say(const char *text)
{
  if (host && host->message)
    host->message(text);
}

static void script_read(void)
{
  const char *s = getenv("FAKE_DEVICES");

  while (s && *s && n_events < EVENTS)
  {
    char *end;
    struct event *e = &events[n_events];
    size_t n;
    e->ms = (uint32_t)strtoul(s, &end, 10);
    if (*end != ':')
      break;
    s = end + 1;
    n = strcspn(s, ",");
    snprintf(e->what, sizeof(e->what), "%.*s", (int)(n < sizeof(e->what) - 1 ? n : sizeof(e->what) - 1), s);
    n_events++;
    s += n;
    if (*s == ',')
      s++;
  }
}

static void script_run(void)
{
  uint32_t now = fake_ms();
  int i;

  for (i = 0; i < n_events; i++)
  {
    struct event *e = &events[i];
    if (e->done || now < e->ms)
      continue;
    e->done = 1;
    if (!strcmp(e->what, "audio"))
      adapter_in = 1;
    else if (!strcmp(e->what, "noaudio"))
    {
      if (adapter_in)
        say("USB sound disconnected");
      adapter_in = 0;
    }
    printf("devices: %s at %u ms\n", e->what, (unsigned)now);
  }
}

void devices_first(void) {}

const char *devices_start(const struct devices_host *h)
{
  const char *out = getenv("FAKE_SOUND_OUT");

  host = h;
  started = 1;
  script_read();
  if (out && out[0])
    sound_out = fopen(out, "wb");
  return NULL;
}

void devices_sound_volume(int v)
{
  volume = v < 0 ? 0 : v > 20 ? 20 : v;
}

int devices_sound_playing(void)
{
  return rendering;
}

const char *devices_sound_status(void)
{
  return adapter_in ? "USB audio connected: 48000 Hz" : "Plug in a USB audio adapter";
}

/* nspire_audio_frame_begin's part of the bargain: the sound wanted or not for the frame to come */
static void render(int want)
{
  if (want == rendering)
    return;
  sound_discard_samples();
  sound_set_output_enabled(want);
  rendering = want;
  mute_switches++;
}

void devices_poll(int game)
{
  if (!started)
    order_error("devices_poll before devices_start");
  script_run();
  if (game)
  {
    polls_game++;
    if (step != 1)
      order_error("a game's key read not right after devices_frame_end");
    step = 2;
  }
  else
    polls_menu++;
}

void devices_frame(int mode)
{
  static int was_in;

  if (step != 2)
    order_error("devices_frame without the frame's key read");
  step = 3;
  if (adapter_in && !was_in)
    say(volume ? "USB sound connected" : "USB sound connected (Volume 0/20)");
  was_in = adapter_in;
  render(mode && volume && adapter_in);
  last_mode = mode;
  if (mode)
    frames++;
}

int devices_os_time(uint32_t due, int paced)
{
  (void)due;
  (void)paced;
  if (step != 3)
    order_error("devices_os_time without devices_frame");
  step = 4;
  os_times++;
  /* the frontend's switch came between devices_frame and here */
  if (APU_Mute != !rendering)
    order_error("APU_Mute doesn't follow devices_sound_wanted");
  return 0;
}

void devices_os_point(int where)
{
  if (where < 0 || where > 2)
  {
    order_error("devices_os_point: no such point");
    return;
  }
  points[where]++;
  if (where == DEVICES_OSP_START)
  {
    if (step != 4)
      order_error("the frame's start without devices_os_time");
    step = 5;
  }
  else if (step != 5 && step != 0)   /* (0: a game's first frame is drawn before its first vertical blank) */
    order_error("a picture's point outside a frame");
}

/* nspire_audio_frame_end's: the frame's samples taken out of the mixer's ring */
void devices_frame_end(void)
{
  s16 *ring, lr[2 * 512];
  u32 base, ready, n, i;
  int got = 0;

  if (step != 0 && step != 5)
    order_error("devices_frame_end not after a started frame");
  step = 1;
  ready = sound_samples_ready(&ring, &base);
  if (ready && !rendering)
    pushed_while_muted++;
  while ((n = sound_read_samples(lr, 512)) != 0)
  {
    got += (int)n;
    for (i = 0; i < n; i++)
    {
      int l = lr[2 * i], r = lr[2 * i + 1], a = l < 0 ? -l : l;
      if (l != r)
        not_mono++;
      if (a > peak)
        peak = a;
      if (a >= 2047 * 16)
        clipped++;
      sum_abs += (unsigned long)a;
    }
    if (sound_out)
      fwrite(lr, 4, n, sound_out);
  }
  if (rendering && frames > 0 && last_mode)
  {
    /* (the first frame after the sound was asked for has no samples yet: they are made in the frame to come) */
    if (got)
    {
      sound_frames++;
      if (last_mode == 2)
        ff_sound_frames++;
      if (got < per_frame_min)
        per_frame_min = got;
      if (got > per_frame_max)
        per_frame_max = got;
    }
    samples += (unsigned long)got;
  }
}

void devices_pause(void)
{
  pauses++;
  render(0);
  last_mode = 0;
}

void devices_menu_tick(void)
{
  menu_ticks++;
}

void devices_os_dialog(int open)
{
  (void)open;
}

void devices_write_begin(const char *what)
{
  if (!what || !what[0])
    order_error("devices_write_begin without a name");
  writes++;
  if (++write_depth > (int)write_depth_max)
    write_depth_max = (unsigned long)write_depth;
}

void devices_write_end(void)
{
  if (--write_depth < 0)
    order_error("devices_write_end without a begin");
}

int devices_write_quiet(void)
{
  return !adapter_in || quit_done;
}

void devices_quit(void)
{
  quit_done = 1;
  if (write_depth)
    order_error("a write bracket left open");
  if (sound_out)
    fclose(sound_out);
  printf("devices: frames %lu, with sound %lu (fast forward %lu), samples %lu (a frame: %d..%d), peak %d, mean %lu, "
         "clipped %lu, left!=right %lu\n", frames, sound_frames, ff_sound_frames, samples,
         sound_frames ? per_frame_min : 0, per_frame_max, peak, samples ? sum_abs / samples : 0, clipped, not_mono);
  printf("devices: sound switched %lu times, pushed while muted %lu; key reads %lu game, %lu menu (%lu menu ticks); "
         "pauses %lu; write brackets %lu; os_time %lu, points %lu start %lu present %lu flip\n", mute_switches,
         pushed_while_muted, polls_game, polls_menu, menu_ticks, pauses, writes, os_times, points[0], points[1],
         points[2]);
  if (order_errors || pushed_while_muted || not_mono)
    printf("devices: CONTRACT BROKEN %lu times, first: %s\n", order_errors, order_first);
  else
    printf("devices: contract ok\n");
}
