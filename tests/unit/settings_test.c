// unit-sources: src/ndless/menu/nes_settings.c
// unit-flags: -Isrc/ndless/menu -DNES_MENU_HOST
/* The settings kept behind the program in its own file (src/ndless/menu/nes_selfstore.h, nes_menu.h). */
#include "unit.h"
#include <stdlib.h>
#include "nes_menu.h"
#include "nes_selfstore.h"

#define PROGRAM "build/unit/settings-program.bin"
#define PROGRAM_SIZE 5000

static unsigned char program[PROGRAM_SIZE];

static void write_program(void) {
  FILE *f = fopen(PROGRAM, "wb");
  for (int i = 0; i < PROGRAM_SIZE; ++i)
    program[i] = (unsigned char)(i * 7 + 3);
  fwrite(program, 1, PROGRAM_SIZE, f);
  fclose(f);
}

static long file_size(void) {
  FILE *f = fopen(PROGRAM, "rb");
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fclose(f);
  return n;
}

/* The program's own bytes are as they were written. */
static int program_untouched(void) {
  unsigned char got[PROGRAM_SIZE];
  FILE *f = fopen(PROGRAM, "rb");
  size_t n = fread(got, 1, PROGRAM_SIZE, f);
  fclose(f);
  return n == PROGRAM_SIZE && memcmp(got, program, PROGRAM_SIZE) == 0;
}

static void poke(long at_from_end, unsigned char value) {
  FILE *f = fopen(PROGRAM, "r+b");
  fseek(f, -at_from_end, SEEK_END);
  fputc(value, f);
  fclose(f);
}

