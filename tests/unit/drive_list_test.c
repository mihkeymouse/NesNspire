// unit-sources: src/ndless/drive_list.c src/ndless/rom_source.c src/ndless/rom_zip.c src/ndless/dev/dev_drive.c
// unit-sources: src/ndless/dev/nspire_drive.c tests/unit/fake_usbms.c
// unit-flags: -DNSPIRE_HOST -Isrc/ndless -Isrc/ndless/dev -Ithird_party/nspire-usbms -lz
/* A folder of the USB flash drive as the list's rows (src/ndless/drive_list.h over nes_devices.h's
 * devices_drive_list, gpSP's nspire_drive.c and a drive made of memory: fake_usbms.h): which entries are rows,
 * their order, names long and outside ASCII, the bound, and every way a folder can fail to be read. */
#include "unit.h"
#include <stdlib.h>
#include <strings.h>
#include "drive_list.h"
#include "fake_usbms.h"
#include "nes_devices.h"
#include "nspire_drive.h"

/* A drive in and opened, as the list's look leaves it. */
static void opened(void) {
  fake_drive_in();
  nspire_drive_poll();
  devices_drive_look();
}

static const char *row_name(int i) {
  const drive_row *r = drive_list_row(i);
  return r ? r->name : "(none)";
}

struct seen { int n; char names[16][64]; int dirs[16]; };
static int note(const char *name, int is_dir, void *arg) {
  struct seen *s = (struct seen *)arg;
  if (s->n < 16) {
    snprintf(s->names[s->n], sizeof s->names[0], "%s", name);
    s->dirs[s->n] = is_dir;
  }
  ++s->n;
  return 1;
}
static int stop_at_two(const char *name, int is_dir, void *arg) {
  (void)name; (void)is_dir;
  return ++*(int *)arg < 2;
}

