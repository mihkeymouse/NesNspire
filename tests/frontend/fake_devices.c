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
 *   FAKE_DRIVE=folder                           the USB flash drive: that folder's files are the drive's (without
 *       it there is no drive driver, as on a calculator without a timer); a drive is in from the start unless
 *       FAKE_DRIVE_OUT=1
 *   FAKE_DEVICES="2000:nodrive,6000:drive"      the drive pulled out at 2 s, plugged in at 6 s
 *   FAKE_DRIVE_PULL=N                           the drive leaves by itself once N bytes of its files have been read
 *       (a drive pulled out in the middle of a load); FAKE_DRIVE_BAD=1: a drive that can't be opened until enter
 *       tries it again
 * With FAKE_SOUND_OUT=file the samples taken (16-bit stereo, as the layer would resample them) are written there.
 * At devices_quit a summary goes to the output: "devices: ...". */
#define _GNU_SOURCE   /* (fopencookie: the pretend USB drive's files) */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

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
static unsigned long ff_frames;   /* frames in fast forward (devices_frame's mode 2) */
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

/* the pretend USB drive's plug (the drive itself is further down) */
static int drive_plugged;
static unsigned drive_plugs;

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
    else if (!strcmp(e->what, "drive"))
    {
      if (!drive_plugged)
        drive_plugs++;
      drive_plugged = 1;
    }
    else if (!strcmp(e->what, "nodrive"))
      drive_plugged = 0;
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

/* ---- The USB flash drive: a folder on the PC stands for it. The states and their order are gpSP's
 * (src/ndless/dev/nspire_drive.c, which the calculator runs): a drive that came is "opening" until the list's
 * look or the first file opened on it opens it; every change moves the epoch; a key read or a frame only notices
 * that the plug changed; a drive that went while its game is in memory is said once. Checked here: nothing asks
 * the drive anything (a look, a folder, a file) between a game's first key read and the next pause. ---- */
static const char *drive_root;      /* FAKE_DRIVE, NULL: no driver */
static int drive_state = DEVICES_DRIVE_OFF;
static unsigned drive_epoch_now, drive_seen;     /* drive_seen: the plug's count the state is of (0: out) */
static int drive_from, drive_resident, drive_removed_note, drive_bad, in_game;
static long drive_pull_after = -1;
static unsigned long drive_read_bytes, drive_asks, drive_asks_in_game, drive_lists, drive_opens, drive_removals;

static void drive_ask(void)
{
  drive_asks++;
  if (in_game)
  {
    drive_asks_in_game++;
    order_error("the USB drive asked something inside a game");
  }
}

/* nspire_drive_poll: the plug changed */
static void drive_poll(void)
{
  unsigned now = drive_plugged ? drive_plugs : 0;

  if (!drive_root || now == drive_seen)
    return;
  drive_seen = now;
  drive_epoch_now++;
  drive_state = now ? DEVICES_DRIVE_OPENING : DEVICES_DRIVE_NONE;
  if (!now)
  {
    drive_removals++;
    drive_removed_note = drive_from && drive_resident;
  }
  printf("devices: drive %s at %u ms\n", now ? "in" : "out", (unsigned)fake_ms());
}

/* nspire_drive.c drive_open: the drive's first commands */
static void drive_open(void)
{
  if (drive_state != DEVICES_DRIVE_OPENING)
    return;
  drive_state = drive_bad ? DEVICES_DRIVE_ERROR : DEVICES_DRIVE_READY;
  drive_epoch_now++;
}

int devices_drive_path(const char *path)
{
  return path && !strncmp(path, DEVICES_DRIVE_ROOT, sizeof(DEVICES_DRIVE_ROOT) - 1);
}

int devices_drive_state(void) { return drive_state; }
unsigned devices_drive_epoch(void) { return drive_epoch_now; }

const char *devices_drive_status(void)
{
  return drive_state == DEVICES_DRIVE_OFF ? "No timer: no USB drive" :
         drive_state == DEVICES_DRIVE_NONE ? "Plug in a USB drive (into the adapter or a USB hub)" :
         drive_state == DEVICES_DRIVE_OPENING ? "Opening USB drive..." :
         drive_state == DEVICES_DRIVE_READY ? "USB drive: Fake Drive, 15.6 GB FAT32" : "Can't read the USB drive";
}

int devices_drive_look(void)
{
  unsigned before = drive_epoch_now;

  drive_ask();
  drive_poll();
  drive_open();
  return before != drive_epoch_now;
}

void devices_drive_retry(void)
{
  if (drive_state != DEVICES_DRIVE_ERROR)
    return;
  drive_bad = 0;
  drive_state = DEVICES_DRIVE_OPENING;
  drive_epoch_now++;
}

/* The PC's file for a path on the drive; 0 when it does not fit. */
static int drive_pc_path(char *out, size_t size, const char *path)
{
  return (size_t)snprintf(out, size, "%s%s", drive_root, path + 4) < size;
}

int devices_drive_list(const char *folder, int (*each)(const char *name, int is_dir, void *arg), void *arg)
{
  char pc[1024], one[1400];
  DIR *d;
  struct dirent *e;

  drive_ask();
  drive_lists++;
  if (!each || !devices_drive_path(folder) || drive_state != DEVICES_DRIVE_READY || !drive_plugged ||
      !drive_pc_path(pc, sizeof(pc), folder) || !(d = opendir(pc)))
    return -1;
  while ((e = readdir(d)) != NULL)
  {
    struct stat st;
    if (e->d_name[0] == '.')
      continue;
    snprintf(one, sizeof(one), "%s/%s", pc, e->d_name);
    if (stat(one, &st) != 0)
      continue;
    if (!each(e->d_name, S_ISDIR(st.st_mode), arg))
      break;
  }
  closedir(d);
  return 0;
}

