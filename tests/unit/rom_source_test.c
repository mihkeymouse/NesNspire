// unit-sources: src/ndless/rom_source.c
// unit-sources: src/ndless/dev/dev_drive.c src/ndless/dev/nspire_drive.c tests/unit/fake_usbms.c
// unit-flags: -Isrc/ndless -DNSPIRE_HOST -Isrc/ndless/dev -Ithird_party/nspire-usbms
/* src/ndless/rom_source.h: which files are games, and a game's image from its file: a file of the PC's here
 * (the calculator's), and a file on the USB flash drive (a path that starts with "usb:/": the device layer's
 * stream over a drive made of memory, fake_usbms.h). */
#include "unit.h"
#include <stdlib.h>
#include "rom_source.h"
#include "fake_usbms.h"
#include "nes_devices.h"
#include "nspire_drive.h"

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

  /* ---- A game on the USB flash drive ---- */
  {
    static unsigned char data[70000];
    unsigned char peek[16];
    uint8_t *image = (uint8_t *)1;
    size_t size = 99;
    for (int i = 0; i < 70000; ++i)
      data[i] = (unsigned char)(i * 13 + (i >> 9));
    fake_drive_empty();
    fake_drive_file("/NES/Zelda (USA).nes", data, 70000);
    fake_drive_file("/NES/Crème brûlée.nes.tns", data, 3000);
    fake_drive_file("/short.nes", data, 5);
    fake_drive_file("/empty.nes", "", 0);
    fake_drive_big_file("/toobig.nes", 8u * 1024 * 1024 + 1025);
    fake_drive_big_file("/biggest.nes", 8u * 1024 * 1024 + 1024);
    fake_drive_start();

    /* no drive in: no image, a message; nothing asked of a drive that is not there */
    CHECK(rom_source_read("usb:/NES/Zelda (USA).nes", &image, &size) != NULL);
    CHECK(image == NULL);
    CHECK_EQ(size, 0);
    CHECK_EQ(rom_source_peek("usb:/NES/Zelda (USA).nes", peek, 16), 0);

    /* a drive the OS attached and nothing opened: the first file read opens it */
    fake_drive_in();
    CHECK_EQ(rom_source_peek("usb:/NES/Zelda (USA).nes", peek, 16), 16);
    CHECK(memcmp(peek, data, 16) == 0);
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
    CHECK_EQ(fake_drive_files_open(), 0);

    /* the whole image, byte for byte; the file is closed after it */
    CHECK(rom_source_read("usb:/NES/Zelda (USA).nes", &image, &size) == NULL);
    CHECK_EQ(size, 70000);
    CHECK(image != NULL && memcmp(image, data, 70000) == 0);
    free(image);
    CHECK_EQ(fake_drive_files_open(), 0);
    /* a name outside ASCII, as the drive has it */
    image = (uint8_t *)1;
    CHECK(rom_source_read("usb:/NES/Crème brûlée.nes.tns", &image, &size) == NULL);
    CHECK_EQ(size, 3000);
    CHECK(image != NULL && memcmp(image, data, 3000) == 0);
    free(image);
    /* shorter than what the list asks for: what there is */
    memset(peek, 0xEE, sizeof peek);
    CHECK_EQ(rom_source_peek("usb:/short.nes", peek, 16), 5);
    CHECK(memcmp(peek, data, 5) == 0);
    CHECK_EQ(peek[5], 0xEE);

    /* a file that is not there, an empty one, a folder: a message, no image */
    image = (uint8_t *)1;
    size = 99;
    CHECK_STR(rom_source_read("usb:/NES/Nothing.nes", &image, &size), "The file cannot be opened");
    CHECK(image == NULL);
    CHECK_EQ(size, 0);
    CHECK_EQ(rom_source_peek("usb:/NES/Nothing.nes", peek, 16), 0);
    image = (uint8_t *)1;
    CHECK_STR(rom_source_read("usb:/empty.nes", &image, &size), "The file is empty or cannot be read");
    CHECK(image == NULL);
    CHECK_EQ(rom_source_peek("usb:/empty.nes", peek, 16), 0);
    CHECK(rom_source_read("usb:/NES", &image, &size) != NULL);
    CHECK(image == NULL);

    /* a file too big to be a game is refused by its size: none of it is read */
    {
      unsigned long before = fake_drive_read_bytes();
      image = (uint8_t *)1;
      CHECK_STR(rom_source_read("usb:/toobig.nes", &image, &size), "The file is too big for a game");
      CHECK(image == NULL);
      CHECK_EQ(fake_drive_read_bytes(), before);
      /* the biggest a game's file can be is read (8 MB and a header's kilobyte) */
      CHECK(rom_source_read("usb:/biggest.nes", &image, &size) == NULL);
      CHECK_EQ(size, 8u * 1024 * 1024 + 1024);
      CHECK(image != NULL && image[0] == 0x5A && image[size - 1] == 0x5A);
      free(image);
    }

    /* the drive pulled out in the middle of the read (after 30000 of the 70000 bytes): no image, a message,
     * the file closed, and the device layer has the reason for the user */
    {
      unsigned long before = fake_drive_read_bytes();
      devices_drive_game_begin("usb:/NES/Zelda (USA).nes");
      fake_faults.pull_after = (long)before + 30000;
      image = (uint8_t *)1;
      size = 99;
      CHECK_STR(rom_source_read("usb:/NES/Zelda (USA).nes", &image, &size), "The file cannot be read");
      devices_drive_game_end(0);
      CHECK(image == NULL);
      CHECK_EQ(size, 0);
      CHECK(fake_drive_read_bytes() <= before + 30000);
      CHECK_EQ(fake_drive_files_open(), 0);
      CHECK(devices_drive_load_error() != NULL);
      nspire_drive_poll();
      CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_NONE);
      /* gone: nothing opens */
      CHECK_STR(rom_source_read("usb:/NES/Zelda (USA).nes", &image, &size), "The file cannot be opened");
      CHECK_EQ(rom_source_peek("usb:/NES/Zelda (USA).nes", peek, 16), 0);
      /* plugged in again: the same call reads the game */
      fake_drive_in();
      devices_drive_game_begin("usb:/NES/Zelda (USA).nes");
      CHECK(rom_source_read("usb:/NES/Zelda (USA).nes", &image, &size) == NULL);
      devices_drive_game_end(1);
      CHECK_EQ(size, 70000);
      CHECK(image != NULL && memcmp(image, data, 70000) == 0);
      free(image);
    }

    /* a file that ends before its size says (cut short on the drive), and one a read of which fails with the
     * drive still in: no image, a message; the drive stays opened and the next file reads */
    image = (uint8_t *)1;
    fake_faults.ends_at = 40000;
    CHECK_STR(rom_source_read("usb:/NES/Zelda (USA).nes", &image, &size), "The file cannot be read");
    CHECK(image == NULL);
    CHECK_EQ(size, 0);
    fake_faults.ends_at = 0;                                  /* nothing at all behind its size */
    CHECK_STR(rom_source_read("usb:/NES/Zelda (USA).nes", &image, &size), "The file cannot be read");
    CHECK_EQ(rom_source_peek("usb:/NES/Zelda (USA).nes", peek, 16), 0);
    fake_faults.ends_at = 7;
    CHECK_EQ(rom_source_peek("usb:/NES/Zelda (USA).nes", peek, 16), 7);
    fake_faults.ends_at = -1;
    fake_faults.fail_at = 65536;
    image = (uint8_t *)1;
    CHECK_STR(rom_source_read("usb:/NES/Zelda (USA).nes", &image, &size), "The file cannot be read");
    CHECK(image == NULL);
    CHECK_EQ(size, 0);
    CHECK_EQ(rom_source_peek("usb:/NES/Zelda (USA).nes", peek, 16), 16);   /* (its first bytes are before it) */
    fake_faults.fail_at = 0;
    CHECK_EQ(rom_source_peek("usb:/NES/Zelda (USA).nes", peek, 16), 0);
    fake_faults.fail_at = -1;
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
    CHECK_EQ(fake_drive_files_open(), 0);
    CHECK(rom_source_read("usb:/NES/Crème brûlée.nes.tns", &image, &size) == NULL);
    CHECK_EQ(size, 3000);
    free(image);

    /* a path that only looks like the drive's is a file of the calculator's */
    write_file(FILE_A, data, 100);
    CHECK_EQ(rom_source_peek(FILE_A, peek, 16), 16);
    remove(FILE_A);
    CHECK_EQ(rom_source_peek("usb:NES/Zelda (USA).nes", peek, 16), 0);

    CHECK_EQ(fake_drive_writes(), 0);
    nspire_drive_stop();
    fake_drive_empty();
  }
  return unit_done();
}
