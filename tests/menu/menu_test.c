/* The menu on the PC: menu_port.h for a test, with scripted keys in virtual time, and a fake host with a few
 * save slots. tests/menu/run.sh builds it, draws every screen with it and checks what nes_menu_run returns.
 *
 *   menu-test [options] menu "SCRIPT"      run the menu with the keys of SCRIPT; prints what was shown at each
 *                                          mark, what the host was asked to do, the result and the settings
 *   menu-test [options] osd                the game's picture with the fps and a message over it, and their clock
 *   menu-test settings FILE                the settings' round trip through nes_settings_save / load on FILE
 *
 * Options:  --out DIR            where shots go (PPM, 320 x 240; run.sh turns them into PNG)
 *           --picture FILE.ppm   the paused game (256 x 240, as build/host/nes-host -p writes it)
 *           --title NAME         the game's name
 *           --slot N:FILE.ppm:AGE   slot N (from 1) holds a save with this picture, AGE seconds old (0: its time
 *                                isn't known)
 *           --slots N            how many slots there are (9)
 *           --fail save|load|delete   the host's call fails
 *           --held KEY           KEY is down when the menu opens, and for the first 12 frames
 *           --set v,s,f,c,p,e    the settings the menu starts with (else the defaults)
 *           --disk N:S           a Disk System game on N sides, side S in the drive (from 0; -1: none)
 *           --pad NAME           a USB controller is in (player 1, then 2, ...); --btpad NAME: a Bluetooth one
 *           --bt                 Bluetooth, with made-up devices (Settings gets its tile)
 *
 * SCRIPT: words separated by spaces. A key's name (up down left right enter esc menu s d del shift tab) is a
 * tap: down for 2 frames, up for 3. KEY*N: held for N frames. +KEY: down from here on, under the keys that
 * follow; -KEY: let go. key:N: a tap of the calculator's key number N (nes_platform.h's) that is none of the
 * menu's keys; pad:N: of a controller's button N (1 + its bit). wait:N: N frames with no key. shot:NAME: the
 * screen as it is then goes to DIR/NAME.ppm. ?: what is shown then (ui_shown) is printed. Time is the script's:
 * a frame is 1/60 s, whatever the PC does. */

#include "../../src/ndless/menu/menu_port.h"
#include "../../src/ndless/menu/nes_menu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern char ui_shown[32];

/* ---- the port ---- */

static uint16_t frame[320 * 240];
static uint32_t ticks = 1000;
static const uint32_t time_base = 1797100000u;   /* 2026-12-12, about */
static int presents;

#define POLLS_MAX 20000
static uint16_t line_keys[POLLS_MAX];        /* the keys down at each poll */
static uint8_t line_raw[POLLS_MAX];          /* key:N, down at that poll */
static uint8_t line_pad[POLLS_MAX];          /* pad:N, down at that poll */
static char *line_shot[POLLS_MAX];           /* a shot taken before that poll */
static uint8_t line_mark[POLLS_MAX];         /* ui_shown printed before that poll */
static int line_count, poll_at = -1;
static uint16_t keys_now, keys_before;
static uint8_t raw_now, raw_before, pad_now, pad_before;
static const char *out_dir = ".";
static int after_end;

static void write_ppm(const char *name, const uint16_t *f)
{
  char path[512];
  FILE *fp;
  int i;
  snprintf(path, sizeof(path), "%s/%s.ppm", out_dir, name);
  fp = fopen(path, "wb");
  if (!fp)
  {
    fprintf(stderr, "menu-test: can't write %s\n", path);
    exit(2);
  }
  fprintf(fp, "P6\n320 240\n255\n");
  for (i = 0; i < 320 * 240; i++)
  {
    unsigned c = f[i], r = c >> 11, g = (c >> 5) & 63, b = c & 31;
    unsigned char rgb[3];
    rgb[0] = (unsigned char)(r << 3 | r >> 2);
    rgb[1] = (unsigned char)(g << 2 | g >> 4);
    rgb[2] = (unsigned char)(b << 3 | b >> 2);
    fwrite(rgb, 1, 3, fp);
  }
  fclose(fp);
}

uint16_t *menu_port_screen(void)
{
  return frame;
}

void menu_port_present(void)
{
  presents++;
}

