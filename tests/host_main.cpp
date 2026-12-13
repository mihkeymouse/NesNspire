// Headless NesNspire: runs a ROM for N frames with scripted input and prints
// hashes of every picture and of the sound, so a change to the core can be
// checked against the build before it. Also the body of the speed harness
// (tests/speed.sh runs it as an ARM binary under an instruction counter).
//
//   nes-host ROM [-f frames] [-i "frame:buttons[,frame:buttons...]"] [-p out.ppm]
//            [-e every] [-w out.raw] [-s] [-k skip] [-m marker_frame] [-r seed] [-E] [-T]
// buttons: letters of R L D U T(start) S(select) B A, '-' for none; held until
// the next entry. -s turns the sound chip on; -k is InfoNES's FrameSkip.
// -r SEED presses pseudo-random buttons from where the -i script ends (start
// often in the first 1500 frames, so games get past their titles): for the
// sanitizer runs (build/asan/nes-host).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include "../src/InfoNES.h"
#include "../src/InfoNES_System.h"
#include "../src/InfoNES_pAPU.h"
#include "../src/InfoNES_RomFile.h"

#ifndef HOST_NO_PALETTE
WORD NesPalette[64] = {
   0x39ce, 0x1071, 0x0015, 0x2013, 0x440e, 0x5402, 0x5000, 0x3c20,
   0x20a0, 0x0100, 0x0140, 0x00e2, 0x0ceb, 0x0000, 0x0000, 0x0000,
   0x5ef7, 0x01dd, 0x10fd, 0x401e, 0x5c17, 0x700b, 0x6ca0, 0x6521,
   0x45c0, 0x0240, 0x02a0, 0x0247, 0x0211, 0x0000, 0x0000, 0x0000,
   0x7fff, 0x1eff, 0x2e5f, 0x223f, 0x79ff, 0x7dd6, 0x7dcc, 0x7e67,
   0x7ae7, 0x4342, 0x2769, 0x2ff3, 0x03bb, 0x0000, 0x0000, 0x0000,
   0x7fff, 0x579f, 0x635f, 0x6b3f, 0x7f1f, 0x7f1b, 0x7ef6, 0x7f75,
   0x7f94, 0x73f4, 0x57d7, 0x5bf9, 0x4ffe, 0x0000, 0x0000, 0x0000
};
#endif

static const char *rom_path;
static int frames_to_run = 600;
static int hash_every = 0;
static int hash_each = 0;     // -E: print the hash of every single picture
static int test_rom = 0;      // -T: stop when a test ROM reports its result at $6000
static const char *ppm_path;
static const char *wav_path;
static FILE *wav_fp;
static int frame_no;          // vblanks seen
static int quit;
static uint32_t video_hash = 2166136261u, audio_hash = 2166136261u;
static long audio_samples;
static int marker_frame = -1;

struct InputStep { int frame; DWORD pad; };
static InputStep steps[256];
static int step_count;

static int no_hash;           // -n: the speed runs don't hash
static int random_input;      // -r: random buttons once the script is over
static uint32_t random_state;

static uint32_t random_next(void) {
  random_state ^= random_state << 13;
  random_state ^= random_state >> 17;
  random_state ^= random_state << 5;
  return random_state;
}

// A new set of buttons every 2 to 17 frames. Early on mostly start (pressed
// and released) to get through title screens, later mostly directions and A/B
// with start (pause) and select rare.
static DWORD random_pad(int frame) {
  static DWORD pad;
  static int until;
  if (frame < until) return pad;
  uint32_t r = random_next();
  until = frame + 2 + (int)((r >> 24) & 15);
  pad = 0;
  if (frame < 1500 && (r & 3) == 0) { pad = 1 << 3; return pad; }
  if (frame < 1500 && (r & 3) == 1) return pad;
  switch ((r >> 2) & 7) {
    case 0: case 1: case 2: pad |= 1 << 7; break;   // right is the way forward
    case 3: pad |= 1 << 6; break;
    case 4: pad |= 1 << 5; break;
    case 5: pad |= 1 << 4; break;
    default: break;
  }
  if (r & 0x100) pad |= 1 << 0;
  if (r & 0x200) pad |= 1 << 1;
  if (((r >> 10) & 63) == 0) pad |= 1 << 3;
  if (((r >> 16) & 63) == 0) pad |= 1 << 2;
  return pad;
}
static int present;           // -P: show the picture as the calculator build does

// The speed harness (tests/speed.sh) counts from the first run of this
// function, and per frame between its runs: called at every vertical blank
// from the marker frame on.
extern "C" __attribute__((noinline)) void timing_frame_mark(void) {
  static volatile int sink;
  ++sink;
}

