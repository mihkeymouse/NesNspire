/* The calculator for NesNspire's frontend on the PC (tests/frontend/run.sh): src/ndless/nes_platform.h with a
 * clock that only moves when the program waits or works, keys from a script, and frames kept in memory in either
 * of the calculator's two layouts and written out as pictures at the times the script names. The frontend, the
 * menu, the pacer and the core are the calculator's own code; only this file stands for hardware.
 *
 *   frontend-test PROGRAM LAYOUT COST OUTDIR SCRIPT
 *     PROGRAM  the path the frontend takes as its own (.tns): ROMs are looked for beside it, settings kept in it
 *     LAYOUT   landscape | portrait
 *     COST     ticks (1/32768 s) a drawn game frame takes; one not drawn takes a third (545 ticks = one frame)
 *     SCRIPT   "ms:KEYS,ms:KEYS,...": from that time on those keys are down (names joined by +, - for none);
 *              "ms:=NAME" writes OUTDIR/NAME.ppm, the picture on the screen then; the run ends when the program
 *              leaves, or as a failure at the last time + 20 s. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/ndless/nes_platform.h"
#include "fake/libndls.h"
#include "fake/keys.h"

int frontend_main(int argc, char **argv);

#define TICK_HZ 32768u
static uint32_t vt = 1000;              /* the clock, ticks */
static uint32_t cost_drawn = 300;
static int layout = PLAT_LANDSCAPE;
static const char *outdir = ".";

struct Step { uint32_t tick; uint8_t keys[128]; char shot[32]; int done; };
static Step steps[256];
static int step_count;
static uint8_t keys_now[128], keys_old[128];
static uint32_t limit_tick;

static uint16_t shown[PLAT_W * PLAT_H];
static uint16_t frames[3][PLAT_W * PLAT_H];
static uint32_t frame_look[3];
static int frame_fresh[3], frame_depth[3], next_frame;
static int fast_bad, have_before;
static uint16_t *drawing;
static long presents, game_frames, wrote_outside;

static const struct { const char *name; int key; } names[] = {
  { "UP", PK_UP }, { "DOWN", PK_DOWN }, { "LEFT", PK_LEFT }, { "RIGHT", PK_RIGHT }, { "ENTER", PK_ENTER },
  { "ESC", PK_ESC }, { "MENU", PK_MENU }, { "HOME", PK_HOME }, { "S", PK_S }, { "L", PK_L }, { "P", PK_P },
  { "D", PK_D }, { "DEL", PK_DEL }, { "TAB", PK_TAB }, { "SHIFT", PK_SHIFT }, { "CTRL", PK_CTRL },
  { "2", PK_2 }, { "4", PK_4 }, { "6", PK_6 }, { "8", PK_8 }, { "K", 50 }, { "F", 65 },   /* (K: a key nothing has at first; F: fast forward) */
};

static void script_read(const char *s)
{
  while (*s && step_count < 256) {
    char *end;
    Step *st = &steps[step_count];
    uint32_t ms = (uint32_t) strtoul(s, &end, 10);
    if (*end != ':') break;
    s = end + 1;
    st->tick = 1000 + (uint32_t) ((uint64_t) ms * TICK_HZ / 1000);
    if (*s == '=') {
      size_t n = strcspn(++s, ",");
      snprintf(st->shot, sizeof st->shot, "%.*s", (int) n, s);
      s += n;
    } else {
      while (*s && *s != ',') {
        size_t n = strcspn(s, "+,");
        int found = 0;
        for (size_t k = 0; k < sizeof names / sizeof names[0]; k++)
          if (strlen(names[k].name) == n && !strncmp(names[k].name, s, n)) { st->keys[names[k].key] = 1; found = 1; }
        if (!found && !(n == 1 && *s == '-')) { fprintf(stderr, "script: unknown key %.*s\n", (int) n, s); exit(2); }
        s += n;
        if (*s == '+') s++;
      }
    }
    limit_tick = st->tick + 20 * TICK_HZ;
    step_count++;
    if (*s == ',') s++;
  }
}

static void write_ppm(const char *name)
{
  char path[512];
  snprintf(path, sizeof path, "%s/%s.ppm", outdir, name);
  FILE *fp = fopen(path, "wb");
  if (!fp) return;
  fprintf(fp, "P6\n%d %d\n255\n", PLAT_W, PLAT_H);
  for (int i = 0; i < PLAT_W * PLAT_H; i++) {
    uint16_t c = shown[i];
    uint8_t rgb[3] = { (uint8_t) ((c >> 11) * 255 / 31), (uint8_t) (((c >> 5) & 63) * 255 / 63), (uint8_t) ((c & 31) * 255 / 31) };
    fwrite(rgb, 1, 3, fp);
  }
  fclose(fp);
}