void menu_port_poll(void)
{
  poll_at++;
  keys_before = keys_now;
  raw_before = raw_now;
  pad_before = pad_now;
  raw_now = pad_now = 0;
  if (poll_at < line_count)
  {
    if (line_shot[poll_at])
    {
      write_ppm(line_shot[poll_at], frame);
      printf("shot %s %s\n", line_shot[poll_at], ui_shown);
    }
    if (line_mark[poll_at])
      printf("at %s\n", ui_shown);
    keys_now = line_keys[poll_at];
    raw_now = line_raw[poll_at];
    pad_now = line_pad[poll_at];
    return;
  }
  keys_now = 0;
  if (++after_end > 600)
  {
    printf("the menu is still open 10 s after the script's end (%s)\n", ui_shown);
    exit(3);
  }
}

int menu_port_down(int key)
{
  return (keys_now >> key) & 1;
}

int menu_port_pressed(int key)
{
  return ((keys_now & ~keys_before) >> key) & 1;
}

/* the calculator's numbers of the menu's keys (as the frontend has them: a menu key is that key too) */
static const uint8_t key_raw[MK_COUNT] = { 113, 117, 119, 115, 2, 104, 102, 23, 67, 90, 121, 106 };

int menu_port_key_new(void)
{
  int k;
  if (raw_now && raw_now != raw_before)
    return raw_now;
  for (k = 0; k < MK_COUNT; k++)
    if (menu_port_pressed(k))
      return key_raw[k];
  return 0;
}

int menu_port_pad_new(void)
{
  return pad_now && pad_now != pad_before ? pad_now : 0;
}

#define PADS 4
static const char *pad_names[PADS];
static int pad_bluetooth[PADS], pad_count;

const char *menu_port_pad_name(void)
{
  return pad_count ? pad_names[0] : NULL;
}

uint32_t menu_port_ticks(void)
{
  return ticks;
}

void menu_port_wait_until(uint32_t tick)
{
  if ((int32_t)(tick - ticks) > 0)
    ticks = tick;
}

uint32_t menu_port_time(void)
{
  return time_base + ticks / 32768;
}

/* ---- the script ---- */

static const char *const key_names[MK_COUNT] = { "up", "down", "left", "right", "enter", "esc", "menu", "s", "d",
                                                 "del", "shift", "tab" };

static int key_of(const char *name, size_t n)
{
  int k;
  for (k = 0; k < MK_COUNT; k++)
    if (strlen(key_names[k]) == n && !strncmp(key_names[k], name, n))
      return k;
  return -1;
}

static unsigned kept_down;   /* +KEY */

static void line_add(unsigned keys, int frames)
{
  while (frames-- > 0 && line_count < POLLS_MAX - 1)
    line_keys[line_count++] = (uint16_t)(keys | kept_down);
}

static void script_read(const char *script, int held)
{
  char word[128];
  /* poll 0 is the menu's own first look at the keys */
  line_add(held >= 0 ? 1u << held : 0, held >= 0 ? 12 : 1);
  line_add(0, 3);
  while (*script)
  {
    size_t n = 0;
    while (*script == ' ' || *script == '\n')
      script++;
    while (*script && *script != ' ' && *script != '\n' && n + 1 < sizeof(word))
      word[n++] = *script++;
    word[n] = 0;
    if (!n)
      break;
    if (!strncmp(word, "shot:", 5))
    {
      line_shot[line_count] = (char *)malloc(strlen(word + 5) + 1);
      strcpy(line_shot[line_count], word + 5);
      line_add(0, 1);
    }
    else if (!strcmp(word, "?"))
    {
      line_mark[line_count] = 1;
      line_add(0, 1);
    }
    else if (!strncmp(word, "key:", 4) || !strncmp(word, "pad:", 4))
    {
      int at = line_count;
      line_add(0, 2);
      for (; at < line_count; at++)
        (word[0] == 'k' ? line_raw : line_pad)[at] = (uint8_t)atoi(word + 4);
      line_add(0, 3);
    }
    else if (!strncmp(word, "wait:", 5))
      line_add(0, atoi(word + 5));
    else if ((word[0] == '+' || word[0] == '-') && key_of(word + 1, n - 1) >= 0)
    {
      if (word[0] == '+')
        kept_down |= 1u << key_of(word + 1, n - 1);
      else
        kept_down &= ~(1u << key_of(word + 1, n - 1));
      line_add(0, 3);
    }
    else
    {
      const char *star = strchr(word, '*');
      int k = key_of(word, star ? (size_t)(star - word) : n);
      if (k < 0)
      {
        fprintf(stderr, "menu-test: no such word in a script: %s\n", word);
        exit(2);
      }
      line_add(1u << k, star ? atoi(star + 1) : 2);
      line_add(0, 3);
    }
  }
}