#ifndef HOST_PRESENT
// What v1.1's InfoNES_LoadFrame does: 15-bit colour through a 32768-entry
// table to 5:6:5, 256 stretched to 320, then lcd_blit (a copy on a CX).
static uint16_t rgb565_lut[0x8000];
static uint16_t screen_buf[320 * 240];
static uint16_t lcd_fb[320 * 240];
static void host_present_v11(void) {
  static int ready;
  if (!ready) {
    for (int i = 0; i < 0x8000; ++i) {
      int r = (i >> 10) & 31, g = (i >> 5) & 31, b = i & 31;
      rgb565_lut[i] = (uint16_t)((r << 11) | (((g << 1) | (g >> 4)) << 5) | b);
    }
    ready = 1;
  }
  const uint16_t *lut = rgb565_lut;
  for (int y = 0; y < NES_DISP_HEIGHT; ++y) {
    WORD *src = &WorkFrame[y * NES_DISP_WIDTH];
    uint16_t *dst = &screen_buf[y * 320];
    for (int x = 0; x < NES_DISP_WIDTH; x += 4) {
      uint16_t c0 = lut[src[x + 0] & 0x7fff];
      uint16_t c1 = lut[src[x + 1] & 0x7fff];
      uint16_t c2 = lut[src[x + 2] & 0x7fff];
      uint16_t c3 = lut[src[x + 3] & 0x7fff];
      dst[0] = c0; dst[1] = c0; dst[2] = c1; dst[3] = c2; dst[4] = c3;
      dst += 5;
    }
  }
  memcpy(lcd_fb, screen_buf, sizeof(lcd_fb));
}
#define HOST_PRESENT host_present_v11
#endif

static DWORD parse_buttons(const char *s, const char **end) {
  DWORD pad = 0;
  for (; *s && *s != ','; ++s) {
    switch (*s) {
      case 'R': pad |= 1 << 7; break;
      case 'L': pad |= 1 << 6; break;
      case 'D': pad |= 1 << 5; break;
      case 'U': pad |= 1 << 4; break;
      case 'T': pad |= 1 << 3; break;
      case 'S': pad |= 1 << 2; break;
      case 'B': pad |= 1 << 1; break;
      case 'A': pad |= 1 << 0; break;
      default: break;
    }
  }
  *end = s;
  return pad;
}

static void parse_input(const char *s) {
  while (*s && step_count < 256) {
    char *colon;
    int frame = (int)strtol(s, &colon, 10);
    if (*colon != ':') break;
    const char *end;
    steps[step_count].frame = frame;
    steps[step_count].pad = parse_buttons(colon + 1, &end);
    ++step_count;
    s = (*end == ',') ? end + 1 : end;
  }
}

static uint32_t fnv(uint32_t h, const void *data, size_t n) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 16777619u; }
  return h;
}

// The picture as the hashes and the PPM see it: 15-bit colour, whatever the
// core keeps in its work frame.
#ifndef HOST_PIXEL
#define HOST_PIXEL(i) (WorkFrame[i] & 0x7fff)
#endif

static void write_ppm(const char *path) {
  FILE *fp = fopen(path, "wb");
  if (!fp) return;
  fprintf(fp, "P6\n%d %d\n255\n", NES_DISP_WIDTH, NES_DISP_HEIGHT);
  for (int i = 0; i < NES_DISP_WIDTH * NES_DISP_HEIGHT; ++i) {
    unsigned c = HOST_PIXEL(i);
    unsigned char rgb[3] = {
      (unsigned char)(((c >> 10) & 31) * 255 / 31),
      (unsigned char)(((c >> 5) & 31) * 255 / 31),
      (unsigned char)((c & 31) * 255 / 31) };
    fwrite(rgb, 1, 3, fp);
  }
  fclose(fp);
}

int main(int argc, char **argv) {
  int skip = 0, sound = 0;
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "-f") && i + 1 < argc) frames_to_run = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-i") && i + 1 < argc) parse_input(argv[++i]);
    else if (!strcmp(argv[i], "-p") && i + 1 < argc) ppm_path = argv[++i];
    else if (!strcmp(argv[i], "-e") && i + 1 < argc) hash_every = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-w") && i + 1 < argc) wav_path = argv[++i];
    else if (!strcmp(argv[i], "-k") && i + 1 < argc) skip = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-m") && i + 1 < argc) marker_frame = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-r") && i + 1 < argc) { random_input = 1; random_state = (uint32_t)strtoul(argv[++i], NULL, 0) * 2654435761u + 1; if (!random_state) random_state = 1; }
    else if (!strcmp(argv[i], "-s")) sound = 1;
    else if (!strcmp(argv[i], "-n")) no_hash = 1;
    else if (!strcmp(argv[i], "-E")) hash_each = 1;
    else if (!strcmp(argv[i], "-T")) test_rom = 1;
    else if (!strcmp(argv[i], "-P")) present = 1;
    else rom_path = argv[i];
  }
  if (!rom_path) { fprintf(stderr, "usage: nes-host ROM [-f frames] [-i input] [-p out.ppm] [-e every] [-w out.raw] [-s] [-k skip] [-m frame] [-r seed]\n"); return 2; }
  if (wav_path) wav_fp = fopen(wav_path, "wb");
  APU_Mute = sound ? 0 : 1;
  if (InfoNES_Load(rom_path) != 0) { fprintf(stderr, "load failed: %s\n", rom_path); return 1; }
  FrameSkip = (WORD)skip;
  InfoNES_Main();
  if (ppm_path) write_ppm(ppm_path);
  if (wav_fp) fclose(wav_fp);
  printf("frames %d video %08x audio %08x samples %ld\n", frame_no, (unsigned)video_hash, (unsigned)audio_hash, audio_samples);
  return 0;
}

