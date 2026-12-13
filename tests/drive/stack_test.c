/* A game's way from the USB flash drive into memory, on the PC, with everything real below the frontend:
 * NesNspire's rom_source.c, drive_list.c and dev/dev_drive.c, gpSP's nspire_drive.c, the owner's nspire-usbms
 * (usbms.c, msc.c) and its FatFs, over the library's own pretend drive (third_party/nspire-usbms/tests/
 * fake_drive.c: an image file behind the USB mass storage commands). tests/drive.sh makes the images and runs
 * this on each.
 *
 *   stack_test IMAGE FILES     the checks: IMAGE holds the folder FILES; every folder is listed as the list
 *                              lists it and compared with the PC's folder, every game is read and compared
 *                              byte for byte; then the drive pulled out in a read and in a folder, plugged in
 *                              again, a game whose drive goes, read errors the library retries, the stop.
 *                              The drive is write-protected and nothing may be written to it.
 *   stack_test --fill IMAGE FILES   puts FILES on an empty image with the library's own writing calls (the
 *                              exFAT image: no tool here writes one without mounting it). */
#include <dirent.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "drive_list.h"
#include "nes_devices.h"
#include "nspire_drive.h"
#include "nspire_padlog.h"
#include "nspire_usbport.h"
#include "rom_source.h"
#include "tests/fake_drive.h"
#include "usbms.h"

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
static char last_message[128];
uint32_t nspire_ticks(void) { return ticks += 1000; }
int nspire_os_sleep(void) { return 1; }
void nspire_os_sleep_hold(int on) { (void)on; }
void host_os_irq_window(void) {}
void nspire_padlog_add(enum padlog_kind kind, int a, int b, int c, uint32_t w0, uint32_t w1, uint32_t w2) {
  (void)kind; (void)a; (void)b; (void)c; (void)w0; (void)w1; (void)w2;
}
void nspire_usbport_os_report(enum port_os what, unsigned cls, unsigned vid) { (void)cls; (void)vid; port = what; }
enum port_os nspire_usbport_os(void) { return port; }
void nspire_osd_message(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vsnprintf(last_message, sizeof last_message, format, args);
  va_end(args);
  ++messages;
}

static unsigned char *pc_file(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
  unsigned char *data;
  *n = 0;
  if (!f)
    return NULL;
  fseek(f, 0, SEEK_END);
  *n = (size_t)ftell(f);
  fseek(f, 0, SEEK_SET);
  data = (unsigned char *)malloc(*n ? *n : 1);
  if (fread(data, 1, *n, f) != *n) {
    free(data);
    data = NULL;
  }
  fclose(f);
  return data;
}

/* ---- --fill ---- */
static int fill(const char *pc, const char *on_drive) {
  DIR *d = opendir(pc);
  struct dirent *e;
  int bad = 0;
  if (!d)
    return 1;
  while ((e = readdir(d)) != NULL) {
    char from[1200], to[1200];
    struct stat st;
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
      continue;
    snprintf(from, sizeof from, "%s/%s", pc, e->d_name);
    snprintf(to, sizeof to, "%s/%s", on_drive, e->d_name);
    if (stat(from, &st) != 0)
      continue;
    if (S_ISDIR(st.st_mode)) {
      if (usbms_mkdir(to) != 0) {
        printf("fill: mkdir %s: %s\n", to, usbms_strerror(usbms_error()));
        bad = 1;
      }
      bad |= fill(from, to);
    } else {
      size_t n;
      unsigned char *data = pc_file(from, &n);
      int r = data ? usbms_put(to, data, (unsigned long)n) : -1;
      if (r != 0) {
        printf("fill: put %s: %s\n", to, usbms_strerror(r));
        bad = 1;
      }
      free(data);
    }
  }
  closedir(d);
  return bad;
}

