// unit-sources: src/ndless/rom_source.c
// unit-flags: -Isrc/ndless
/* src/ndless/rom_source.h: which files are games, and a game's image from its file. */
#include "unit.h"
#include <stdlib.h>
#include "rom_source.h"

#define FILE_A "build/unit/rom-source-a.nes.tns"

static void write_file(const char *path, const unsigned char *data, size_t n) {
  FILE *f = fopen(path, "wb");
  if (n)
    fwrite(data, 1, n, f);
  fclose(f);
}

int main(void) {
  /* A game's file is NAME.nes.tns, whatever the case; the title is NAME. */
  CHECK_EQ(rom_source_title_len("Mario.nes.tns"), 5);
  CHECK_EQ(rom_source_title_len("MARIO.NES.TNS"), 5);
  CHECK_EQ(rom_source_title_len("a.b.c (USA).nes.tns"), 11);
  CHECK_EQ(rom_source_title_len(".nes.tns"), 0);          /* no name at all */
  CHECK_EQ(rom_source_title_len("Mario.nes"), 0);          /* not a calculator file */
  CHECK_EQ(rom_source_title_len("Mario.tns"), 0);
  CHECK_EQ(rom_source_title_len("Mario.nes.st1.tns"), 0);  /* a save state is not a game */
  CHECK_EQ(rom_source_title_len("Mario.nes.srm"), 0);
  CHECK_EQ(rom_source_title_len("NesNspire.tns"), 0);
  CHECK_EQ(rom_source_title_len("nes.tns"), 0);
  CHECK_EQ(rom_source_title_len(""), 0);
  /* A Disk System disk is NAME.fds.tns. */
  CHECK_EQ(rom_source_title_len("Zelda.fds.tns"), 5);
  CHECK_EQ(rom_source_title_len("ZELDA.FDS.TNS"), 5);
  CHECK_EQ(rom_source_title_len("a.nes.fds.tns"), 5);      /* the last ending counts */
  CHECK_EQ(rom_source_title_len("a.fds.nes.tns"), 5);
  CHECK_EQ(rom_source_title_len(".fds.tns"), 0);
  CHECK_EQ(rom_source_title_len("Zelda.fds"), 0);
  CHECK_EQ(rom_source_title_len("Zelda.fds.srm"), 0);      /* what the game wrote to its disk is not a game */
  CHECK_EQ(rom_source_title_len("Zelda.fds.st1.tns"), 0);
  CHECK_EQ(rom_source_title_len("fds.tns"), 0);
  {
    char longname[400];
    memset(longname, 'x', sizeof longname);
    strcpy(longname + 380, ".nes.tns");
    CHECK_EQ(rom_source_title_len(longname), 0);   /* longer than any name the calculator has: not taken */
  }

  /* The whole image and its first bytes. */
  {
    unsigned char data[3000], peek[16];
    uint8_t *image = (uint8_t *)1;
    size_t size = 99;
    for (int i = 0; i < 3000; ++i)
      data[i] = (unsigned char)(i ^ (i >> 8));
    write_file(FILE_A, data, sizeof data);
    CHECK(rom_source_read(FILE_A, &image, &size) == NULL);
    CHECK_EQ(size, 3000);
    CHECK(image != NULL && memcmp(image, data, 3000) == 0);
    free(image);
    CHECK_EQ(rom_source_peek(FILE_A, peek, 16), 16);
    CHECK(memcmp(peek, data, 16) == 0);

    /* shorter than what the list asks for: what there is */
    write_file(FILE_A, data, 5);
    memset(peek, 0xEE, sizeof peek);
    CHECK_EQ(rom_source_peek(FILE_A, peek, 16), 5);
    CHECK(memcmp(peek, data, 5) == 0);
    CHECK_EQ(peek[5], 0xEE);
  }

  /* An empty file, a missing file: a message, no image. */
  {
    uint8_t *image = (uint8_t *)1;
    size_t size = 99;
    unsigned char peek[16];
    write_file(FILE_A, NULL, 0);
    CHECK(rom_source_read(FILE_A, &image, &size) != NULL);
    CHECK(image == NULL);
    CHECK_EQ(size, 0);
    CHECK_EQ(rom_source_peek(FILE_A, peek, 16), 0);
    image = (uint8_t *)1;
    size = 99;
    CHECK(rom_source_read("build/unit/no-such-game.nes.tns", &image, &size) != NULL);
    CHECK(image == NULL);
    CHECK_EQ(size, 0);
    CHECK_EQ(rom_source_peek("build/unit/no-such-game.nes.tns", peek, 16), 0);
  }

  remove(FILE_A);
  return unit_done();
}