/* ---- pictures ---- */

static int read_ppm(const char *path, uint16_t *out)   /* 256 x 240 */
{
  FILE *fp = fopen(path, "rb");
  int w, h, max, i;
  if (!fp)
    return 0;
  if (fscanf(fp, "P6 %d %d %d", &w, &h, &max) != 3 || w != 256 || h != 240 || max != 255)
  {
    fclose(fp);
    return 0;
  }
  fgetc(fp);
  for (i = 0; i < 256 * 240; i++)
  {
    unsigned char rgb[3];
    if (fread(rgb, 1, 3, fp) != 3)
    {
      fclose(fp);
      return 0;
    }
    out[i] = (uint16_t)((rgb[0] >> 3) << 11 | (rgb[1] >> 2) << 5 | rgb[2] >> 3);
  }
  fclose(fp);
  return 1;
}

/* ---- the fake host ---- */

#define SLOTS 32
static struct
{
  int used;
  uint32_t time;
  uint16_t thumb[NES_THUMB_W * NES_THUMB_H];
} slots[SLOTS];
static int slot_total = 9;
static int fail_save, fail_load, fail_delete;
static uint16_t paused[256 * 240];
static uint16_t lent[NES_THUMB_W * NES_THUMB_H];   /* what slot_info lends: good until the next call, as the header says */
static nes_settings settings;

static int host_slot_info(int slot, nes_slot_info *out)
{
  if (slot < 0 || slot >= slot_total)
    return -1;
  out->used = slots[slot].used;
  out->time = slots[slot].time;
  memcpy(lent, slots[slot].thumb, sizeof(lent));
  out->thumb = slots[slot].used ? lent : NULL;
  return 0;
}

static int host_slot_save(int slot, const uint16_t *thumb)
{
  printf("host save %d\n", slot);
  if (fail_save || slot < 0 || slot >= slot_total)
    return -1;
  slots[slot].used = 1;
  slots[slot].time = menu_port_time();
  memcpy(slots[slot].thumb, thumb, sizeof(slots[slot].thumb));
  return 0;
}

static int host_slot_load(int slot)
{
  printf("host load %d\n", slot);
  return fail_load || slot < 0 || slot >= slot_total || !slots[slot].used ? -1 : 0;
}

static int host_slot_delete(int slot)
{
  printf("host delete %d\n", slot);
  if (fail_delete || slot < 0 || slot >= slot_total)
    return -1;
  slots[slot].used = 0;
  return 0;
}

static void settings_print(const char *what, const nes_settings *s)
{
  printf("%s %d,%d,%d,%d,%d,%d\n", what, s->volume, s->screen_size, s->frameskip, s->fps_counter, s->palette,
         s->hide_edges);
}

/* After the settings: the keys and buttons that aren't as NesNspire comes ("keys 4=122,56 pad 4=6,0": the
 * action's number, its keys, its buttons), and the Bluetooth switch when it was set */
static void keys_print(const nes_settings *s)
{
  nes_settings d;
  int a;
  nes_keys_defaults(&d);
  for (a = 0; a < NES_ACTIONS; a++)
    if (memcmp(s->keys[a], d.keys[a], NES_KEY_SLOTS) || memcmp(s->pad[a], d.pad[a], NES_KEY_SLOTS))
      printf("keys %d=%d,%d pad %d=%d,%d\n", a, s->keys[a][0], s->keys[a][1], a, s->pad[a][0], s->pad[a][1]);
  if (s->bluetooth_set)
    printf("bluetooth %s\n", s->bluetooth ? "on" : "off");
  if (s->ff_hold)
    printf("fast forward hold\n");
}

static int host_controllers(nes_pad_line *out, int max)
{
  int i;
  for (i = 0; i < pad_count && i < max; i++)
  {
    snprintf(out[i].name, sizeof(out[i].name), "%s", pad_names[i]);
    out[i].player = (uint8_t)(i < 2 ? i + 1 : 0);
    out[i].bluetooth = (uint8_t)pad_bluetooth[i];
  }
  return i;
}

/* ---- Bluetooth, made up (--bt): a controller connected, one found, earbuds with a weak signal, a TV, one heard
 * by its address only. Enter's acts happen at once. ---- */
