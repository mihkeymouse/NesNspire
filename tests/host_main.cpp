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
#include "../src/NES_Video.h"
#include "../src/NES_State.h"
#include "../src/InfoNES_RomFile.h"
#include "../src/NES_Disk.h"
#include "../src/K6502.h"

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
// States (tests/state.sh): -S frame:file saves there, -L frame:file loads there, -H frame starts the hashes
// over there, -I frame takes no input before it.
static int save_frame = -1, load_frame = -1, hash_from = -1, input_from = 0;
static const char *save_path, *load_path;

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
static int present;           // -P n: show the picture as the calculator build does (see InfoNES_LineOut)

// The speed harness (tests/speed.sh) counts from the first run of this
// function, and per frame between its runs: called at every vertical blank
// from the marker frame on.
extern "C" __attribute__((noinline)) void timing_frame_mark(void) {
  static volatile int sink;
  ++sink;
}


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

// "@file": the input is the file's text (the ARM harness's command line holds 255 characters)
static void parse_input(const char *s);
static void parse_input_arg(const char *s) {
  static char text[8192];
  if (*s == '@') {
    FILE *fp = fopen(s + 1, "rb");
    size_t n = fp ? fread(text, 1, sizeof(text) - 1, fp) : 0;
    if (fp) fclose(fp);
    while (n && (text[n - 1] == '\n' || text[n - 1] == ' ')) --n;
    text[n] = 0;
    s = text;
  }
  parse_input(s);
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

// The picture as the hashes and the PPM see it: 15-bit colour (NesPalette's here)
static WORD HostFrame[NES_DISP_WIDTH * NES_DISP_HEIGHT];
#define HOST_PIXEL(i) (HostFrame[i] & 0x7fff)

// What the calculator build does with a line (-P n): through NES_Video into a frame the LCD shows, which is never
// read. n: 1-3 a landscape frame at 256, 292, 320 pixels across; 4-6 a portrait one (the CX II's); 7-9 a
// landscape one of 8-bit pixels (an older CX's fast screen), in three buffers taken in turn as the calculator's.
// -V: every line through all nine (the 8-bit ones at one of the four places a line can start in a word, in turn), each
// compared with the same picture made a pixel at a time; and each 8-bit frame once more when its buffer is
// taken again, through the screen's palette as it is by then (a frame keeps its colours while it can be seen).
static uint32_t lcd_fb[320 * 240 / 2];
static const BYTE *upper_line;
static int verify, verify_bad, verify_odd;
static uint16_t ref_fb[320 * 240], got_fb[320 * 240];
static WORD screen_palette[256];
void NesVideo8_Colors(int nFirst, const WORD *pwColors, int nCount) { memcpy(screen_palette + nFirst, pwColors, nCount * sizeof(WORD)); }
static BYTE (*frames8)[240][256];        // -V: the last frame drawn into each buffer, 8-bit pixels as stored
static uint16_t (*frames8_ref)[240][256];   // ... and the colours they had
static int frames8_drawn[NES_BUFFERS], frame8_buffer = -1, frame8_count, late_bad;
static void verify_frame8_begin(void) {
  if (!frames8) {
    frames8 = (BYTE (*)[240][256])calloc(NES_BUFFERS, sizeof *frames8);
    frames8_ref = (uint16_t (*)[240][256])calloc(NES_BUFFERS, sizeof *frames8_ref);
  }
  frame8_buffer = frame8_count++ % NES_BUFFERS;
  // what this buffer held was on the screen until now at the latest
  if (frames8_drawn[frame8_buffer])
    for (int y = 0; y < 240; ++y)
      for (int x = 0; x < 256; ++x)
        if (screen_palette[frames8[frame8_buffer][y][x]] != frames8_ref[frame8_buffer][y][x]) { ++late_bad; y = 240; break; }
  frames8_drawn[frame8_buffer] = 1;
  NesVideo8_Begin(frame8_buffer);
}
static int src_of(int width, int x) {   // the scanline's pixel shown at x of a picture this wide
  if (width == NES_WIDTH_256) return x;
  if (width == NES_WIDTH_320) return x / 5 * 4 + (x % 5 ? x % 5 - 1 : 0);
  return x < 288 ? x / 8 * 7 + (x % 8 ? x % 8 - 1 : 0) : x - 36;
}
static void verify_line(int nLine, const BYTE *px) {
  static const BYTE *prev;
  for (int width = 0; width < NES_WIDTHS; ++width) {
    int w = NesVideo_Width(width), left = NesVideo_Left(width);
    // landscape
    memset(got_fb, 0xa5, 320 * 2); memset(ref_fb, 0xa5, 320 * 2);
    for (int x = 0; x < w; ++x) ref_fb[left + x] = PalTable[px[src_of(width, x)]];
    NesVideo_Line(width, px, (uint32_t *)(got_fb + left));
    if (memcmp(got_fb, ref_fb, 320 * 2)) { if (!verify_bad++) fprintf(stderr, "verify: landscape width %d line %d differs\n", w, nLine); }
    // portrait: this line and the one before
    if (nLine & 1) {
      memset(got_fb, 0xa5, sizeof got_fb); memset(ref_fb, 0xa5, sizeof ref_fb);
      for (int x = 0; x < w; ++x) {
        ref_fb[(left + x) * 240 + 239 - (nLine - 1)] = PalTable[prev[src_of(width, x)]];
        ref_fb[(left + x) * 240 + 239 - nLine] = PalTable[px[src_of(width, x)]];
      }
      NesVideo_Turn(width, prev, px, (uint32_t *)(got_fb + left * 240 + 239 - nLine));
      if (memcmp(got_fb, ref_fb, sizeof got_fb)) { if (!verify_bad++) fprintf(stderr, "verify: portrait width %d line %d differs\n", w, nLine); }
    }
  }
  prev = px;
}
static void verify_line8(int nLine, const BYTE *px) {
  static uint32_t shifted[(8 + 256 + 8) / 4 + 1];
  static uint32_t got8[320 / 4];
  if (nLine == 0) verify_frame8_begin();
  NesVideo8_Sync();
  for (int width = 0; width < NES_WIDTHS; ++width) {
    int w = NesVideo_Width(width), left = NesVideo8_Left(width);
    memset(ref_fb, 0xa5, 320 * 2);
    for (int x = 0; x < w; ++x) ref_fb[left + x] = PalTable[px[src_of(width, x)]];
    // (one of the four places of a line, another one each line, frame and width)
    for (int at = (nLine + frame8_count + width) & 3, once = 0; !once; once = 1) {
      BYTE *line = (BYTE *)shifted + 8 + at;
      memset(shifted, 0xee, sizeof shifted);
      memcpy(line, px, 256);
      memset(got8, 0, sizeof got8);
      NesVideo8_Line(width, line, got8 + left / 4);
      int bad = 0;
      for (int x = 0; x < 320; ++x) {
        BYTE b = ((BYTE *)got8)[x];
        if (x < left || x >= left + w ? b != 0 : screen_palette[b] != ref_fb[x]) bad = 1;
      }
      if (bad && !verify_bad++) fprintf(stderr, "verify: 8-bit width %d line %d differs (line at %d in its word)\n", w, nLine, at);
      if (bad) return;
    }
  }
  // the frame as its buffer keeps it
  uint32_t row[256 / 4];
  NesVideo8_Line(NES_WIDTH_256, px, row);
  memcpy(frames8[frame8_buffer][nLine], row, 256);
  for (int x = 0; x < 256; ++x) frames8_ref[frame8_buffer][nLine][x] = PalTable[px[x]];
}
NES_HOT_PIECE( front, 576 )
NES_HOT_IN( front ) void InfoNES_LineOut(int nLine, const BYTE *px) {
  if (verify) {
    // (the banks first: they clear PalDirty without the 16-bit table)
    DWORD dirty = PalDirty;
    verify_line8(nLine, px);
    PalDirty = dirty;
  }
  if ((present >= 1 && present <= 6) || verify) NesVideo_Sync();
  if (verify) {
    verify_line(nLine, px);
    verify_odd += (int)((uintptr_t)px & 1);
  }
  if (present >= 7) {
    int width = present - 7;
    static int buffer;
    if (nLine == 0) { NesVideo8_Begin(buffer); buffer = (buffer + 1) % NES_BUFFERS; }
    NesVideo8_Sync();
    NesVideo8_Line(width, px, lcd_fb + (nLine * 320 + NesVideo8_Left(width)) / 4);
  } else if (present >= 1 && present <= 3) {
    int width = present - 1;
    NesVideo_Line(width, px, lcd_fb + (nLine * 320 + NesVideo_Left(width)) / 2);
  } else if (present >= 4) {
    int width = present - 4;
    if (nLine & 1) NesVideo_Turn(width, upper_line, px, lcd_fb + (NesVideo_Left(width) * 240 + 239 - nLine) / 2);
    else upper_line = px;
  }
  if (no_hash) return;
  WORD *out = &HostFrame[nLine * NES_DISP_WIDTH];
  for (int x = 0; x < NES_DISP_WIDTH; ++x) out[x] = PalTable[px[x]];
}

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

// Disk System games (.fds). The emulator's own BIOS runs them.
//   -D FRAME:SIDE   at that frame put that side of the disk in (0: the first; -1: take the disk out); up to 16
//   -A              a game's request for another side does not put it in by itself
//   -C FILE         the disk's save file: what the game wrote to the disk before is taken from it at the start
//                   (if it is there and this disk's), and what it has written is put there at the end
//   -W FILE         at the end, the disk as the game left it to a file (its sides, no header)
//   -B FILE         a real BIOS' 8K to run in the place of the emulator's own (tests/fds_diff.sh compares the two;
//                   such a file is not in the repository)
static int disk_frame[16], disk_side[16], disk_events, disk_no_auto;
static long pad_fixed = -1;   // for tests: the two pads' buttons (the second one's times 256), whatever the frame
static const char *disk_out, *disk_changes, *disk_bios;

static int fds_reference_bios(void) {
  if (!disk_bios || !NesDisk_Sides()) return 0;
  FILE *fp = fopen(disk_bios, "rb");
  if (!fp || fread(NesDisk_Bios(), 1, 0x2000, fp) != 0x2000) { fprintf(stderr, "-B: %s is not a BIOS' 8K\n", disk_bios); return -1; }
  fclose(fp);
  K6502_Reset();   // from the vector that is there now
  return 0;
}

static void fds_frame(int frame) {
  for (int i = 0; i < disk_events; ++i)
    if (disk_frame[i] == frame) NesDisk_Insert(disk_side[i]);
}

static void fds_end(void) {
  unsigned at = 0, calls = NesDisk_UnknownCalls(&at);
  if (!rom_path || !NesDisk_Sides()) return;   // (a test that has this file as its harness has no rom_path)
  if (calls) fprintf(stderr, "fds: %u calls to BIOS addresses that are no routine, the last at $%04X\n", calls, at);
  if (NesDisk_BootError()) fprintf(stderr, "fds: the disk did not start: error $%02X\n", NesDisk_BootError());
  uint32_t h = 2166136261u;
  const BYTE *disk = NesDisk_Data(0);
  for (size_t i = 0; i < (size_t)NesDisk_Sides() * DISK_SIDE_BYTES; ++i) h = (h ^ disk[i]) * 16777619u;
  printf("disk %08x side %d changed %d\n", (unsigned)h, NesDisk_Side(), NesDisk_Changed());
  if (disk_changes && NesDisk_Changed() && NesDisk_SaveChanges(disk_changes) != 0) fprintf(stderr, "fds: the save file was not written\n");
  if (disk_out) {
    FILE *fp = fopen(disk_out, "wb");
    if (fp) { fwrite(disk, 1, (size_t)NesDisk_Sides() * DISK_SIDE_BYTES, fp); fclose(fp); }
  }
}

int main(int argc, char **argv) {
  int skip = 0, sound = 0;
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "-f") && i + 1 < argc) frames_to_run = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-i") && i + 1 < argc) parse_input_arg(argv[++i]);
    else if (!strcmp(argv[i], "-p") && i + 1 < argc) ppm_path = argv[++i];
    else if (!strcmp(argv[i], "-e") && i + 1 < argc) hash_every = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-w") && i + 1 < argc) wav_path = argv[++i];
    else if (!strcmp(argv[i], "-k") && i + 1 < argc) skip = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-m") && i + 1 < argc) marker_frame = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-r") && i + 1 < argc) { random_input = 1; random_state = (uint32_t)strtoul(argv[++i], NULL, 0) * 2654435761u + 1; if (!random_state) random_state = 1; }
    else if (!strcmp(argv[i], "-s")) sound = 1;
    else if (!strcmp(argv[i], "-n")) no_hash = 1;
    else if (!strcmp(argv[i], "-P") && i + 1 < argc) present = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-V")) verify = 1;
    else if (!strcmp(argv[i], "-S") && i + 1 < argc) { save_frame = atoi(argv[++i]); save_path = strchr(argv[i], ':') + 1; }
    else if (!strcmp(argv[i], "-L") && i + 1 < argc) { load_frame = atoi(argv[++i]); load_path = strchr(argv[i], ':') + 1; }
    else if (!strcmp(argv[i], "-H") && i + 1 < argc) hash_from = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-I") && i + 1 < argc) input_from = atoi(argv[++i]);
    else if (!strcmp(argv[i], "-E")) hash_each = 1;
    else if (!strcmp(argv[i], "-T")) test_rom = 1;
    else if (!strcmp(argv[i], "-D") && i + 1 < argc && disk_events < 16) { disk_frame[disk_events] = atoi(argv[++i]); disk_side[disk_events++] = atoi(strchr(argv[i], ':') + 1); }
    else if (!strcmp(argv[i], "-A")) disk_no_auto = 1;
    else if (!strcmp(argv[i], "-W") && i + 1 < argc) disk_out = argv[++i];
    else if (!strcmp(argv[i], "-C") && i + 1 < argc) disk_changes = argv[++i];
    else if (!strcmp(argv[i], "-B") && i + 1 < argc) disk_bios = argv[++i];
    else rom_path = argv[i];
  }
  if (!rom_path) { fprintf(stderr, "usage: nes-host ROM [-f frames] [-i input] [-p out.ppm] [-e every] [-w out.raw] [-s] [-k skip] [-m frame] [-r seed]\n"); return 2; }
  if (wav_path) wav_fp = fopen(wav_path, "wb");
  APU_Mute = sound ? 0 : 1;
  if (InfoNES_Load(rom_path) != 0) { fprintf(stderr, "load failed: %s\n", rom_path); return 1; }
  if (fds_reference_bios() != 0) return 1;
  if (disk_changes) NesDisk_LoadChanges(disk_changes);
  if (disk_no_auto) NesDisk_AutoSide(0);
  FrameSkip = (WORD)skip;
  InfoNES_Main();
  if (ppm_path) write_ppm(ppm_path);
  if (wav_fp) fclose(wav_fp);
  printf("frames %d video %08x audio %08x samples %ld\n", frame_no, (unsigned)video_hash, (unsigned)audio_hash, audio_samples);
  if (verify_bad) { fprintf(stderr, "verify: %d lines differ\n", verify_bad); return 3; }
  if (late_bad) { fprintf(stderr, "verify: %d 8-bit frames had other colours by the time their buffer was taken again\n", late_bad); return 3; }
  if (verify && getenv("NES_VERIFY_NOTE")) fprintf(stderr, "verify: %d 8-bit frames, %u times a bank taken from a frame that could be seen\n", frame8_count, (unsigned)NesBankStolen);
  if (verify && getenv("NES_VERIFY_NOTE")) fprintf(stderr, "verify: %d lines at odd addresses, all as the reference\n", verify_odd);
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
  fds_end();
  free(ROM); ROM = NULL;
  free(VROM); VROM = NULL;
}