/* A file of the drive as a stream: the PC's file while the drive that was in at its opening still is. */
struct drive_file { FILE *f; unsigned plug; };

static int drive_file_gone(const struct drive_file *c)
{
  return !drive_plugged || drive_plugs != c->plug;
}

static ssize_t drive_file_read(void *cookie, char *buf, size_t count)
{
  struct drive_file *c = (struct drive_file *)cookie;
  size_t got;

  drive_ask();
  if (drive_pull_after >= 0 && !drive_file_gone(c) && drive_read_bytes + count > (unsigned long)drive_pull_after)
  {
    /* pulled out in the middle of this read: what came before it is in the buffer, the read fails */
    drive_plugged = 0;
    drive_pull_after = -1;
  }
  if (drive_file_gone(c))
  {
    errno = EIO;
    return -1;
  }
  got = fread(buf, 1, count, c->f);
  drive_read_bytes += got;
  return (ssize_t)got;
}

static int drive_file_seek(void *cookie, off64_t *offset, int whence)
{
  struct drive_file *c = (struct drive_file *)cookie;

  if (fseek(c->f, (long)*offset, whence) != 0)
    return -1;
  *offset = ftell(c->f);
  return 0;
}

static int drive_file_close(void *cookie)
{
  struct drive_file *c = (struct drive_file *)cookie;

  fclose(c->f);
  free(c);
  return 0;
}

FILE *devices_drive_fopen(const char *path)
{
  static const cookie_io_functions_t io = { drive_file_read, NULL, drive_file_seek, drive_file_close };
  char pc[1024];
  struct drive_file *c;
  FILE *stream;

  drive_ask();
  drive_opens++;
  if (!devices_drive_path(path) || !drive_root)
    return NULL;
  drive_poll();
  drive_open();
  if (drive_state != DEVICES_DRIVE_READY || !drive_plugged || !drive_pc_path(pc, sizeof(pc), path) ||
      !(c = (struct drive_file *)malloc(sizeof(*c))))
    return NULL;
  c->plug = drive_plugs;
  if (!(c->f = fopen(pc, "rb")) || !(stream = fopencookie(c, "rb", io)))
  {
    if (c->f)
      fclose(c->f);
    free(c);
    return NULL;
  }
  setvbuf(stream, NULL, _IONBF, 0);
  return stream;
}

void devices_drive_game_begin(const char *path)
{
  drive_from = devices_drive_path(path);
  drive_resident = drive_removed_note = 0;
}

void devices_drive_game_end(int loaded) { drive_resident = drive_from && loaded; }

const char *devices_drive_load_error(void)
{
  return drive_from && !drive_plugged ? "The USB drive was removed while the game was loading. Replug it and try "
                                        "again." : NULL;
}

static void drive_start(void)
{
  const char *s = getenv("FAKE_DRIVE");

  if (!s || !s[0])
    return;
  drive_root = s;
  drive_state = DEVICES_DRIVE_NONE;
  drive_bad = getenv("FAKE_DRIVE_BAD") != NULL;
  if ((s = getenv("FAKE_DRIVE_PULL")) != NULL)
    drive_pull_after = atol(s);
  if (!getenv("FAKE_DRIVE_OUT"))
  {
    drive_plugged = 1;
    drive_plugs++;
  }
}

/* nspire_drive_frame: the plug again, and the removal said once */
static void drive_frame(void)
{
  drive_poll();
  if (drive_removed_note)
  {
    drive_removed_note = 0;
    say("USB drive removed; game is in memory");
    printf("devices: said \"USB drive removed; game is in memory\" at %u ms\n", (unsigned)fake_ms());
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
  drive_start();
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

int devices_controllers(struct nes_pad_line *out, int max)
{
  int n = 0, p;
  for (p = 0; p < 2 && n < max; p++)
    if (pad_in[p])
    {
      snprintf(out[n].name, sizeof(out[n].name), "Test pad");
      out[n].player = (uint8_t)(p + 1);
      out[n].bluetooth = 0;
      n++;
    }
  return n;
}

static int hotkeys;

void devices_hotkey(void)
{
  hotkeys++;
}

void devices_poll(int game)
{
  if (!started)
    order_error("devices_poll before devices_start");
  script_run();
  drive_poll();
  in_game = game != 0;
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
  drive_frame();
  render(mode && volume && adapter_in);
  last_mode = mode;
  if (mode)
    frames++;
  if (mode == 2)
    ff_frames++;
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
  in_game = 0;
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
  printf("devices: fast forward frames %lu\n", ff_frames);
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
  if (drive_root)
    printf("devices: drive asked %lu times (%lu inside a game): %lu folders listed, %lu files opened, %lu bytes read; "
           "out %lu times\n", drive_asks, drive_asks_in_game, drive_lists, drive_opens, drive_read_bytes,
           drive_removals);
  if (bt_lists)
    printf("devices: bt %s at the end, %lu searches by the page, the list read %lu times\n", bt_is_on ? "on" : "off",
           bt_searches, bt_lists);
  if (order_errors || pushed_while_muted || not_mono)
    printf("devices: CONTRACT BROKEN %lu times, first: %s\n", order_errors, order_first);
  else
    printf("devices: contract ok\n");
}