static nes_bt_device bt_devices[] = {
  { "DualSense Wireless Controller", "A0:5A:5D:11:22:33", "Controller", NES_BT_CONNECTED, 1, 0, -50, 0 },
  { "Pro Controller", "98:B6:E9:44:55:66", "Controller", NES_BT_FOUND, 1, 0, -60, 0 },
  { "Example Buds", "2C:BE:EB:77:88:99", "Headphones", NES_BT_FOUND, 1, 1, -80, 0 },
  { "Example TV Set", "AA:BB:CC:00:00:05", "TV", NES_BT_FOUND, 0, 0, -66, 0 },
  { "", "44:16:22:5A:7B:01", "", NES_BT_FOUND, 0, 0, -71, 0 },
};
static int bt_on = 1, bt_searching;
static int bt_present(void) { return 1; }
static int bt_is_on(void) { return bt_on; }
static void bt_set_on(int on) { printf("host bluetooth %s\n", on ? "on" : "off"); bt_on = on; }
static int bt_is_searching(void) { return bt_searching; }
static void bt_search(int start) { bt_searching = start != 0; }
static int bt_list_devices(nes_bt_device *out, int max)
{
  int n = (int)(sizeof(bt_devices) / sizeof(bt_devices[0]));
  if (n > max)
    n = max;
  memcpy(out, bt_devices, (size_t)n * sizeof(*out));
  return n;
}
static nes_bt_device *bt_find(const char *address)
{
  unsigned i;
  for (i = 0; i < sizeof(bt_devices) / sizeof(bt_devices[0]); i++)
    if (!strcmp(bt_devices[i].address, address))
      return &bt_devices[i];
  return NULL;
}
static int bt_pair(const char *address)
{
  nes_bt_device *d = bt_find(address);
  printf("host pair %s\n", address);
  if (d)
    d->state = NES_BT_PAIRED;
  return d != NULL;
}
static int bt_connect(const char *address, int on)
{
  nes_bt_device *d = bt_find(address);
  printf("host %s %s\n", on ? "connect" : "disconnect", address);
  if (d)
    d->state = on ? NES_BT_CONNECTED : NES_BT_PAIRED;
  return d != NULL;
}
static int bt_forget(const char *address)
{
  nes_bt_device *d = bt_find(address);
  printf("host forget %s\n", address);
  if (d)
    d->state = NES_BT_FOUND;
  return d != NULL;
}
static const nes_bt_ops bt_ops = { bt_present, bt_is_on, bt_set_on, bt_is_searching, bt_search, bt_list_devices,
                                   bt_pair, bt_connect, bt_forget, NULL, NULL, NULL, NULL };
static int with_bt;

static void host_settings_changed(const nes_settings *s)
{
  settings_print("host changed", s);
}

/* the drive of a disk game (--disk) */
static int disk_sides, disk_in = -1;

static int host_disk_side(void)
{
  return disk_in;
}

static void host_disk_insert(int side)
{
  printf("host disk %d\n", side);
  disk_in = side;
}

/* ---- the three runs ---- */

static const char *const results[] = { "RESUME", "LOADED", "GAMES", "RESET", "QUIT" };

static int run_menu(const char *title, const char *script, int held)
{
  static const char *const credits[] = { "Port\tMalik Idrees Hasan Khan", "InfoNES\tJay Kumogata", "Thanks\tThe Ndless team" };
  nes_menu_host host;
  int r;

  memset(&host, 0, sizeof(host));
  host.title = title;
  host.version = "v1.2-test";
  host.picture = paused;
  host.settings = &settings;
  host.slots = slot_total;
  host.slot_info = host_slot_info;
  host.slot_save = host_slot_save;
  host.slot_load = host_slot_load;
  host.slot_delete = host_slot_delete;
  host.settings_changed = host_settings_changed;
  host.disk_sides = disk_sides;
  host.disk_side = host_disk_side;
  host.disk_insert = host_disk_insert;
  host.controllers = host_controllers;
  host.bluetooth = with_bt ? &bt_ops : NULL;
  nes_menu_credits(credits, 3);
  script_read(script, held);
  r = nes_menu_run(&host);
  printf("result %s\n", r >= 0 && r < 5 ? results[r] : "?");
  settings_print("settings", &settings);
  keys_print(&settings);
  if (keys_now)
    printf("a key is still down when the menu returns\n");
  if (poll_at + 1 < line_count)
  {
    /* what is left of the script must be nothing but the last key's release */
    int i, left = 0;
    for (i = poll_at + 1; i < line_count; i++)
      left += line_keys[i] != 0 || line_shot[i] || line_mark[i];
    if (left)
      printf("the menu returned before the script's end (%d of %d)\n", poll_at + 1, line_count);
  }
  return 0;
}

