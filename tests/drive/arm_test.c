/* The drive's code as the calculator gets it, on the calculator's CPU and C library: gpSP's nspire_drive.c is a
 * newlib fopencookie stream there, and rom_source.c asks it for a file's size with fseek and ftell and for its
 * bytes with fread. This program is linked from the calculator build's own objects (the top Makefile's
 * drive_list.o, dev/nspire_drive.o, dev_drive.o, drive_usbms.o, drive_msc.o, drive_fs.o, drive_unicode.o: what
 * goes into NesNspire.tns), with the library's pretend drive over an image where the calculator has the
 * library's OS layer, and the few calls of the device layer below; run under qemu's ARM926 (tests/drive.sh).
 * rom_source.c is included as a source, to reach its raw_* functions: the calculator's C library lets a seek the
 * stream refused pass for done, and raw_seek is where that is caught. newlib there has no folders to walk, so
 * the games to compare are named in a list.
 *
 *   arm_test IMAGE LIST     LIST: a line "path on the drive<TAB>the PC's file" for every game to read */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "drive_list.h"
#include "nes_devices.h"
#include "nspire_drive.h"
#include "nspire_padlog.h"
#include "nspire_usbport.h"
#include "../../src/ndless/rom_source.c"
#include "tests/fake_drive.h"

static int checks, failures;
#define CHECK(c, ...)                              \
  do {                                             \
    checks++;                                      \
    if (!(c)) {                                    \
      failures++;                                  \
      printf("FAIL %s:%d: ", __FILE__, __LINE__);  \
      printf(__VA_ARGS__);                         \
      printf("\n");                                \
    }                                              \
  } while (0)

/* ---- the device layer's calls nspire_drive.c makes ---- */
unsigned nspire_os_wanted;
uint32_t nspire_rom_load_need_mb;
static uint32_t ticks;
static enum port_os port;
static int messages;
uint32_t nspire_ticks(void) { return ticks += 1000; }
int nspire_os_sleep(void) { return 1; }
void nspire_os_sleep_hold(int on) { (void)on; }
void nspire_padlog_add(enum padlog_kind kind, int a, int b, int c, uint32_t w0, uint32_t w1, uint32_t w2) {
  (void)kind; (void)a; (void)b; (void)c; (void)w0; (void)w1; (void)w2;
}
void nspire_usbport_os_report(enum port_os what, unsigned cls, unsigned vid) { (void)cls; (void)vid; port = what; }
enum port_os nspire_usbport_os(void) { return port; }
void nspire_osd_message(const char *format, ...) { (void)format; ++messages; }

static unsigned char *pc_file(const char *path, long *n) {
  FILE *f = fopen(path, "rb");
  unsigned char *data;
  *n = -1;
  if (!f)
    return NULL;
  fseek(f, 0, SEEK_END);
  *n = ftell(f);
  fseek(f, 0, SEEK_SET);
  data = (unsigned char *)malloc(*n > 0 ? (size_t)*n : 1);
  if (data && fread(data, 1, (size_t)*n, f) != (size_t)*n) {
    free(data);
    data = NULL;
  }
  fclose(f);
  return data;
}