/* The script up to now: the pictures that are due and, where the keypad is read (keys), the keys that are down */
static void script_run(int keys)
{
  for (int i = 0; i < step_count; i++) {
    Step *st = &steps[i];
    if (st->done || (int32_t) (vt - st->tick) < 0) continue;
    if (!st->shot[0] && !keys) continue;
    st->done = 1;
    if (st->shot[0]) {
      write_ppm(st->shot);
      printf("shot %s at %u ms: %ld game frames, %ld shown\n", st->shot, (unsigned) ((uint64_t) (st->tick - 1000) * 1000 / TICK_HZ), game_frames, presents);
    } else
      memcpy(keys_now, st->keys, sizeof keys_now);
  }
  if ((int32_t) (vt - limit_tick) > 0) {
    printf("TIMEOUT: the program did not leave\n");
    fflush(stdout);
    exit(5);
  }
}

extern "C" {

/* (fake_devices.c: the script's clock in ms, read without moving it: plat_ticks counts its calls) */
uint32_t fake_ms(void) { return (uint32_t) ((uint64_t) (vt - 1000) * 1000 / TICK_HZ); }
int plat_init(void) { return 1; }
void plat_shutdown(void) {}
void plat_suspend(void) {}
void plat_resume(void) {}
uint32_t plat_ticks(void) { return ++vt; }
void plat_wait_until(uint32_t tick) { if ((int32_t) (tick - vt) > 0 && (int32_t) (tick - vt) <= (int32_t) TICK_HZ) vt = tick; }
int plat_timer_runs(void) { return 1; }
uint32_t plat_time(void) { return 1765000000u + vt / TICK_HZ; }
uint32_t plat_cpu_mhz(void) { return 0; }

void plat_poll(void)
{
  vt += 3 + cost_drawn / 3;   /* a game frame's work without its picture (the menu polls too: it waits anyway) */
  memcpy(keys_old, keys_now, sizeof keys_now);
  script_run(1);
}
int plat_key_down(int key) { return key > 0 && key < 128 && keys_now[key]; }
int plat_key_pressed(int key) { return key > 0 && key < 128 && keys_now[key] && !keys_old[key]; }
int isKeyPressed(t_key key) { script_run(1); return plat_key_down(key); }
int on_key_pressed(void) { return plat_key_down(PK_HOME); }
void show_msgbox(const char *title, const char *text) { printf("MSGBOX %s: %s\n", title, text); }
static char documents[512];
const char *get_documents_dir(void) { return documents; }
void refresh_osscr(void) { printf("OS file list refreshed\n"); }

int plat_layout(void) { return layout; }

/* The fast screen ("fast" as the layout): 8-bit frames and a palette, shown as the LCD would show them. The
 * palette keeps the colours as given (the real LCD's 5:5:5 and a bit is nes_platform.cpp's). A picture of the
 * other kind after one of this kind, without the palette being told lost in between, is the frontend's fault. */
static int fast, drawing_fast, palette_lost = 1;
static uint16_t palette[256];
int plat_fast_screen(void) { return fast; }
void plat_palette8(int first, const uint16_t *colors, int count)
{
  if (first < 1 || count < 1 || first + count > PLAT_GRAY_FIRST) { wrote_outside++; return; }
  memcpy(palette + first, colors, (size_t) count * 2);
}
const char *plat_output_name(void) { return layout == PLAT_PORTRAIT ? "test, turned" : "test"; }

static void show(const uint16_t *buffer, int turned)
{
  if (turned) {
    for (int y = 0; y < PLAT_H; y++)
      for (int x = 0; x < PLAT_W; x++) shown[y * PLAT_W + x] = buffer[x * PLAT_H + PLAT_H - 1 - y];
  } else
    memcpy(shown, buffer, sizeof shown);
  presents++;
  script_run(0);
}

uint8_t *plat_frame_begin8(uint32_t look, int *buffer, int *lost)
{
  int k = next_frame;
  if (palette_lost) {
    have_before = 0;   /* (a 16-bit picture was shown since: no 8-bit frame is on the screen) */
    memset(palette, 0, sizeof palette);
    for (int g = 0; g < 16; g++) palette[PLAT_GRAY_FIRST + g] = (uint16_t) (((g * 31 / 15) << 11) | ((g * 63 / 15) << 5) | (g * 31 / 15));
  }
  if (!frame_fresh[k] || frame_look[k] != look || frame_depth[k] != 8) {
    memset(frames[k], 0, sizeof frames[k]);
    frame_fresh[k] = 1;
    frame_look[k] = look;
    frame_depth[k] = 8;
  }
  drawing = frames[k];
  drawing_fast = 1;
  *buffer = k;
  *lost = palette_lost;
  palette_lost = 0;
  return (uint8_t *) drawing;
}

void plat_present_screen(const uint16_t *screen)
{
  palette_lost = 1;   /* (the LCD went back to 16-bit pixels) */
  vt += 164;   /* 5 ms */
  frame_fresh[next_frame] = 0;
  next_frame = (next_frame + 1) % 3;
  drawing = NULL;
  show(screen, 0);
}

uint16_t *plat_frame_begin(uint32_t look)
{
  int k = next_frame;
  palette_lost = 1;
  if (!frame_fresh[k] || frame_look[k] != look || frame_depth[k] != 16) {
    memset(frames[k], 0, sizeof frames[k]);
    frame_fresh[k] = 1;
    frame_look[k] = look;
    frame_depth[k] = 16;
  }
  drawing = frames[k];
  drawing_fast = 0;
  return drawing;
}

void plat_frame_overlay(const uint16_t *screen, int x, int y, int w, int h)
{
  if (!drawing) return;
  if (x < 0 || y < 0 || w < 0 || h < 0 || x + w > PLAT_W || y + h > PLAT_H) { wrote_outside++; return; }
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++) {
      if (drawing_fast) { ((uint8_t *) drawing)[j * PLAT_W + i] = (uint8_t) (PLAT_GRAY_FIRST + ((screen[j * PLAT_W + i] >> 7) & 15)); continue; }
      if (layout == PLAT_PORTRAIT) drawing[i * PLAT_H + PLAT_H - 1 - j] = screen[j * PLAT_W + i];
      else drawing[j * PLAT_W + i] = screen[j * PLAT_W + i];
    }
}