/* The game as the frontend would show it, stretched to the screen (every 5th column twice). */
static void game_frame(uint16_t *f)
{
  int x, y;
  for (y = 0; y < 240; y++)
    for (x = 0; x < 320; x++)
      f[y * 320 + x] = paused[y * 256 + x * 4 / 5];
}

static int run_osd(void)
{
  int ok = 1;

  game_frame(frame);
  nes_osd_fps(frame, 60);
  write_ppm("game_fps", frame);

  game_frame(frame);
  nes_osd_toast(frame, "Saved");
  write_ppm("game_toast_saved", frame);

  game_frame(frame);
  nes_osd_fps(frame, 47);
  nes_osd_toast(frame, "Slot 3 loaded");
  write_ppm("game_toast_slot_3_loaded_fps", frame);

  game_frame(frame);
  nes_osd_toast(frame, "A message much too long for the one line a plate has, cut short with dots");
  write_ppm("game_toast_too_long", frame);

  /* the message's clock: "Saved" is up for 2 s */
  nes_osd_message("Saved");
  ok &= nes_osd_active() == 1;
  ticks += 32768 * 19 / 10;
  ok &= nes_osd_active() == 1;
  game_frame(frame);
  nes_osd_toast(frame, NULL);
  write_ppm("game_toast_clock_up", frame);
  ticks += 32768 * 2 / 10;
  ok &= nes_osd_active() == 0;
  game_frame(frame);
  nes_osd_toast(frame, NULL);
  write_ppm("game_toast_clock_gone", frame);
  /* a long one for its reading time: 40 characters, 3.8 s */
  nes_osd_message("0123456789012345678901234567890123456789");
  ticks += 32768 * 37 / 10;
  ok &= nes_osd_active() == 1;
  ticks += 32768 * 2 / 10;
  ok &= nes_osd_active() == 0;
  printf("osd clock %s\n", ok ? "ok" : "WRONG");
  return !ok;
}

static long file_size(const char *path)
{
  FILE *f = fopen(path, "rb");
  long n;
  if (!f)
    return -1;
  fseek(f, 0, SEEK_END);
  n = ftell(f);
  fclose(f);
  return n;
}

#define CHECK(what, ok) do { if (!(ok)) { printf("settings: WRONG: %s\n", what); bad++; } } while (0)

static int run_settings(const char *path)
{
  nes_settings s, t, d;
  long before = file_size(path), after;
  int bad = 0;
  FILE *f;

  nes_settings_defaults(&d);
  CHECK("the defaults: volume 14, stretch, auto, off, default, shown",
        d.volume == 14 && d.screen_size == 2 && d.frameskip == 0 && d.fps_counter == 0 && d.palette == 0 &&
        d.hide_edges == 0);
  memset(&s, 0xEE, sizeof(s));
  CHECK("a file without settings: not ok", nes_settings_load(path, &s) != 0);
  CHECK("and the defaults then", !memcmp(&s, &d, sizeof(s)));
  CHECK("a file that isn't there: not ok", nes_settings_load("/nonexistent/NesNspire.tns", &s) != 0);
  CHECK("nor saved to", nes_settings_save("/nonexistent/NesNspire.tns", &d) != 0);

  s.volume = 7;
  s.screen_size = 1;
  s.frameskip = 3;
  s.fps_counter = 1;
  s.palette = 1;
  s.hide_edges = 1;
  CHECK("saved", nes_settings_save(path, &s) == 0);
  after = file_size(path);
  CHECK("the file is 4096 + 16 bytes longer", after == before + 4096 + 16);
  memset(&t, 0xEE, sizeof(t));
  CHECK("loaded", nes_settings_load(path, &t) == 0);
  CHECK("as they were saved", !memcmp(&s, &t, sizeof(s)));

  s.volume = 20;
  s.frameskip = 4;
  CHECK("saved again", nes_settings_save(path, &s) == 0);
  CHECK("in place: the file as long as it was", file_size(path) == after);
  CHECK("loaded again", nes_settings_load(path, &t) == 0 && t.volume == 20 && t.frameskip == 4 && t.palette == 1);

  /* a value another build wrote, out of this one's range: that setting's default, the others kept */
  s.screen_size = 9;
  s.volume = 3;
  CHECK("saved with a size out of range", nes_settings_save(path, &s) == 0);
  CHECK("loaded: the size the default, the volume kept",
        nes_settings_load(path, &t) == 0 && t.screen_size == 2 && t.volume == 3);

  /* a write that stopped half way: the sum doesn't match, no settings */
  f = fopen(path, "r+b");
  if (f)
  {
    fseek(f, before + 5, SEEK_SET);
    fputc(0x55, f);
    fclose(f);
  }
  CHECK("a damaged area: not ok", nes_settings_load(path, &t) != 0);
  CHECK("and the defaults", !memcmp(&t, &d, sizeof(t)));
  CHECK("saved over it", nes_settings_save(path, &d) == 0 && file_size(path) == after);
  CHECK("and read back", nes_settings_load(path, &t) == 0 && !memcmp(&t, &d, sizeof(t)));
  printf("settings round trip %s\n", bad ? "WRONG" : "ok");
  return bad != 0;
}