int main(int argc, char **argv) {
  if (argc != 3) {
    printf("usage: arm_test IMAGE LIST\n");
    return 2;
  }
  FILE *list = fopen(argv[2], "r");
  char line[1200], last_drive[600] = "", last_pc[600] = "";
  unsigned long games = 0, bytes = 0;

  fake.write_protect = 1;
  nspire_drive_start();
  CHECK(devices_drive_state() == DEVICES_DRIVE_NONE, "started (%d)", devices_drive_state());
  CHECK(fake_plug(argv[1]) == 0, "plug");
  nspire_drive_poll();
  CHECK(devices_drive_state() == DEVICES_DRIVE_OPENING, "attached (%d)", devices_drive_state());
  devices_drive_look();
  CHECK(devices_drive_state() == DEVICES_DRIVE_READY, "opened: %s", nspire_drive_summary());
  printf("  %s\n", nspire_drive_summary());

  /* every game of the list: the whole image and its first bytes, against the PC's file */
  CHECK(list != NULL, "the list");
  while (list && fgets(line, sizeof line, list)) {
    char *tab = strchr(line, '\t');
    long n_pc;
    size_t size = 0;
    uint8_t *image = NULL, peek[16];
    if (!tab)
      continue;
    *tab++ = '\0';
    tab[strcspn(tab, "\r\n")] = '\0';
    unsigned char *data = pc_file(tab, &n_pc);
    CHECK(data != NULL && n_pc > 0, "%s: the PC's file", tab);
    const char *error = rom_source_read(line, &image, &size);
    CHECK(error == NULL, "%s: %s", line, error ? error : "");
    CHECK(!error && data && (long)size == n_pc && !memcmp(image, data, size), "%s: not the PC's bytes (%lu of %ld)", line,
          (unsigned long)size, n_pc);
    CHECK(rom_source_peek(line, peek, 16) == 16 && data && !memcmp(peek, data, 16), "%s: its first bytes", line);
    if (!error) {
      ++games;
      bytes += size;
      snprintf(last_drive, sizeof last_drive, "%s", line);
      snprintf(last_pc, sizeof last_pc, "%s", tab);
    }
    free(image);
    free(data);
  }
  if (list)
    fclose(list);
  CHECK(games >= 5, "%lu games", games);

  /* the stream itself: its end, a place in the middle, the places it refuses */
  if (last_drive[0]) {
    long n_pc;
    unsigned char *data = pc_file(last_pc, &n_pc), buf[64];
    FILE *f = devices_drive_fopen(last_drive);
    CHECK(f != NULL && data != NULL, "%s opens", last_drive);
    if (f && data) {
      CHECK(fseek(f, 0, SEEK_END) == 0 && ftell(f) == n_pc, "its size by fseek and ftell: %ld of %ld", ftell(f), n_pc);
      CHECK(fseek(f, n_pc / 2, SEEK_SET) == 0 && ftell(f) == n_pc / 2, "a place in the middle");
      CHECK(fread(buf, 1, 64, f) == 64 && !memcmp(buf, data + n_pc / 2, 64), "its bytes there");
      CHECK(ftell(f) == n_pc / 2 + 64, "the place after a read: %ld", ftell(f));
      CHECK(fseek(f, -16, SEEK_END) == 0 && fread(buf, 1, 64, f) == 16 && !memcmp(buf, data + n_pc - 16, 16), "its last bytes");
      CHECK(fseek(f, -32, SEEK_CUR) == 0 && fread(buf, 1, 8, f) == 8 && !memcmp(buf, data + n_pc - 32, 8), "back from where it is");
      /* a place past the end: the stream refuses it and stays where it was. This C library's fseek says 0
       * all the same (the PC's says -1): what tells is the place asked back */
      CHECK(fseek(f, 100, SEEK_SET) == 0, "a place");
      int said = fseek(f, n_pc + 1, SEEK_SET);
      CHECK(ftell(f) == 100, "past the end: refused, the place kept (fseek said %d, the place is %ld)", said, ftell(f));
      CHECK(fread(buf, 1, 8, f) == 8 && !memcmp(buf, data + 100, 8), "and read from");
      CHECK(fseek(f, -1, SEEK_SET) != 0, "before the start: refused");
      fclose(f);
    }
    /* rom_source.c's own five calls on the same file */
    raw_file *r = raw_open(last_drive);
    CHECK(r != NULL && data != NULL, "raw_open");
    if (r && data) {
      CHECK(raw_size(r) == n_pc, "raw_size: %ld of %ld", raw_size(r), n_pc);
      CHECK(raw_read(r, buf, 16) == 16 && !memcmp(buf, data, 16), "after the size the place is the start");
      CHECK(raw_seek(r, n_pc - 22) == 0 && raw_read(r, buf, 64) == 22 && !memcmp(buf, data + n_pc - 22, 22), "the end first");
      CHECK(raw_seek(r, n_pc / 3) == 0 && raw_read(r, buf, 64) == 64 && !memcmp(buf, data + n_pc / 3, 64), "a place in the middle");
      CHECK(raw_seek(r, n_pc) == 0 && raw_read(r, buf, 64) == 0, "the end itself is a place, with nothing to read");
      CHECK(raw_seek(r, n_pc + 1) != 0, "raw_seek past the end: refused");
      CHECK(raw_seek(r, n_pc + 100000) != 0, "raw_seek far past the end: refused");
      CHECK(raw_seek(r, -1) != 0, "raw_seek before the start: refused");
      CHECK(raw_seek(r, 40) == 0 && raw_read(r, buf, 8) == 8 && !memcmp(buf, data + 40, 8), "and the file reads on");
      raw_close(r);
    }
    free(data);
  }

  /* folders: the list's rows */
  CHECK(drive_list_read("usb:/Many") == NULL && drive_list_count() == 300 && drive_list_games() == 300, "usb:/Many: %d rows",
        drive_list_count());
  if (drive_list_count() == 300)
    CHECK(!strcmp(drive_list_row(0)->name, "game000.nes") && !strcmp(drive_list_row(299)->name, "game299.nes"), "sorted: %s .. %s",
          drive_list_row(0)->name, drive_list_row(299)->name);
  CHECK(drive_list_read("usb:/") == NULL && drive_list_count() == 5 && drive_list_games() == 1, "the top: %d rows, %d games",
        drive_list_count(), drive_list_games());
  if (drive_list_count() == 5)
    CHECK(!strcmp(drive_list_row(0)->name, "Big") && drive_list_row(3)->is_dir && !strcmp(drive_list_row(4)->name, "top.nes"),
          "folders first: %s .. %s", drive_list_row(0)->name, drive_list_row(4)->name);
  /* (a folder, seven games as files and one in a zip) */
  CHECK(drive_list_read("usb:/NES") == NULL && drive_list_count() == 9, "usb:/NES: %d rows", drive_list_count());
  CHECK(drive_list_find("Cr\xC3\xA8me br\xC3\xBBl\xC3\xA9" "e.nes") >= 0, "a name outside ASCII, as the drive has it");
  CHECK(drive_list_read("usb:/Nowhere") != NULL, "a folder that is not there");

  /* the drive pulled out two commands into a read; the next key read finds it gone; plugged in again */
  if (last_drive[0]) {
    uint8_t *image = NULL;
    size_t size = 0;
    devices_drive_game_begin(last_drive);
    fake.gone_after = fake_commands() + 2;
    CHECK(rom_source_read(last_drive, &image, &size) != NULL && image == NULL, "pulled out in the read: no image");
    devices_drive_game_end(0);
    fake.gone_after = 0;
    nspire_drive_poll();
    CHECK(devices_drive_state() == DEVICES_DRIVE_NONE, "gone (%d)", devices_drive_state());
    CHECK(devices_drive_load_error() != NULL, "the reason for the user");
    CHECK(fake_plug(argv[1]) == 0, "plug");
    devices_drive_game_begin(last_drive);
    const char *error = rom_source_read(last_drive, &image, &size);
    devices_drive_game_end(error == NULL);
    CHECK(error == NULL && devices_drive_state() == DEVICES_DRIVE_READY, "plugged in again: read (%s)", error ? error : "ok");
    free(image);
    fake_unplug();
    nspire_drive_poll();
    nspire_drive_frame();
    nspire_drive_frame();
    CHECK(messages == 1, "its drive pulled out with the game in memory: said once (%d)", messages);
  }
  CHECK(nspire_drive_stop_within(1000) == 0 && devices_drive_state() == DEVICES_DRIVE_OFF, "stopped");
  CHECK(fake.writes == 0 && fake.blocks_written == 0, "nothing written");
  drive_list_free();

  printf("drive stack on ARM926: %s: %d checks, %d failed (%lu games read, %lu bytes)\n", argv[1], checks, failures, games, bytes);
  return failures ? 1 : 0;
}