int main(void) {
  /* The drive: its entries in an order that is not the alphabet's, as a FAT folder's are. */
  fake_drive_empty();
  fake_drive_file("/zelda.NES", "z", 1);
  fake_drive_file("/notes.txt", "n", 1);
  fake_drive_folder("/Saves");
  fake_drive_file("/Mario.nes.tns", "m", 1);
  fake_drive_folder("/nes");
  fake_drive_file("/.hidden.nes", "h", 1);
  fake_drive_folder("/.Trash-1000");
  fake_drive_folder("/System Volume Information");
  fake_drive_file("/Contra (USA).nes", "c", 1);
  fake_drive_folder("/Apps");
  fake_drive_file("/Mario.nes.st1.tns", "s", 1);
  fake_drive_file("/Mario.nes.srm", "s", 1);
  fake_drive_file("/arkanoid.nes", "a", 1);
  fake_drive_file("/nes/Crème brûlée.nes", "c", 1);
  fake_drive_file("/nes/ゼルダの伝説.nes", "j", 1);
  fake_drive_file("/nes/A-M/Deep/Kirby.nes", "k", 1);
  fake_drive_folder("/Empty");
  fake_drive_start();

  /* ---- devices_drive_list: every entry but the hidden ones, in the drive's order, as the drive names them ---- */
  {
    struct seen s = { 0 };
    opened();
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
    CHECK_EQ(devices_drive_list("usb:/", note, &s), 0);
    CHECK_EQ(s.n, 11);
    CHECK_STR(s.names[0], "zelda.NES");
    CHECK_EQ(s.dirs[0], 0);
    CHECK_STR(s.names[1], "notes.txt");             /* (which files are games is the list's to say) */
    CHECK_STR(s.names[2], "Saves");
    CHECK_EQ(s.dirs[2], 1);
    CHECK_STR(s.names[5], "Contra (USA).nes");
    CHECK_STR(s.names[10], "Empty");
    for (int i = 0; i < 11; ++i) {
      CHECK(s.names[i][0] != '.');
      CHECK(strcmp(s.names[i], "System Volume Information") != 0);
    }
    /* a folder of a folder, with or without a slash at its end */
    memset(&s, 0, sizeof s);
    CHECK_EQ(devices_drive_list("usb:/nes/A-M", note, &s), 0);
    CHECK_EQ(s.n, 1);
    CHECK_STR(s.names[0], "Deep");
    memset(&s, 0, sizeof s);
    CHECK_EQ(devices_drive_list("usb:/nes/A-M/", note, &s), 0);
    CHECK_EQ(s.n, 1);
    /* the callback stops it */
    int calls = 0;
    CHECK_EQ(devices_drive_list("usb:/", stop_at_two, &calls), 0);
    CHECK_EQ(calls, 2);
    /* not a path on the drive, no callback, no such folder, a file */
    CHECK_EQ(devices_drive_list("/documents", note, &s), -1);
    CHECK_EQ(devices_drive_list("usb:/", NULL, &s), -1);
    CHECK_EQ(devices_drive_list("usb:/Nowhere", note, &s), -1);
    CHECK_EQ(devices_drive_list("usb:/notes.txt", note, &s), -1);
  }

  /* ---- drive_list_read: folders first, then games, each by name whatever the case; nothing else ---- */
  CHECK(drive_list_read("usb:/") == NULL);
  CHECK_EQ(drive_list_count(), 8);
  CHECK_EQ(drive_list_games(), 4);
  CHECK_STR(row_name(0), "Apps");
  CHECK_STR(row_name(1), "Empty");
  CHECK_STR(row_name(2), "nes");
  CHECK_STR(row_name(3), "Saves");
  CHECK_STR(row_name(4), "arkanoid.nes");
  CHECK_STR(row_name(5), "Contra (USA).nes");
  CHECK_STR(row_name(6), "Mario.nes.tns");
  CHECK_STR(row_name(7), "zelda.NES");
  for (int i = 0; i < 8; ++i)
    CHECK_EQ(drive_list_row(i)->is_dir, i < 4);
  CHECK(drive_list_row(-1) == NULL);
  CHECK(drive_list_row(8) == NULL);
  CHECK_EQ(drive_list_find("nes"), 2);
  CHECK_EQ(drive_list_find("zelda.NES"), 7);
  CHECK_EQ(drive_list_find("NES"), -1);                /* (a row's own name, as it is) */
  CHECK_EQ(drive_list_find("notes.txt"), -1);          /* not a game: not a row */
  CHECK_EQ(drive_list_find("Mario.nes.srm"), -1);
  CHECK_EQ(drive_list_find(".hidden.nes"), -1);

  /* names outside ASCII are kept as the drive has them, and sorted like any other */
  CHECK(drive_list_read("usb:/nes") == NULL);
  CHECK_EQ(drive_list_count(), 3);
  CHECK_EQ(drive_list_games(), 2);
  CHECK_STR(row_name(0), "A-M");
  CHECK_STR(row_name(1), "Crème brûlée.nes");
  CHECK_STR(row_name(2), "ゼルダの伝説.nes");
  {
    char path[256], shown[64];
    CHECK(drive_path_join(path, sizeof path, "usb:/nes", row_name(2)) == 1);
    CHECK_STR(path, "usb:/nes/ゼルダの伝説.nes");
    drive_row_shown(shown, sizeof shown, drive_list_row(2));
    CHECK_STR(shown, "??????");
  }

  /* an empty folder: read, no rows; one folder is held at a time */
  CHECK(drive_list_read("usb:/Empty") == NULL);
  CHECK_EQ(drive_list_count(), 0);
  CHECK_EQ(drive_list_games(), 0);
  CHECK(drive_list_row(0) == NULL);
  CHECK_EQ(drive_list_find("Apps"), -1);

  /* a folder that is not there, a path that is not the drive's: a line for the user, no rows */
  CHECK(drive_list_read("usb:/") == NULL);
  CHECK(drive_list_read("usb:/Nowhere") != NULL);
  CHECK_EQ(drive_list_count(), 0);
  CHECK(drive_list_read("/documents/ndless") != NULL);
  CHECK_EQ(drive_list_count(), 0);

  /* ---- names as long as a drive's can be (255 bytes), in ASCII and in letters of three bytes ---- */
  {
    char name[300], path[340], folder[300];
    fake_drive_empty();
    memset(name, 'L', 251);
    strcpy(name + 251, ".nes");
    snprintf(path, sizeof path, "/%s", name);
    fake_drive_file(path, "l", 1);
    name[0] = 'K';                                   /* a second one, before it */
    snprintf(path, sizeof path, "/%s", name);
    fake_drive_file(path, "k", 1);
    for (int i = 0; i < 84; ++i)
      memcpy(folder + i * 3, "ゼ", 3);               /* 252 bytes */
    folder[252] = '\0';
    snprintf(path, sizeof path, "/%s", folder);
    fake_drive_folder(path);
    fake_drive_start();
    opened();
    CHECK(drive_list_read("usb:/") == NULL);
    CHECK_EQ(drive_list_count(), 3);
    CHECK_STR(row_name(0), folder);
    CHECK_EQ(strlen(row_name(1)), 255);
    CHECK_EQ(row_name(1)[0], 'K');
    CHECK_EQ(row_name(2)[0], 'L');
    /* a path the frontend's 256 bytes cannot hold is refused whole, not cut */
    CHECK(drive_path_join(path, 256, "usb:/", row_name(2)) == 0);
    CHECK(drive_path_join(path, 261, "usb:/", row_name(2)) == 1);
    CHECK_EQ(strlen(path), 260);
  }

  /* ---- gpSP's bound: 4096 rows are held, a folder with more is refused rather than shown cut short ---- */
  {
    char path[64];
    fake_drive_empty();
    for (int i = 0; i < 4000; ++i) {
      snprintf(path, sizeof path, "/Many/game%04d.nes", 3999 - i);
      fake_drive_file(path, "g", 1);
    }
    for (int i = 0; i < 96; ++i) {
      snprintf(path, sizeof path, "/Many/dir%02d", i);
      fake_drive_folder(path);
    }
    for (int i = 0; i < 500; ++i) {                  /* files that are no games do not count */
      snprintf(path, sizeof path, "/Many/readme%03d.txt", i);
      fake_drive_file(path, "t", 1);
    }
    fake_drive_start();
    opened();
    CHECK(drive_list_read("usb:/Many") == NULL);
    CHECK_EQ(drive_list_count(), DRIVE_LIST_MAX);
    CHECK_EQ(drive_list_games(), 4000);
    CHECK_STR(row_name(0), "dir00");
    CHECK_STR(row_name(95), "dir95");
    CHECK_STR(row_name(96), "game0000.nes");
    CHECK_STR(row_name(4095), "game3999.nes");
    for (int i = 97; i < 4096; i += 97)
      CHECK(strcasecmp(row_name(i - 1), row_name(i)) < 0);
    fake_drive_file("/Many/one-more.nes", "x", 1);
    const char *why = drive_list_read("usb:/Many");
    CHECK(why != NULL && strstr(why, "too many") != NULL);
    CHECK_EQ(drive_list_count(), 0);
    CHECK_EQ(drive_list_games(), 0);
    /* the folder above is still read */
    CHECK(drive_list_read("usb:/") == NULL);
    CHECK_EQ(drive_list_count(), 1);
  }

  /* ---- a folder that cannot be read ---- */
  fake_drive_empty();
  fake_drive_file("/a.nes", "a", 1);
  fake_drive_file("/b.nes", "b", 1);
  fake_drive_file("/c.nes", "c", 1);
  /* no drive; a drive the OS attached that nothing has opened: not asked anything */
  fake_drive_start();
  {
    unsigned long before = fake_drive_asked();
    CHECK(drive_list_read("usb:/") != NULL);
    fake_drive_in();
    nspire_drive_poll();
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_OPENING);
    CHECK(drive_list_read("usb:/") != NULL);
    CHECK_EQ(drive_list_count(), 0);
    CHECK_EQ(fake_drive_asked(), before);
  }
  /* the folder's read fails after two entries (a bad sector): nothing is held, the drive stays opened */
  devices_drive_look();
  CHECK(drive_list_read("usb:/") == NULL);
  CHECK_EQ(drive_list_count(), 3);
  fake_faults.list_fails_at = 2;
  CHECK(drive_list_read("usb:/") != NULL);
  CHECK_EQ(drive_list_count(), 0);
  CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_READY);
  fake_faults.list_fails_at = -1;
  CHECK(drive_list_read("usb:/") == NULL);
  CHECK_EQ(drive_list_count(), 3);
  /* the drive pulled out after one entry: nothing is held; the next key read finds it gone */
  {
    unsigned epoch = devices_drive_epoch();
    fake_faults.list_pull_at = 1;
    CHECK(drive_list_read("usb:/") != NULL);
    CHECK_EQ(drive_list_count(), 0);
    nspire_drive_poll();
    CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_NONE);
    CHECK(devices_drive_epoch() != epoch);
    CHECK(drive_list_read("usb:/") != NULL);
    /* plugged in again: opened by the list's look, and read */
    fake_drive_in();
    nspire_drive_poll();
    CHECK(drive_list_read("usb:/") != NULL);         /* (not opened yet) */
    CHECK_EQ(devices_drive_look(), 1);
    CHECK(drive_list_read("usb:/") == NULL);
    CHECK_EQ(drive_list_count(), 3);
  }
  /* a drive on a hub whose devices may be dead: not asked anything */
  {
    unsigned long before = fake_drive_asked();
    fake_faults.doubtful = 1;
    CHECK(drive_list_read("usb:/") != NULL);
    CHECK_EQ(fake_drive_asked(), before);
    fake_faults.doubtful = 0;
    CHECK(drive_list_read("usb:/") == NULL);
  }
  /* the driver stopped (the program's exit): no rows, nothing asked */
  nspire_drive_stop();
  CHECK_EQ(devices_drive_state(), DEVICES_DRIVE_OFF);
  CHECK(drive_list_read("usb:/") != NULL);
  CHECK_EQ(drive_list_count(), 0);

  drive_list_free();
  CHECK_EQ(drive_list_count(), 0);
  CHECK_EQ(fake_drive_writes(), 0);
  fake_drive_empty();
  return unit_done();
}
