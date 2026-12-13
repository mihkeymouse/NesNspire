// unit-sources: src/ndless/dev/dev_drive.c src/ndless/dev/nspire_drive.c tests/unit/fake_usbms.c src/ndless/rom_zip.c
// unit-flags: -Isrc/ndless -DNSPIRE_HOST -Isrc/ndless/dev -Ithird_party/nspire-usbms -lz
/* rom_source.c's five raw_* functions, through which everything there reads a file, on a file of the USB flash
 * drive (a drive made of memory: fake_usbms.h) and, side by side, on the same bytes as a file of the PC's: open,
 * size, seek, read in the patterns a reader of a packed file makes (the end first, then places in the middle),
 * and the drive pulled out, a file cut short and a read error between them. rom_source.c is included to reach
 * them: they are static. */
#include "unit.h"
#include <stdlib.h>
#include "../../src/ndless/rom_source.c"
#include "fake_usbms.h"
#include "nspire_drive.h"

#define FILE_B "build/unit/drive-raw-b.bin"
#define SIZE 200000

static unsigned char data[SIZE];

/* The same calls on the drive's file and the PC's: the same answers. */
static void same_read(raw_file *a, raw_file *b, long at, size_t n) {
  static unsigned char x[SIZE + 16], y[SIZE + 16];
  CHECK_EQ(raw_seek(a, at), 0);
  CHECK_EQ(raw_seek(b, at), 0);
  size_t got_a = raw_read(a, x, n), got_b = raw_read(b, y, n);
  CHECK_EQ(got_a, got_b);
  CHECK(got_a <= n && memcmp(x, y, got_a) == 0);
  if (at <= SIZE)
    CHECK(memcmp(x, data + at, got_a) == 0);
}

