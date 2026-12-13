// Mapper fuzzer: for one mapper number and one cartridge size, calls the
// mapper's hooks (register writes at $4018-$FFFF, reads at $4018-$5FFF,
// H-Sync, V-Sync, the PPU and render callbacks) with random arguments and
// after every call checks that each bank pointer the core reads through
// (ROMBANK0-3, SRAMBANK, PPUBANK[0..15]) lies wholly inside the ROM, the
// VROM or one of the RAM arrays. Built with the sanitizers, so a mapper
// overrunning one of its own arrays or dividing by zero stops it too.
//
//   mapper-fuzz MAPPER PRG16K CHR8K [seed] [calls]     exit 0 = clean
// tests/mapper_fuzz.sh runs it for every mapper of MapperTable and a set of
// sizes (including sizes smaller than the mapper's games ever had, a size
// that is not a power of two, and no VROM).
#define main host_main
#include "host_main.cpp"
#undef main
#include "../src/InfoNES_Mapper.h"

extern BYTE Map5_Wram[], Map5_Ex_Ram[], Map5_Ex_Vram[], Map5_Ex_Nam[];
extern BYTE Map6_Chr_Ram[], Map19_Chr_Ram[], Map85_Chr_Ram[];
extern BYTE Map185_Dummy_Chr_Rom[], Map188_Dummy[];

struct Region { const char *name; BYTE *base; size_t size; };
static Region regions[20];
static int region_count;
static void region(const char *name, BYTE *base, size_t size) {
  if (base && size) { regions[region_count].name = name; regions[region_count].base = base; regions[region_count].size = size; ++region_count; }
}

static int inside(const BYTE *p, size_t len) {
  for (int i = 0; i < region_count; ++i)
    if (p >= regions[i].base && p + len <= regions[i].base + regions[i].size) return 1;
  return 0;
}

static const char *last_op = "init";
static unsigned last_a, last_d;
static long call_no;

static void check(void) {
  BYTE *prg[5] = { ROMBANK0, ROMBANK1, ROMBANK2, ROMBANK3, SRAMBANK };
  static const char *names[5] = { "ROMBANK0", "ROMBANK1", "ROMBANK2", "ROMBANK3", "SRAMBANK" };
  for (int i = 0; i < 5; ++i)
    if (!inside(prg[i], 0x2000)) {
      printf("FAIL mapper %d prg %d chr %d: %s = %p outside every region after call %ld %s(%04x, %02x)\n",
             MapperNo, NesHeader.byRomSize, NesHeader.byVRomSize, names[i], (void *)prg[i], call_no, last_op, last_a, last_d);
      exit(3);
    }
  for (int i = 0; i < 16; ++i)
    if (!inside(PPUBANK[i], 0x400)) {
      printf("FAIL mapper %d prg %d chr %d: PPUBANK[%d] = %p outside every region after call %ld %s(%04x, %02x)\n",
             MapperNo, NesHeader.byRomSize, NesHeader.byVRomSize, i, (void *)PPUBANK[i], call_no, last_op, last_a, last_d);
      exit(3);
    }
}

static uint32_t rnd_state = 1;
static uint32_t rnd(void) {
  rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 17; rnd_state ^= rnd_state << 5;
  return rnd_state;
}