int main(int argc, char **argv)
{
  const char *title = "Super Mario Bros.";
  int i, held = -1;

  nes_settings_defaults(&settings);
  for (i = 1; i < argc; i++)
  {
    if (!strcmp(argv[i], "--out") && i + 1 < argc)
      out_dir = argv[++i];
    else if (!strcmp(argv[i], "--title") && i + 1 < argc)
      title = argv[++i];
    else if (!strcmp(argv[i], "--slots") && i + 1 < argc)
      slot_total = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--held") && i + 1 < argc)
    {
      const char *name = argv[++i];
      held = key_of(name, strlen(name));
    }
    else if (!strcmp(argv[i], "--fail") && i + 1 < argc)
    {
      const char *what = argv[++i];
      fail_save |= !strcmp(what, "save");
      fail_load |= !strcmp(what, "load");
      fail_delete |= !strcmp(what, "delete");
    }
    else if ((!strcmp(argv[i], "--pad") || !strcmp(argv[i], "--btpad")) && i + 1 < argc && pad_count < PADS)
    {
      pad_bluetooth[pad_count] = argv[i][2] == 'b';
      pad_names[pad_count++] = argv[++i];
    }
    else if (!strcmp(argv[i], "--bt"))
      with_bt = 1;
    else if (!strcmp(argv[i], "--disk") && i + 1 < argc)
      sscanf(argv[++i], "%d:%d", &disk_sides, &disk_in);
    else if (!strcmp(argv[i], "--set") && i + 1 < argc)
    {
      int v[6] = { 0 };
      sscanf(argv[++i], "%d,%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
      settings.volume = (uint8_t)v[0];
      settings.screen_size = (uint8_t)v[1];
      settings.frameskip = (uint8_t)v[2];
      settings.fps_counter = (uint8_t)v[3];
      settings.palette = (uint8_t)v[4];
      settings.hide_edges = (uint8_t)v[5];
    }
    else if (!strcmp(argv[i], "--picture") && i + 1 < argc)
    {
      if (!read_ppm(argv[++i], paused))
      {
        fprintf(stderr, "menu-test: %s isn't a 256 x 240 PPM\n", argv[i]);
        return 2;
      }
    }
    else if (!strcmp(argv[i], "--slot") && i + 1 < argc)
    {
      static uint16_t pic[256 * 240];
      char file[400];
      int n = 0;
      long age = 0;
      if (sscanf(argv[++i], "%d:%399[^:]:%ld", &n, file, &age) != 3 || n < 1 || n > SLOTS || !read_ppm(file, pic))
      {
        fprintf(stderr, "menu-test: --slot N:FILE.ppm:AGE, not %s\n", argv[i]);
        return 2;
      }
      slots[n - 1].used = 1;
      slots[n - 1].time = age ? time_base - (uint32_t)age : 0;
      nes_menu_thumb(slots[n - 1].thumb, pic);
    }
    else if (!strcmp(argv[i], "menu") && i + 1 < argc)
      return run_menu(title, argv[i + 1], held);
    else if (!strcmp(argv[i], "osd"))
      return run_osd();
    else if (!strcmp(argv[i], "settings") && i + 1 < argc)
      return run_settings(argv[i + 1]);
    else
      break;
  }
  fprintf(stderr, "usage: menu-test [options] menu SCRIPT | osd | settings FILE (see tests/menu/menu_test.c)\n");
  return 2;
}