void plat_frame_black(int x, int y, int w, int h)
{
  static uint16_t black[PLAT_W * PLAT_H];
  plat_frame_overlay(black, x, y, w, h);
}

void plat_frame_present(void)
{
  if (!drawing) return;
  vt += cost_drawn - cost_drawn / 3;
  game_frames++;
  next_frame = (next_frame + 1) % 3;
  if (drawing_fast) {
    /* the LCD's look at the buffer, through the palette as it is now... */
    static uint16_t seen[PLAT_W * PLAT_H];
    const uint8_t *b = (const uint8_t *) drawing;
    for (int i = 0; i < PLAT_W * PLAT_H; i++) seen[i] = palette[b[i]];
    show(seen, 0);
    /* ... and the frame before it, which the LCD may still be showing: its colours must be what they were */
    static uint8_t before[PLAT_W * PLAT_H];
    static uint16_t before_seen[PLAT_W * PLAT_H];
    if (have_before)
      for (int i = 0; i < PLAT_W * PLAT_H; i++)
        if (palette[before[i]] != before_seen[i]) { printf("FAST SCREEN: the frame before changed its colours\n"); fast_bad++; break; }
    memcpy(before, b, sizeof before);
    memcpy(before_seen, seen, sizeof before_seen);
    have_before = 1;
  } else
    show(drawing, layout == PLAT_PORTRAIT);
  drawing = NULL;
}

}

int main(int argc, char **argv)
{
  if (argc < 6) { fprintf(stderr, "usage: frontend-test PROGRAM landscape|portrait|fast COST OUTDIR SCRIPT [ROM]\n"); return 2; }
  layout = !strcmp(argv[2], "portrait") ? PLAT_PORTRAIT : PLAT_LANDSCAPE;
  fast = !strcmp(argv[2], "fast");
  cost_drawn = (uint32_t) atoi(argv[3]);
  outdir = argv[4];
  script_read(argv[5]);
  // My Documents: the program's folder (FAKE_DOCUMENTS: another)
  const char *docs = getenv("FAKE_DOCUMENTS");
  snprintf(documents, sizeof(documents), "%s", docs ? docs : argv[1]);
  if (!docs) { char *slash = strrchr(documents, '/'); if (slash) *slash = 0; else strcpy(documents, "."); }
  char *args[3] = { argv[1], argc > 6 ? argv[6] : NULL, NULL };
  int rc = frontend_main(argc > 6 ? 2 : 1, args);
  printf("left with %d after %u ms: %ld pictures shown%s\n", rc, (unsigned) ((uint64_t) (vt - 1000) * 1000 / TICK_HZ), presents,
         wrote_outside ? "; AN OVERLAY WENT OUTSIDE THE SCREEN" : "");
  if (fast_bad) return 7;
  return wrote_outside ? 6 : rc;
}