/* ---- the PC's folder as the list would show it ---- */
struct want { char name[300]; int is_dir; };
static int is_zip(const char *name) {
  size_t n = strlen(name);
  if (n > 4 && !strcasecmp(name + n - 4, ".tns"))
    n -= 4;
  return n > 4 && !strncasecmp(name + n - 4, ".zip", 4);
}
static int is_game(const char *name) {
  size_t n = strlen(name);
  if (n > 4 && !strcasecmp(name + n - 4, ".tns"))
    n -= 4;
  return (n > 4 && !strncasecmp(name + n - 4, ".nes", 4)) || is_zip(name);
}
static int want_order(const void *a, const void *b) {
  const struct want *x = (const struct want *)a, *y = (const struct want *)b;
  if (x->is_dir != y->is_dir)
    return y->is_dir - x->is_dir;
  int o = strcasecmp(x->name, y->name);
  return o ? o : strcmp(x->name, y->name);
}
static int pc_rows(const char *pc, struct want *out, int max) {
  DIR *d = opendir(pc);
  struct dirent *e;
  int n = 0;
  if (!d)
    return -1;
  while ((e = readdir(d)) != NULL && n < max) {
    char path[1200];
    struct stat st;
    if (e->d_name[0] == '.' || !strcasecmp(e->d_name, "System Volume Information"))
      continue;
    snprintf(path, sizeof path, "%s/%s", pc, e->d_name);
    if (stat(path, &st) != 0 || (!S_ISDIR(st.st_mode) && !is_game(e->d_name)))
      continue;
    snprintf(out[n].name, sizeof out[n].name, "%s", e->d_name);
    out[n].is_dir = S_ISDIR(st.st_mode) != 0;
    ++n;
  }
  closedir(d);
  qsort(out, (size_t)n, sizeof *out, want_order);
  return n;
}

static unsigned long games_read, bytes_read, folders_read;
#define ROM_MAX (8u * 1024 * 1024 + 1024)

/* A folder of the drive against the PC's, and every folder under it. */
static void walk(const char *pc, const char *folder) {
  static struct want want[600];
  struct want *mine;
  int n = pc_rows(pc, want, 600), i;
  const char *why = drive_list_read(folder);

  ++folders_read;
  CHECK(why == NULL, "%s: %s", folder, why ? why : "");
  CHECK(n == drive_list_count(), "%s: %d rows, the PC's folder has %d", folder, drive_list_count(), n);
  if (why || n != drive_list_count())
    return;
  for (i = 0; i < n; ++i) {
    const drive_row *row = drive_list_row(i);
    CHECK(!strcmp(row->name, want[i].name) && row->is_dir == want[i].is_dir, "%s: row %d is \"%s\"%s, the PC's is \"%s\"",
          folder, i, row->name, row->is_dir ? "/" : "", want[i].name);
  }
  /* (the rows are the list's own, and one folder is held at a time: a copy to walk by) */
  mine = (struct want *)malloc((size_t)(n ? n : 1) * sizeof *mine);
  memcpy(mine, want, (size_t)n * sizeof *mine);
  for (i = 0; i < n; ++i) {
    char on_pc[1200], on_drive[256];
    snprintf(on_pc, sizeof on_pc, "%s/%s", pc, mine[i].name);
    if (!drive_path_join(on_drive, sizeof on_drive, folder, mine[i].name)) {
      CHECK(strlen(folder) + strlen(mine[i].name) + 1 >= 255, "%s + %s: refused though it fits", folder, mine[i].name);
      continue;
    }
    if (mine[i].is_dir) {
      walk(on_pc, on_drive);
      continue;
    }
    size_t n_pc, size = 0;
    unsigned char *data, peek[16];
    /* a zip is read as the game inside it, whose own bytes the PC's folder has beside the zip (tests/drive.sh) */
    if (is_zip(mine[i].name))
      strncat(on_pc, ".content", sizeof on_pc - strlen(on_pc) - 1);
    data = pc_file(on_pc, &n_pc);
    uint8_t *image = NULL;
    const char *error = rom_source_read(on_drive, &image, &size);
    if (n_pc > ROM_MAX || n_pc == 0) {
      CHECK(error != NULL && image == NULL, "%s: %lu bytes, and read", on_drive, (unsigned long)n_pc);
    } else {
      CHECK(error == NULL, "%s: %s", on_drive, error ? error : "");
      CHECK(!error && size == n_pc && !memcmp(image, data, n_pc), "%s: not the PC's bytes (%lu of %lu)", on_drive,
            (unsigned long)size, (unsigned long)n_pc);
      size_t got = rom_source_peek(on_drive, peek, 16);
      CHECK(got == (n_pc < 16 ? n_pc : 16) && !memcmp(peek, data, got), "%s: its first bytes", on_drive);
      ++games_read;
      bytes_read += size;
    }
    free(image);
    free(data);
  }
  free(mine);
}