int main(void) {
  nes_settings s, d, got;

  nes_settings_defaults(&d);
  CHECK_EQ(d.volume, 14);
  CHECK_EQ(d.screen_size, 2);
  CHECK_EQ(d.frameskip, 0);
  CHECK_EQ(d.bluetooth, 1);   /* (on, as gpSP 2.0) */
  CHECK_EQ(d.bluetooth_set, 0);
  CHECK_EQ(d.ff_hold, 0);   /* (fast forward toggles) */
  CHECK_EQ(d.full_colour, 0);
  CHECK_EQ(d.keys[NES_ACT_A][0], 122);   /* ctrl */
  CHECK_EQ(d.keys[NES_ACT_MENU][0], 102);
  CHECK_EQ(d.pad[NES_ACT_B][0], 5);      /* the bottom face button (bit 4) */
  CHECK_EQ(d.keys[NES_ACT_TURBO_A][0], 0);

  /* A program file fresh from the PC has no settings: the defaults, and "none" said. */
  write_program();
  memset(&got, 0xEE, sizeof got);
  CHECK_EQ(nes_settings_load(PROGRAM, &got), -1);
  CHECK(memcmp(&got, &d, sizeof d) == 0);
  CHECK_EQ(nes_settings_load(NULL, &got), -1);
  CHECK_EQ(nes_settings_load("build/unit/no-such-file", &got), -1);

  /* Saved, they come back, and the file is the program, the area and its footer. */
  s = d;
  s.volume = 3;
  s.screen_size = 1;
  s.frameskip = 4;
  s.fps_counter = 1;
  s.palette = 1;
  s.hide_edges = 1;
  s.bluetooth = 0;
  s.bluetooth_set = 1;    /* switched off by the player: kept */
  s.full_colour = 1;
  s.ff_hold = 1;
  s.reserved[5] = 0x5A;   /* a later build's setting comes back as it was */
  s.keys[NES_ACT_A][0] = 50;   /* K */
  s.keys[NES_ACT_A][1] = 51;   /* J */
  s.keys[NES_ACT_TURBO_B][0] = 23;
  s.pad[NES_ACT_START][1] = 18;
  CHECK_EQ(nes_settings_save(PROGRAM, &s), 0);
  CHECK_EQ(file_size(), PROGRAM_SIZE + SELFSTORE_SIZE + 16);
  CHECK(program_untouched());
  CHECK_EQ(nes_settings_load(PROGRAM, &got), 0);
  CHECK(memcmp(&got, &s, sizeof s) == 0);

  /* Saved again, changed or not, the file does not grow and the program's bytes are not written. */
  CHECK_EQ(nes_settings_save(PROGRAM, &s), 0);
  s.volume = 20;
  CHECK_EQ(nes_settings_save(PROGRAM, &s), 0);
  CHECK_EQ(file_size(), PROGRAM_SIZE + SELFSTORE_SIZE + 16);
  CHECK(program_untouched());
  CHECK_EQ(nes_settings_load(PROGRAM, &got), 0);
  CHECK_EQ(got.volume, 20);

  /* A value out of its range (another build's, a damaged file's) is that setting's default; the rest stay. */
  {
    nes_settings bad = s;
    bad.volume = 21;
    bad.screen_size = 3;
    bad.frameskip = 5;
    bad.fps_counter = 2;
    bad.palette = 2;
    bad.hide_edges = 9;
    bad.bluetooth = 2;
    bad.full_colour = 2;
    bad.ff_hold = 7;
    CHECK_EQ(nes_settings_save(PROGRAM, &bad), 0);
    CHECK_EQ(nes_settings_load(PROGRAM, &got), 0);
    CHECK_EQ(got.volume, d.volume);
    CHECK_EQ(got.screen_size, d.screen_size);
    CHECK_EQ(got.frameskip, d.frameskip);
    CHECK_EQ(got.fps_counter, d.fps_counter);
    CHECK_EQ(got.palette, d.palette);
    CHECK_EQ(got.hide_edges, d.hide_edges);
    CHECK_EQ(got.bluetooth, d.bluetooth);
    CHECK_EQ(got.full_colour, d.full_colour);
    CHECK_EQ(got.ff_hold, d.ff_hold);
    CHECK_EQ(got.reserved[5], 0x5A);
  }

  /* Bluetooth off in a file whose switch the player never set (a build from before it came on by default): on */
  {
    nes_settings old = s;
    old.bluetooth = 0;
    old.bluetooth_set = 0;
    CHECK_EQ(nes_settings_save(PROGRAM, &old), 0);
    CHECK_EQ(nes_settings_load(PROGRAM, &got), 0);
    CHECK_EQ(got.bluetooth, 1);
    CHECK_EQ(got.bluetooth_set, 0);
    CHECK_EQ(got.keys[NES_ACT_A][1], 51);
  }

  /* A number that is no key (a damaged file, another build's): every key as NesNspire comes, the rest kept */
  {
    nes_settings bad = s;
    bad.keys[NES_ACT_B][0] = 3;     /* no key has the number 3 */
    CHECK_EQ(nes_settings_save(PROGRAM, &bad), 0);
    CHECK_EQ(nes_settings_load(PROGRAM, &got), 0);
    CHECK(memcmp(got.keys, d.keys, sizeof d.keys) == 0);
    CHECK(memcmp(got.pad, d.pad, sizeof d.pad) == 0);
    CHECK_EQ(got.volume, 20);
    bad = s;
    bad.pad[NES_ACT_B][0] = 19;     /* past the last button */
    CHECK_EQ(nes_settings_save(PROGRAM, &bad), 0);
    CHECK_EQ(nes_settings_load(PROGRAM, &got), 0);
    CHECK(memcmp(got.pad, d.pad, sizeof d.pad) == 0);
  }

  /* An older build's record (its 16 bytes, no keys): its settings, the keys as NesNspire comes */
  {
    unsigned char rec[4 + 16];
    rec[0] = 'N';
    rec[1] = 'S';
    rec[2] = 1;
    rec[3] = 16;
    memset(rec + 4, 0, 16);
    rec[4] = 9;   /* volume */
    CHECK_EQ(selfstore_write(PROGRAM, rec, sizeof rec), 1);
    CHECK_EQ(nes_settings_load(PROGRAM, &got), 0);
    CHECK_EQ(got.volume, 9);
    CHECK_EQ(got.bluetooth, 1);
    CHECK(memcmp(got.keys, d.keys, sizeof d.keys) == 0);
    CHECK(memcmp(got.pad, d.pad, sizeof d.pad) == 0);
  }

  /* A damaged area (one byte of the settings changed: the sum no longer fits) or a damaged footer: the defaults. */
  CHECK_EQ(nes_settings_save(PROGRAM, &s), 0);
  poke(SELFSTORE_SIZE + 16 - 5, 0x77);
  CHECK_EQ(nes_settings_load(PROGRAM, &got), -1);
  CHECK(memcmp(&got, &d, sizeof d) == 0);
  write_program();
  CHECK_EQ(nes_settings_save(PROGRAM, &s), 0);
  poke(16, 'X');   /* the footer's first letter */
  CHECK_EQ(nes_settings_load(PROGRAM, &got), -1);

  /* The raw store: what is read back is what was written; more than the area holds is refused. */
  write_program();
  {
    unsigned char data[300], back[300];
    for (int i = 0; i < 300; ++i)
      data[i] = (unsigned char)(255 - i);
    CHECK_EQ(selfstore_read(PROGRAM, back, sizeof back), -1);
    CHECK_EQ(selfstore_write(PROGRAM, data, 300), 1);
    CHECK_EQ(selfstore_read(PROGRAM, back, sizeof back), 300);
    CHECK(memcmp(back, data, 300) == 0);
    /* more stored than there is room for: refused, and nothing written into the room */
    memset(back, 0, sizeof back);
    CHECK_EQ(selfstore_read(PROGRAM, back, 10), -1);
    CHECK_EQ(back[0], 0);
    static unsigned char big[SELFSTORE_SIZE + 1];
    CHECK_EQ(selfstore_write(PROGRAM, big, sizeof big), 0);
    CHECK(program_untouched());
  }

  remove(PROGRAM);
  return unit_done();
}