int InfoNES_Menu() { return quit ? -1 : 0; }

int InfoNES_ReadRom(const char *filename) {
  FILE *fp = fopen(filename, "rb");
  if (!fp) return -1;
  const char *error = InfoNES_ReadRomFile(fp);
  fclose(fp);
  if (error) { fprintf(stderr, "%s: %s\n", filename, error); return -1; }
  return 0;
}

void InfoNES_ReleaseRom() {
  free(ROM); ROM = NULL;
  free(VROM); VROM = NULL;
}

void InfoNES_LoadFrame() {
  if (present) HOST_PRESENT();
  if (no_hash) return;
  for (int i = 0; i < NES_DISP_WIDTH * NES_DISP_HEIGHT; ++i) {
    uint16_t c = (uint16_t)HOST_PIXEL(i);
    video_hash = fnv(video_hash, &c, 2);
  }
  if (hash_every && frame_no % hash_every == 0)
    printf("frame %d video %08x\n", frame_no, (unsigned)video_hash);
  if (hash_each) {   // this picture alone, to find the frames two builds differ in
    uint32_t h = 2166136261u;
    for (int i = 0; i < NES_DISP_WIDTH * NES_DISP_HEIGHT; ++i) { uint16_t c = (uint16_t)HOST_PIXEL(i); h = fnv(h, &c, 2); }
    printf("picture %d %08x\n", frame_no, (unsigned)h);
  }
}

void InfoNES_PadState(DWORD *pad1, DWORD *pad2, DWORD *system) {
  static DWORD held;
  static int next;
  while (next < step_count && steps[next].frame <= frame_no) held = steps[next++].pad;
  if (random_input && next >= step_count) held = random_pad(frame_no);
  *pad1 = held;
  *pad2 = 0;
  *system = 0;
  if (marker_frame >= 0 && frame_no >= marker_frame) timing_frame_mark();
  ++frame_no;
  // blargg's test ROMs: $6001-$6003 = DE B0 61, $6000 = 0x80 while running, then the result (0 = passed), text from $6004
  if (test_rom && SRAM[1] == 0xDE && SRAM[2] == 0xB0 && SRAM[3] == 0x61 && SRAM[0] != 0x80) {
    char text[512]; int n = 0;
    for (int i = 4; i < 0x1000 && SRAM[i] && n < 510; ++i) text[n++] = SRAM[i] == '\n' ? ' ' : (char)SRAM[i];
    text[n] = 0;
    printf("test result %02x at frame %d: %s\n", SRAM[0], frame_no, text);
    frames_to_run = frame_no;
  }
  if (frame_no >= frames_to_run) {
    quit = 1;
    *system = PAD_SYS_QUIT;
  }
}

void *InfoNES_MemoryCopy(void *dest, const void *src, int count) { memcpy(dest, src, count); return dest; }
void *InfoNES_MemorySet(void *dest, int c, int count) { memset(dest, c, count); return dest; }
void InfoNES_DebugPrint(char *message) { (void)message; }
void InfoNES_Wait() {}
void InfoNES_SoundInit(void) {}
int InfoNES_SoundOpen(int samples_per_sync, int sample_rate) { (void)samples_per_sync; (void)sample_rate; return 0; }
void InfoNES_SoundClose(void) {}
void InfoNES_SoundOutput(int samples, BYTE *w1, BYTE *w2, BYTE *w3, BYTE *w4, BYTE *w5) {
  audio_samples += samples;
  if (no_hash) return;
  for (int i = 0; i < samples; ++i) {
    int16_t s = (int16_t)(((int)w1[i] + w2[i] + w3[i] + w4[i] + w5[i] - 5 * 128) * 48);
    audio_hash = fnv(audio_hash, &s, 2);
    if (wav_fp) fwrite(&s, 2, 1, wav_fp);
  }
}
void InfoNES_MessageBox(char *message, ...) {
  va_list args;
  va_start(args, message);
  vfprintf(stderr, message, args);
  va_end(args);
  fputc('\n', stderr);
}