void InfoNES_LoadFrame() {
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
  *pad1 = frame_no >= input_from ? held : 0;
  *pad2 = 0;
  *system = 0;
  if (pad_fixed >= 0) { *pad1 = (DWORD)(pad_fixed & 0xff); *pad2 = (DWORD)(pad_fixed >> 8); }
  fds_frame(frame_no);
  if (frame_no == save_frame && NesState_Save(save_path, NULL, 0) != 0) { fprintf(stderr, "state: save failed\n"); exit(4); }
  if (frame_no == load_frame && NesState_Load(load_path) != 0) { fprintf(stderr, "state: load failed\n"); exit(4); }
  if (frame_no == hash_from) { video_hash = audio_hash = 2166136261u; audio_samples = 0; }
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
static void (*sound_tap)(int samples, BYTE *w1, BYTE *w2, BYTE *w3, BYTE *w4, BYTE *w5);   // (tests/apu_test.cpp)
void InfoNES_SoundOutput(int samples, BYTE *w1, BYTE *w2, BYTE *w3, BYTE *w4, BYTE *w5) {
  if (sound_tap) sound_tap(samples, w1, w2, w3, w4, w5);
  audio_samples += samples;
  if (no_hash) return;
  for (int i = 0; i < samples; ++i) {
    int v = (APU_MIX(w1[i], w2[i], w3[i], w4[i], w5[i]) - 640) * 32;   // (the calculator's mixer: 2 a step, less the average, times 16)
    int16_t s = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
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