static void open_drive(const char *image) {
  CHECK(fake_plug(image) == 0, "plug");
  nspire_drive_poll();
  CHECK(devices_drive_state() == DEVICES_DRIVE_OPENING, "plugged in: attached, not opened (%d)", devices_drive_state());
  devices_drive_look();
  CHECK(devices_drive_state() == DEVICES_DRIVE_READY, "the list's look opens it (%d): %s", devices_drive_state(),
        nspire_drive_summary());
}

int main(int argc, char **argv) {
  if (argc == 4 && !strcmp(argv[1], "--fill")) {
    if (usbms_start() != 0 || fake_plug(argv[2]) != 0 || usbms_poll() != USBMS_READY) {
      printf("fill: %s: %s\n", argv[2], usbms_status());
      return 1;
    }
    int bad = fill(argv[3], "");
    usbms_stop();
    return bad;
  }
  if (argc != 3) {
    printf("usage: stack_test IMAGE FILES | stack_test --fill IMAGE FILES\n");
    return 2;
  }
  const char *image = argv[1], *files = argv[2];
  char big[1200], big_pc[1200];
  uint8_t *rom = NULL;
  size_t size = 0;

  setenv("GPSP_USB_IMAGE", image, 1);   /* (nspire_drive.c on the PC: the driver is wanted, this image plugged in) */
  fake.write_protect = 1;
  nspire_drive_start();
  CHECK(devices_drive_state() == DEVICES_DRIVE_NONE, "started: nothing looked yet");
  nspire_drive_poll();
  CHECK(devices_drive_state() == DEVICES_DRIVE_OPENING, "the image plugged in at the start: attached");
  {
    uint32_t before = fake_commands();
    for (int i = 0; i < 50; ++i) {
      nspire_drive_poll();
      nspire_drive_frame();
    }
    CHECK(fake_commands() == before && devices_drive_state() == DEVICES_DRIVE_OPENING,
          "key reads and frames send the drive nothing (%u commands)", (unsigned)(fake_commands() - before));
    CHECK(drive_list_read("usb:/") != NULL && fake_commands() == before, "not opened: not listed, not asked");
  }
  CHECK(devices_drive_look() == 1 && devices_drive_state() == DEVICES_DRIVE_READY, "the list's look opens it: %s",
        nspire_drive_summary());
  CHECK(!strncmp(nspire_drive_summary(), "USB drive: ", 11) && strstr(nspire_drive_summary(), "FAT"), "its line: %s",
        nspire_drive_summary());
  printf("  %s\n", nspire_drive_summary());
  {
    uint32_t before = fake_commands();
    for (int i = 0; i < 50; ++i)
      devices_drive_look();
    CHECK(fake_commands() == before, "an opened drive gets no command from the list's passes");
  }

  /* every folder and every game */
  walk(files, "usb:/");
  CHECK(folders_read >= 8 && games_read >= 300, "%lu folders, %lu games", folders_read, games_read);
  CHECK(drive_list_read("usb:/Nowhere") != NULL, "a folder that is not there");
  CHECK(rom_source_read("usb:/NES/Nothing.nes", &rom, &size) != NULL && rom == NULL, "a game that is not there");
  CHECK(devices_drive_state() == DEVICES_DRIVE_READY, "still opened");

  /* the biggest game: the drive pulled out two commands into its read */
  snprintf(big, sizeof big, "usb:/Big/biggest.nes");
  snprintf(big_pc, sizeof big_pc, "%s/Big/biggest.nes", files);
  {
    unsigned epoch = devices_drive_epoch();
    devices_drive_game_begin(big);
    fake.gone_after = fake_commands() + 2;
    const char *error = rom_source_read(big, &rom, &size);
    devices_drive_game_end(0);
    fake.gone_after = 0;
    CHECK(error != NULL && rom == NULL && size == 0, "pulled out in the read: no image");
    nspire_drive_poll();
    CHECK(devices_drive_state() == DEVICES_DRIVE_NONE && devices_drive_epoch() != epoch, "the next key read finds it gone");
    CHECK(devices_drive_load_error() != NULL, "the layer has the reason for the user");
    CHECK(rom_source_read(big, &rom, &size) != NULL && rom == NULL, "gone: not read");
    CHECK(drive_list_read("usb:/") != NULL && drive_list_count() == 0, "gone: not listed");
    nspire_drive_frame();
    CHECK(messages == 0, "a game that never loaded: nothing said in a frame");
  }
  /* plugged in again: a game picked without the list's look opens the drive itself */
  {
    size_t n_pc;
    unsigned char *data = pc_file(big_pc, &n_pc);
    CHECK(fake_plug(image) == 0, "plug");
    devices_drive_game_begin(big);
    const char *error = rom_source_read(big, &rom, &size);
    devices_drive_game_end(error == NULL);
    CHECK(error == NULL && size == n_pc && data && !memcmp(rom, data, n_pc), "plugged in again: the game reads (%s)",
          error ? error : "ok");
    CHECK(devices_drive_state() == DEVICES_DRIVE_READY, "opened by the read");
    free(rom);
    rom = NULL;
    /* the game runs: its frames send the drive nothing; its drive goes: said once */
    uint32_t before = fake_commands();
    for (int i = 0; i < 100; ++i) {
      nspire_drive_poll();
      nspire_drive_frame();
    }
    CHECK(fake_commands() == before && messages == 0, "a game's frames send the drive nothing");
    fake_unplug();
    for (int i = 0; i < 100; ++i) {
      nspire_drive_poll();
      nspire_drive_frame();
    }
    CHECK(messages == 1 && !strcmp(last_message, "USB drive removed; game is in memory"), "its drive pulled out: said once (%d, \"%s\")",
          messages, last_message);
    CHECK(devices_drive_state() == DEVICES_DRIVE_NONE, "gone");
    free(data);
  }
  /* pulled out while a folder is read */
  open_drive(image);
  fake.gone_after = fake_commands() + 1;
  CHECK(drive_list_read("usb:/Many") != NULL && drive_list_count() == 0, "pulled out in a folder's read: no rows");
  fake.gone_after = 0;
  nspire_drive_poll();
  CHECK(devices_drive_state() == DEVICES_DRIVE_NONE, "gone");
  /* a drive that is slow to be ready and reports a change of medium first, and whose reads fail now and then:
   * the library waits and retries, and the game is the same bytes */
  {
    size_t n_pc;
    unsigned char *data = pc_file(big_pc, &n_pc);
    fake.unit_attention = 1;
    fake.not_ready = 3;
    fake.medium_error_every = 7;
    open_drive(image);
    const char *error = rom_source_read(big, &rom, &size);
    CHECK(error == NULL && size == n_pc && data && !memcmp(rom, data, n_pc), "read errors retried: the game reads (%s)",
          error ? error : "ok");
    free(rom);
    rom = NULL;
    free(data);
    fake.unit_attention = 0;
    fake.not_ready = 0;
    fake.medium_error_every = 0;
  }
  /* the exit's stop with the drive in */
  CHECK(nspire_drive_stop_quiet() == -2, "a drive in: not the quick stop");
  CHECK(nspire_drive_stop_within(1000) == 0 && devices_drive_state() == DEVICES_DRIVE_OFF, "stopped");
  CHECK(rom_source_read(big, &rom, &size) != NULL && rom == NULL, "stopped: not read");
  CHECK(fake.writes == 0 && fake.blocks_written == 0 && fake.syncs == 0, "nothing written to the drive (%u writes, %u blocks)",
        (unsigned)fake.writes, (unsigned)fake.blocks_written);
  drive_list_free();

  printf("drive stack: %s: %d checks, %d failed (%lu folders listed, %lu games read, %lu bytes)\n", image, checks, failures,
         folders_read, games_read, bytes_read);
  return failures ? 1 : 0;
}