int main(int argc, char **argv) {
  if (argc < 4) { fprintf(stderr, "usage: mapper-fuzz MAPPER PRG16K CHR8K [seed] [calls]\n"); return 2; }
  int mapper = atoi(argv[1]), prg = atoi(argv[2]), chr = atoi(argv[3]);
  rnd_state = (argc > 4 ? (uint32_t)strtoul(argv[4], NULL, 0) : 1) * 2654435761u + 1;
  long calls = argc > 5 ? atol(argv[5]) : 200000;

  memset(&NesHeader, 0, sizeof NesHeader);
  memcpy(NesHeader.byID, "NES\x1a", 4);
  NesHeader.byRomSize = (BYTE)prg;
  NesHeader.byVRomSize = (BYTE)chr;
  NesHeader.byInfo1 = (BYTE)((mapper & 15) << 4) | (rnd() & 0x0b);   // mirroring, SRAM, 4-screen at random
  NesHeader.byInfo2 = (BYTE)(mapper & 0xf0);
  if (mapper == 20) {
    // The Disk System is no cartridge: a disk of random bytes with one to four sides, as InfoNES_RomFile.h
    // hands a .fds file to the core (NES_Disk.h); its hooks are the RAM adapter's registers and the drive
    int sides = 1 + prg % 4;
    prg = (2 * sides * 65500 + 0x3fff) / 0x4000 + 1;
    chr = 0;
    memcpy(NesHeader.byID, "FDS\x1a", 4);
    NesHeader.byRomSize = (BYTE)prg;
    NesHeader.byVRomSize = 0;
    NesHeader.byInfo1 = 0x40;
    NesHeader.byInfo2 = 0x10;
    NesHeader.byReserve[0] = (BYTE)sides;
  }
  ROM = (BYTE *)malloc(prg * 0x4000);
  for (int i = 0; i < prg * 0x4000; ++i) ROM[i] = (BYTE)rnd();
  if (chr) { VROM = (BYTE *)malloc(chr * 0x2000); for (int i = 0; i < chr * 0x2000; ++i) VROM[i] = (BYTE)rnd(); }

  region("ROM", ROM, prg * 0x4000);
  region("VROM", VROM, chr * 0x2000);
  region("PPURAM", PPURAM, PPURAM_SIZE);
  region("SRAM", SRAM, SRAM_SIZE);
  region("RAM", RAM, RAM_SIZE);
  region("DRAM", DRAM, DRAM_SIZE);
  region("CRAM_Ext", CRAM_Ext, CRAM_EXT_SIZE);
  region("Map5_Wram", Map5_Wram, 0x2000 * 8);
  region("Map5_Ex_Ram", Map5_Ex_Ram, 0x400);
  region("Map5_Ex_Vram", Map5_Ex_Vram, 0x400);
  region("Map5_Ex_Nam", Map5_Ex_Nam, 0x400);
  region("Map6_Chr_Ram", Map6_Chr_Ram, 0x2000 * 4);
  region("Map19_Chr_Ram", Map19_Chr_Ram, 0x2000);
  region("Map85_Chr_Ram", Map85_Chr_Ram, 0x100 * 0x400);
  region("Map185_Dummy_Chr_Rom", Map185_Dummy_Chr_Rom, 0x400);
  region("Map188_Dummy", Map188_Dummy, 0x2000);

  APU_Mute = 1;
  InfoNES_Init();
  // The bank pointers start as a previous game (or nothing) left them.
  ROMBANK0 = ROMBANK1 = ROMBANK2 = ROMBANK3 = SRAMBANK = NULL;
  if (InfoNES_Reset() != 0) { printf("mapper %d: reset refused\n", mapper); return 1; }
  check();

  for (call_no = 0; call_no < calls; ++call_no) {
    uint32_t r = rnd();
    last_a = 0; last_d = (r >> 8) & 0xff;
    // Mostly small values early on (the registers' low bits select what the
    // next write means), anything later.
    if ((r >> 28) < 4) last_d &= 0x0f;
    PPU_Scanline = (WORD)((r >> 16) % 263);
    if ((r & 0x70) == 0) PPU_R1 = (BYTE)(rnd() & 0xff);
    switch (r & 15) {
      default:
        last_op = "Write"; last_a = 0x8000 | (rnd() & 0x7fff);
        if (r & 0x80000000u) last_a &= 0xf00f;      // the usual register addresses
        MapperWrite((WORD)last_a, (BYTE)last_d); break;
      case 8:
        last_op = "Apu"; last_a = 0x4018 + rnd() % (0x6000 - 0x4018);
        if (r & 0x80000000u) last_a = 0x4100 | (last_a & 0x1f0f);
        MapperApu((WORD)last_a, (BYTE)last_d); break;
      case 9:
        last_op = "Sram"; last_a = 0x6000 | (rnd() & 0x1fff);
        if (r & 0x80000000u) last_a &= 0xf00f;
        MapperSram((WORD)last_a, (BYTE)last_d); break;
      case 10:
        last_op = "ReadApu"; last_a = 0x4018 + rnd() % (0x6000 - 0x4018);
        (void)MapperReadApu((WORD)last_a); break;
      case 11: case 12:
        last_op = "HSync"; MapperHSync(); break;
      case 13:
        last_op = "VSync"; MapperVSync(); break;
      case 14:
        last_op = "PPU"; last_a = rnd() & 0x1fff; MapperPPU((WORD)last_a); break;
      case 15:
        last_op = "RenderScreen"; last_d = (r >> 8) & 1; MapperRenderScreen((BYTE)last_d); break;
    }
    check();
    if ((call_no & 0x3ff) == 0) {
      // What the core does with the pointers: read every bank end to end.
      volatile unsigned sum = 0;
      BYTE *b[5] = { ROMBANK0, ROMBANK1, ROMBANK2, ROMBANK3, SRAMBANK };
      for (int i = 0; i < 5; ++i) sum += b[i][0] + b[i][0x1fff];
      for (int i = 0; i < 16; ++i) sum += PPUBANK[i][0] + PPUBANK[i][0x3ff];
    }
    if ((call_no & 0xfff) == 0xfff && (rnd() & 3) == 0) { InfoNES_Reset(); check(); }   // a reset in mid-game
  }
  printf("ok mapper %d prg %d chr %d\n", mapper, prg, chr);
  return 0;
}
