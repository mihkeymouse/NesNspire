/* nes_devices.h on the PC (tests/frontend/run.sh): no calculator, no USB. The frontend's sound path is the real one
 * (src/ndless/nes_sound.c: the mixer's ring the device layer reads); this file stands where the layer's
 * nspire_audio.c stands and does what that does to the frontend: asks for the sound (sound_set_output_enabled)
 * while a pretend adapter streams, the volume isn't 0 and the game runs, takes each frame's samples out of the
 * ring (sound_samples_ready, sound_read_samples) and keeps count of them. It also checks the order of the calls a
 * frame makes (nes_devices.h's rules) and that files are written inside the write bracket.
 *
 * The devices are scripted by the environment, times in ms on the test's clock like the key script's:
 *   FAKE_DEVICES="4000:audio,9000:noaudio"      a sound adapter plugged in at 4 s, pulled at 9 s
 *   FAKE_BT=1                                   Bluetooth: Settings has its tile and its page, over made-up devices
 *       (gpSP's PC stand-ins): what the page asks is printed ("devices: bt pair Pro Controller")
 *   FAKE_DEVICES="3000:p1=START,3100:p1=,5000:p2=RIGHT+EAST"   player 1's controller's buttons (nes_devices.h's
 *       names without DEVICES_PAD_; "p1=" lets all go), player 2's; a player has a controller from its first event
 * With FAKE_SOUND_OUT=file the samples taken (16-bit stereo, as the layer would resample them) are written there.
 * At devices_quit a summary goes to the output: "devices: ...". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/ndless/dev_compat.h"
#include "../../src/ndless/nes_devices.h"
#include "../../src/ndless/menu/nes_menu.h"

uint32_t fake_ms(void);   /* fake_platform.cpp: the test's clock, without moving it */
extern int nes_sound_listening;   /* the frontend's (src/ndless/InfoNES_System_Ndless.cpp) */
/* what the frontend gave the game for its two pads at the last vertical blank (src/InfoNES_Types.h's DWORD) */
#include <limits.h>
#if UINT_MAX >= 0xFFFFFFFFu
extern unsigned int PAD1_Latch, PAD2_Latch;
#else
extern unsigned long PAD1_Latch, PAD2_Latch;
#endif
static unsigned char seen[2][48];   /* each player's pad as the game got it: every change, in order */
static int n_seen[2];

static void note_latches(void)
{
  unsigned v[2], p;

  v[0] = (unsigned)PAD1_Latch & 0xFF;
  v[1] = (unsigned)PAD2_Latch & 0xFF;
  for (p = 0; p < 2; p++)
    if (n_seen[p] < (int)sizeof(seen[p]) && (n_seen[p] ? seen[p][n_seen[p] - 1] != v[p] : v[p] != 0))
      seen[p][n_seen[p]++] = (unsigned char)v[p];
}

#define EVENTS 32
static struct event { uint32_t ms; char what[24]; int done; } events[EVENTS];
static int n_events;

static const struct devices_host *host;
static int started, quit_done;
static int adapter_in, volume = 14, rendering, last_mode;
static uint32_t pad_buttons[2];
static int pad_in[2];
static unsigned long pad_reads;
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

static uint32_t buttons_of(const char *s)
{
  static const struct { const char *name; uint32_t bit; } names[] = {
    { "UP", DEVICES_PAD_UP }, { "DOWN", DEVICES_PAD_DOWN }, { "LEFT", DEVICES_PAD_LEFT }, { "RIGHT", DEVICES_PAD_RIGHT },
    { "SOUTH", DEVICES_PAD_SOUTH }, { "EAST", DEVICES_PAD_EAST }, { "WEST", DEVICES_PAD_WEST },
    { "NORTH", DEVICES_PAD_NORTH }, { "L1", DEVICES_PAD_L1 }, { "R1", DEVICES_PAD_R1 }, { "SELECT", DEVICES_PAD_SELECT },
    { "START", DEVICES_PAD_START }, { "HOME", DEVICES_PAD_HOME },
  };
  uint32_t b = 0;
  size_t i;

  while (*s)
  {
    size_t n = strcspn(s, "+");
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
      if (strlen(names[i].name) == n && !strncmp(s, names[i].name, n))
        b |= names[i].bit;
    s += n;
    if (*s == '+')
      s++;
  }
  return b;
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
    else if (e->what[0] == 'p' && (e->what[1] == '1' || e->what[1] == '2') && e->what[2] == '=')
    {
      int p = e->what[1] - '1';
      if (!pad_in[p])
        say(p ? "Controller 2 connected" : "Controller 1 connected");
      pad_in[p] = 1;
      pad_buttons[p] = buttons_of(e->what + 3);
    }
    printf("devices: %s at %u ms\n", e->what, (unsigned)now);
  }
}

void devices_first(void) {}

/* ---- Bluetooth: made-up devices (gpSP's PC stand-ins, its nspire_devices.c): the owner's two controllers (a
 * DualSense, paired and connected; a Switch Pro Controller), earbuds with a weak signal, a controller heard by
 * its address only, a TV, and one with a long name. The page's asks are printed and done at once. ---- */