int main(void) {
  for (int i = 0; i < SIZE; ++i)
    data[i] = (unsigned char)(i * 31 + (i >> 7));
  {
    FILE *f = fopen(FILE_B, "wb");
    fwrite(data, 1, SIZE, f);
    fclose(f);
  }
  fake_drive_empty();
  fake_drive_file("/Packed/games.bin", data, SIZE);
  fake_drive_file("/one.bin", data, 1);
  fake_drive_start();

  /* no drive: nothing opens */
  CHECK(raw_open("usb:/Packed/games.bin") == NULL);
  fake_drive_in();

  raw_file *a = raw_open("usb:/Packed/games.bin");   /* (the open opens the drive) */
  raw_file *b = raw_open(FILE_B);
  CHECK(a != NULL && b != NULL);
  if (a && b) {
    CHECK_EQ(fake_drive_files_open(), 1);
    CHECK_EQ(raw_size(a), SIZE);
    CHECK_EQ(raw_size(b), SIZE);
    /* after the size the place is the start */
    same_read(a, b, 0, 16);
    /* the end first, as a packed file's reader looks for its list */
    same_read(a, b, SIZE - 22, 22);
    same_read(a, b, SIZE - 65536, 65536);
    /* places in the middle, back and forth, small and big */
    same_read(a, b, 100000, 30);
    same_read(a, b, 46, 4096);
    same_read(a, b, 199999, 1);
    same_read(a, b, 12345, 150000);
    same_read(a, b, 0, SIZE);
    /* a read over the end gets what there is; at the end, nothing */
    same_read(a, b, SIZE - 10, 100);
    same_read(a, b, SIZE, 100);
    /* one read after the other goes on where the last stopped */
    {
      unsigned char x[300];
      CHECK_EQ(raw_seek(a, 500), 0);
      CHECK_EQ(raw_read(a, x, 100), 100);
      CHECK_EQ(raw_read(a, x + 100, 200), 200);
      CHECK(memcmp(x, data + 500, 300) == 0);
    }
    /* the size asked again in the middle: the same, and the place is the start again */
    CHECK_EQ(raw_size(a), SIZE);
    {
      unsigned char x[4];
      CHECK_EQ(raw_read(a, x, 4), 4);
      CHECK(memcmp(x, data, 4) == 0);
    }
    /* the end itself is a place; one past it is refused on the drive (a file of the calculator's takes it
     * and reads nothing). On the calculator the C library's fseek does not pass the stream's refusal on, and
     * raw_seek finds it by asking the place back: tests/drive/arm_test.c runs that under qemu. */
    CHECK_EQ(raw_seek(a, SIZE), 0);
    CHECK(raw_seek(a, SIZE + 1) != 0);
    CHECK(raw_seek(a, SIZE + 100000) != 0);
    CHECK(raw_seek(a, -1) != 0);
    CHECK_EQ(raw_seek(b, SIZE + 1), 0);
    same_read(a, b, 777, 10);                        /* ... and the file reads on after the refusal */

    /* a read that fails on the drive, the drive still in: short; the next place reads */
    {
      unsigned char x[1000];
      fake_faults.fail_at = 50000;
      CHECK_EQ(raw_seek(a, 49990), 0);
      CHECK(raw_read(a, x, 1000) < 1000);
      fake_faults.fail_at = -1;
      same_read(a, b, 49990, 1000);
    }
    /* a file cut short on the drive: the size is the folder's, the bytes end early */
    {
      unsigned char x[1000];
      fake_faults.ends_at = 150000;
      CHECK_EQ(raw_size(a), SIZE);
      CHECK_EQ(raw_seek(a, 149990), 0);
      CHECK_EQ(raw_read(a, x, 1000), 10);
      CHECK(memcmp(x, data + 149990, 10) == 0);
      CHECK_EQ(raw_seek(a, 180000), 0);
      CHECK_EQ(raw_read(a, x, 1000), 0);
      fake_faults.ends_at = -1;
      same_read(a, b, 180000, 1000);
    }

    /* the drive pulled out between two reads, and in the middle of one */
    {
      static unsigned char x[SIZE];
      CHECK_EQ(raw_seek(a, 1000), 0);
      CHECK_EQ(raw_read(a, x, 1000), 1000);
      fake_drive_out();
      CHECK_EQ(raw_read(a, x, 1000), 0);
      CHECK_EQ(raw_read(a, x, 1), 0);                /* and it stays so */
      CHECK(raw_size(a) <= SIZE);                    /* (asking never crashes; the reads are what fail) */
      raw_close(a);
      CHECK_EQ(fake_drive_files_open(), 0);
      CHECK(raw_open("usb:/Packed/games.bin") == NULL);

      fake_drive_in();
      a = raw_open("usb:/Packed/games.bin");
      CHECK(a != NULL);
      if (a) {
        fake_faults.pull_after = (long)fake_drive_read_bytes() + 70000;
        CHECK_EQ(raw_seek(a, 0), 0);
        size_t got = raw_read(a, x, SIZE);
        CHECK(got < SIZE);
        CHECK(memcmp(x, data, got) == 0);            /* what did come is the file's */
        CHECK_EQ(raw_read(a, x, 16), 0);
        raw_close(a);
      }
      a = NULL;
    }
    if (a)
      raw_close(a);
    raw_close(b);
  }

  /* plugged in again: a new open reads; a file of one byte; a folder and a missing file do not open */
  fake_drive_in();
  a = raw_open("usb:/one.bin");
  CHECK(a != NULL);
  if (a) {
    unsigned char x[4];
    CHECK_EQ(raw_size(a), 1);
    CHECK_EQ(raw_read(a, x, 4), 1);
    CHECK_EQ(x[0], data[0]);
    raw_close(a);
  }
  CHECK(raw_open("usb:/Packed") == NULL);
  CHECK(raw_open("usb:/Packed/none.bin") == NULL);
  CHECK(raw_open("usb:/") == NULL);
  CHECK_EQ(fake_drive_files_open(), 0);
  CHECK_EQ(fake_drive_writes(), 0);

  remove(FILE_B);
  nspire_drive_stop();
  fake_drive_empty();
  return unit_done();
}
