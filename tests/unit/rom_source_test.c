// unit-sources: src/ndless/rom_source.c src/ndless/rom_zip.c
// unit-flags: -Isrc/ndless -lz
/* src/ndless/rom_source.h: which files are games, and a game's image from its file, plain or in a zip (the zip
   reader's own tests are zip_test.c; here, that a zip on the disk is found, read and closed). */
#include "unit.h"
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#include "rom_source.h"
#include "zip_make.h"

#define FILE_A "build/unit/rom-source-a.nes.tns"
#define FILE_Z "build/unit/rom-source-z.zip.tns"

/* The number the next opened file gets: the same before and after if every file opened between was closed. */
static int next_file(void) {
  int fd = open("/dev/null", O_RDONLY);
  close(fd);
  return fd;
}

static void write_file(const char *path, const unsigned char *data, size_t n) {
  FILE *f = fopen(path, "wb");
  if (n)
    fwrite(data, 1, n, f);
  fclose(f);
}

int main(void) {
  int first_file = next_file();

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
  {
    char longname[400];
    memset(longname, 'x', sizeof longname);
    strcpy(longname + 380, ".nes.tns");
    CHECK_EQ(rom_source_title_len(longname), 0);   /* longer than any name the calculator has: not taken */
  }
  /* A zip as it was downloaded, NAME.zip.tns, is a game by the same title. */
  CHECK_EQ(rom_source_title_len("Mario.zip.tns"), 5);
  CHECK_EQ(rom_source_title_len("Super Mario Bros. (World).ZIP.TNS"), 25);
  CHECK_EQ(rom_source_title_len("Mario.nes.zip.tns"), 9);
  CHECK_EQ(rom_source_title_len(".zip.tns"), 0);
  CHECK_EQ(rom_source_title_len("Mario.zip"), 0);
  CHECK_EQ(rom_source_title_len("Mario.zip.st1.tns"), 0);   /* a zipped game's save state and save are no games */
  CHECK_EQ(rom_source_title_len("Mario.zip.srm"), 0);
  CHECK_EQ(rom_source_title_len("Mario.7z.tns"), 0);
  CHECK_EQ(rom_source_title_len("zip.tns"), 0);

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

  /* A game in a zip, stored and deflated: the image inside, and its first bytes. The game's name in the zip ends
     as a game file's does, in any case; what else is in the zip is passed over. */
  {
    static unsigned char data[3000], peek[5000];
    for (int i = 0; i < 3000; ++i)
      data[i] = (unsigned char)(i ^ (i >> 7));
    memcpy(data, "NES\x1a", 4);
    for (int method = 0; method <= 8; method += 8) {
      uint8_t *image = NULL;
      size_t size = 0;
      zip_start();
      zip_file("Read me.txt", (const uint8_t *)"downloaded", 10, 0, 0);
      zip_file(method ? "Some Game (USA).nes" : "folder/SOME GAME.NES", data, sizeof data, method, 6);
      zip_end("a note", 6);
      write_file(FILE_Z, made, made_len);
      CHECK(rom_source_read(FILE_Z, &image, &size) == NULL);
      CHECK_EQ(size, 3000);
      CHECK(image != NULL && memcmp(image, data, 3000) == 0);
      free(image);
      memset(peek, 0xEE, sizeof peek);
      CHECK_EQ(rom_source_peek(FILE_Z, peek, 16), 16);
      CHECK(memcmp(peek, data, 16) == 0);
      CHECK_EQ(peek[16], 0xEE);
      CHECK_EQ(rom_source_peek(FILE_Z, peek, sizeof peek), 3000);   /* asked for more than the game is */
      CHECK(memcmp(peek, data, 3000) == 0);
      CHECK_EQ(rom_source_peek(FILE_Z, peek, 3), 3);                /* and for less than says what a file is */
      CHECK(memcmp(peek, "NES", 3) == 0);

      /* What a file is, its first bytes say, not its name: the zip called .nes.tns is read as a zip ... */
      write_file(FILE_A, made, made_len);
      image = NULL;
      CHECK(rom_source_read(FILE_A, &image, &size) == NULL);
      CHECK(size == 3000 && image != NULL && memcmp(image, data, 3000) == 0);
      free(image);
      CHECK_EQ(rom_source_peek(FILE_A, peek, 16), 16);
      CHECK(memcmp(peek, data, 16) == 0);
    }
    /* ... and a plain image called .zip.tns as an image */
    {
      uint8_t *image = NULL;
      size_t size = 0;
      write_file(FILE_Z, data, sizeof data);
      CHECK(rom_source_read(FILE_Z, &image, &size) == NULL);
      CHECK(size == 3000 && image != NULL && memcmp(image, data, 3000) == 0);
      free(image);
      CHECK_EQ(rom_source_peek(FILE_Z, peek, 16), 16);
      CHECK(memcmp(peek, data, 16) == 0);
      /* (a plain file's first bytes in amounts around the four that are looked at to tell) */
      for (size_t n = 0; n <= 6; ++n) {
        memset(peek, 0xEE, sizeof peek);
        CHECK_EQ(rom_source_peek(FILE_Z, peek, n), n);
        CHECK(memcmp(peek, data, n) == 0);
        CHECK_EQ(peek[n], 0xEE);
        write_file(FILE_A, data, n);
        CHECK_EQ(rom_source_peek(FILE_A, peek, 16), n);
        CHECK(memcmp(peek, data, n) == 0);
      }
    }

    /* A zip that cannot be read ends in the zip reader's message and no image: no game in it (an ending that
       is not a game's), cut short, and a game said to be bigger than any game is (which is this file's limit
       handed on: 8 MB and a little). */
    {
      uint8_t *image = (uint8_t *)1;
      size_t size = 99;
      zip_start();
      zip_file("Some Game.gba", data, sizeof data, 8, 6);
      zip_end(NULL, 0);
      write_file(FILE_Z, made, made_len);
      CHECK_STR(rom_source_read(FILE_Z, &image, &size), "There is no game in the zip file");
      CHECK(image == NULL && size == 0);
      CHECK_EQ(rom_source_peek(FILE_Z, peek, 16), 0);

      zip_start();
      zip_file("Some Game.nes", data, sizeof data, 8, 6);
      zip_end(NULL, 0);
      write_file(FILE_Z, made, made_len - 1);
      image = (uint8_t *)1;
      size = 99;
      CHECK_STR(rom_source_read(FILE_Z, &image, &size), "The zip file is damaged");
      CHECK(image == NULL && size == 0);
      CHECK_EQ(rom_source_peek(FILE_Z, peek, 16), 0);
      write_file(FILE_Z, made, 4);   /* (only the bytes that say it is a zip) */
      CHECK_STR(rom_source_read(FILE_Z, &image, &size), "The zip file is damaged");
      CHECK_EQ(rom_source_peek(FILE_Z, peek, 16), 0);

      put32(part[0].line + L_SIZE, 8u * 1024 * 1024 + 1024);
      write_file(FILE_Z, made, made_len);
      /* (as big as a game may be: taken as far as the unpacking, which finds it is not) */
      CHECK_STR(rom_source_read(FILE_Z, &image, &size), "The zip file is damaged");
      put32(part[0].line + L_SIZE, 8u * 1024 * 1024 + 1025);
      write_file(FILE_Z, made, made_len);
      CHECK_STR(rom_source_read(FILE_Z, &image, &size), "The game in the zip file is too big");
      CHECK(image == NULL && size == 0);
    }
  }

  /* Every file opened was closed again. */
  CHECK_EQ(next_file(), first_file);

  remove(FILE_A);
  remove(FILE_Z);
  return unit_done();
}