static nes_bt_device bt_mock[] = {
  { "DualSense Wireless Controller", "A0:5A:5D:11:22:33", "Controller", NES_BT_CONNECTED, 1, 0, -50, 0 },
  { "Pro Controller", "98:B6:E9:44:55:66", "Controller", NES_BT_FOUND, 1, 0, -60, 0 },
  { "Galaxy Buds2", "2C:BE:EB:77:88:99", "Headphones", NES_BT_FOUND, 1, 1, -80, 0 },
  { "", "44:16:22:5A:7B:01", "Controller", NES_BT_FOUND, 1, 0, -52, 0 },
  { "[LG] webOS TV OLED77B2AUA", "80:5B:65:56:47:E7", "TV", NES_BT_FOUND, 0, 0, -66, 0 },
  { "Living Room Soundbar Remote Control", "D4:3A:2C:0F:1E:2D", "", NES_BT_FOUND, 0, 0, -71, 0 },
};
#define BT_MOCKS ((int)(sizeof(bt_mock) / sizeof(bt_mock[0])))
static int bt_is_on, bt_is_searching;
static unsigned long bt_searches, bt_lists;
static char bt_said[80];

static nes_bt_device *bt_find(const char *address)
{
  int i;
  for (i = 0; i < BT_MOCKS; i++)
    if (!strcmp(bt_mock[i].address, address))
      return &bt_mock[i];
  return NULL;
}

static const char *bt_name(const nes_bt_device *d) { return d->name[0] ? d->name : d->address; }
static int mock_present(void) { return 1; }
static int mock_on(void) { return bt_is_on; }
static void mock_set_on(int on)
{
  bt_is_on = on;
  bt_said[0] = 0;
  printf("devices: bt switch %s\n", on ? "on" : "off");
}
static int mock_searching(void) { return bt_is_on && bt_is_searching; }
static void mock_search(int start)
{
  if (start)
    bt_searches++;
  if (start == 1)
    printf("devices: bt search asked\n");
  bt_is_searching = start != 0;
}
static int mock_devices(nes_bt_device *out, int max)
{
  int n = !bt_is_on ? 0 : BT_MOCKS < max ? BT_MOCKS : max;
  bt_lists++;
  memcpy(out, bt_mock, (size_t)n * sizeof(bt_mock[0]));
  return n;
}
static int mock_pair(const char *address)
{
  nes_bt_device *d = bt_find(address);
  if (!d)
    return 0;
  d->state = NES_BT_CONNECTED;
  snprintf(bt_said, sizeof(bt_said), "%.40s connected", bt_name(d));
  printf("devices: bt pair %s\n", bt_name(d));
  return 1;
}
static int mock_connect(const char *address, int on)
{
  nes_bt_device *d = bt_find(address);
  if (!d)
    return 0;
  d->state = on ? NES_BT_CONNECTED : NES_BT_PAIRED;
  bt_said[0] = 0;
  printf("devices: bt %s %s\n", on ? "connect" : "disconnect", bt_name(d));
  return 1;
}
static int mock_forget(const char *address)
{
  nes_bt_device *d = bt_find(address);
  if (!d)
    return 0;
  d->state = NES_BT_FOUND;
  bt_said[0] = 0;
  printf("devices: bt forget %s\n", bt_name(d));
  return 1;
}
static const char *mock_status(void) { return bt_said[0] ? bt_said : NULL; }

const struct nes_bt_ops *devices_bluetooth(void)
{
  static const nes_bt_ops ops = { mock_present, mock_on, mock_set_on, mock_searching, mock_search, mock_devices,
                                  mock_pair, mock_connect, mock_forget, mock_status, NULL, NULL, NULL };
  const char *s = getenv("FAKE_BT");
  return s && s[0] ? &ops : NULL;
}

void devices_bluetooth_set(int on)
{
  if (!started)
    printf("devices: bt %s at the start\n", on ? "on" : "off");
  else if (bt_is_on != (on != 0))
    printf("devices: bt setting %d\n", on != 0);
  bt_is_on = on != 0;
}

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

uint32_t devices_pad(int player)
{
  pad_reads++;
  return player == 0 || player == 1 ? pad_buttons[player] : 0;
}

const char *devices_pad_status(void)
{
  return pad_in[0] && pad_in[1] ? "1: Test pad  2: Test pad" : pad_in[0] ? "Controller 1: Test pad" :
         pad_in[1] ? "Controller 2: Test pad" : "A USB controller plays too: plug one in";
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
  if (nes_sound_listening != rendering)
    order_error("nes_sound_listening doesn't follow devices_sound_wanted");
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
  note_latches();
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
  {
    int p, i;
    for (p = 0; p < 2; p++)
    {
      printf("devices: player %d's pad as the game got it:", p + 1);
      for (i = 0; i < n_seen[p]; i++)
        printf(" %02x", seen[p][i]);
      printf("%s\n", n_seen[p] ? "" : " nothing");
    }
  }
  if (bt_lists)
    printf("devices: bt %s at the end, %lu searches by the page, the list read %lu times\n", bt_is_on ? "on" : "off",
           bt_searches, bt_lists);
  if (order_errors || pushed_while_muted || not_mono)
    printf("devices: CONTRACT BROKEN %lu times, first: %s\n", order_errors, order_first);
  else
    printf("devices: contract ok\n");
}
