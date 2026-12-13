/* A USB flash drive made of memory, for the unit tests of the drive's code (tests/unit/drive_*_test.c,
 * rom_source_test.c). It stands where the owner's nspire-usbms stands (third_party/nspire-usbms/usbms.h: the same
 * calls, with a drive's states as usbms.c has them), under gpSP's nspire_drive.c and NesNspire's dev_drive.c,
 * which are the real files; and it has the few calls of the device layer that nspire_drive.c makes (the OS's
 * sleep, the clock, the message line). No image file, no file system: tests/drive.sh runs the real library on
 * FAT images.
 *
 * A test's sources: src/ndless/dev/nspire_drive.c src/ndless/dev/dev_drive.c tests/unit/fake_usbms.c, its flags:
 * -DNSPIRE_HOST -Isrc/ndless -Isrc/ndless/dev -Ithird_party/nspire-usbms. */
#ifndef FAKE_USBMS_H
#define FAKE_USBMS_H

#include <stddef.h>

/* The drive's files. A path is the drive's own ("/NES/Zelda.nes"); the folders above a file are made with it.
 * A folder's entries are read in the order they were made (a FAT folder has its own order, not the alphabet's). */
void fake_drive_empty(void);                                          /* no files, no folders but the top */
void fake_drive_file(const char *path, const void *data, size_t n);
void fake_drive_folder(const char *path);
/* A file that says it has size bytes and has none to copy (every byte reads as 0x5A). */
void fake_drive_big_file(const char *path, unsigned long long size);

/* The plug. In: the OS has attached the drive; nothing has opened it yet. */
void fake_drive_in(void);
void fake_drive_out(void);

/* How the drive misbehaves (all off after fake_drive_start). */
struct fake_drive_faults {
  long pull_after;      /* >= 0: the drive is pulled out by the read that would pass this many bytes read in all */
  long fail_at;         /* >= 0: a read that reaches this place of a file fails; the drive stays in */
  long ends_at;         /* >= 0: a file's bytes end here whatever its size says (a file cut short) */
  int no_open;          /* the drive can't be opened ("Can't read the USB drive") */
  int no_memory;        /* ... for lack of memory */
  int list_fails_at;    /* >= 0: a folder's read fails after this many entries */
  int list_pull_at;     /* >= 0: the drive is pulled out after this many entries of a folder */
  int doubtful;         /* the hub it is on may be dead (nspire_usbhub_doubtful) */
};
extern struct fake_drive_faults fake_faults;

/* The driver started as the program starts it (gpSP's nspire_drive_start), the faults off, the counts at 0. */
void fake_drive_start(void);

/* What was asked of the drive: every call that is a command to a real one (a drive opened, a file opened or
 * read, a folder opened or read). */
unsigned long fake_drive_asked(void);
/* The library's writing calls made (none, ever: NesNspire only reads a drive). */
unsigned long fake_drive_writes(void);
unsigned long fake_drive_read_bytes(void);
unsigned fake_drive_files_open(void);     /* handles not closed */
/* The message line (nspire_osd_message): how many, and the last. */
int fake_messages(void);
const char *fake_last_message(void);
unsigned long fake_os_sleeps(void);

#endif
