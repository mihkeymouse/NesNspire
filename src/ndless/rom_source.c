/* rom_source.h: a game's image from the file the list named. */
#include "rom_source.h"
#include "nes_devices.h"
#include "rom_zip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The most a game's image can be: the biggest cartridge the core takes (NES 2.0 under 4 MB of program, as much
 * again of pictures) and its header and trainer. */
#define ROM_IMAGE_MAX (8u * 1024 * 1024 + 1024)

/* What a game's image is called: the file's name ends in one of these and ".tns" ( .fds: a Disk System disk ). */
static const char *const game_ends[] = { ".nes", ".fds" };
#define GAME_ENDS (sizeof game_ends / sizeof game_ends[0])

/* ---- A file's bytes, wherever the file lies: the calculator's own file system, or the USB flash drive for a
 * path that starts with "usb:/" (nes_devices.h: the drive's stream is read only and unbuffered, each read a read
 * of the drive, short when the drive is pulled out). Everything below reads through these five. ---- */
typedef struct raw_file {
  FILE *fp;
} raw_file;

static raw_file *raw_open(const char *path) {
  FILE *fp = devices_drive_path(path) ? devices_drive_fopen(path) : fopen(path, "rb");
  if (!fp)
    return NULL;
  raw_file *f = (raw_file *)malloc(sizeof *f);
  if (!f) {
    fclose(fp);
    return NULL;
  }
  f->fp = fp;
  return f;
}

/* The file's length; < 0 if it cannot be told. The place read from is not kept. */
static long raw_size(raw_file *f) {
  long len = -1;
  if (fseek(f->fp, 0, SEEK_END) == 0)
    len = ftell(f->fp);
  if (fseek(f->fp, 0, SEEK_SET) != 0)
    return -1;
  return len;
}

__attribute__((unused)) static int raw_seek(raw_file *f, long at) {   /* 0: done */
  if (fseek(f->fp, at, SEEK_SET) != 0)
    return -1;
  /* (the drive's stream refuses a place past the file's end, and the calculator's C library does not pass that
   * on: its fseek says 0 and the place is the old one. The place asked back says it: tests/drive/arm_test.c) */
  return ftell(f->fp) == at ? 0 : -1;
}

static size_t raw_read(raw_file *f, void *buf, size_t n) {
  return fread(buf, 1, n, f->fp);
}

static void raw_close(raw_file *f) {
  fclose(f->fp);
  free(f);
}

/* The length of name without end, if it ends in it (whatever the case of its letters) and is longer; else 0. */
static size_t ends_with(const char *name, const char *end) {
  size_t len = strlen(name), n = strlen(end);
  return (len > n && strcasecmp(name + len - n, end) == 0) ? len - n : 0;
}

/* ---- A game in a zip file (rom_zip.h reads it, through raw_* like everything here) ---- */
static int is_game_name(const char *name) {
  for (size_t i = 0; i < GAME_ENDS; ++i)
    if (ends_with(name, game_ends[i]))
      return 1;
  return 0;
}

static size_t zip_read_at(void *from, uint32_t at, void *buf, size_t n) {
  raw_file *f = (raw_file *)from;
  return raw_seek(f, (long)at) == 0 ? raw_read(f, buf, n) : 0;
}

/* Is the file just opened a zip? Its first four bytes say, whatever its name: they are read into head (*head_n:
 * how many of them there were). 1: it is, and *zip is how rom_zip.c reads it. 0: it is not; it is read on from
 * after them. */
static int zip_in(raw_file *f, rom_zip_file *zip, uint8_t *head, size_t *head_n) {
  *head_n = raw_read(f, head, 4);
  if (*head_n != 4 || !rom_zip_is(head))
    return 0;
  long len = raw_size(f);
  zip->from = f;
  zip->size = (len < 0 || len > 0x7fffffffL) ? 0 : (uint32_t)len;   /* (nothing is found in a zip of no length) */
  zip->read = zip_read_at;
  zip->is_game = is_game_name;
  return 1;
}

size_t rom_source_title_len(const char *file_name) {
  size_t len = ends_with(file_name, ".tns");
  if (len == 0 || len >= 256)
    return 0;
  char name[256];
  memcpy(name, file_name, len);
  name[len] = '\0';
  for (size_t i = 0; i < GAME_ENDS; ++i) {
    size_t title = ends_with(name, game_ends[i]);
    if (title)
      return title;
  }
  return ends_with(name, ".zip");   /* a zip, as downloaded, with the game in it */
}

size_t rom_source_drive_title_len(const char *file_name) {
  size_t title = rom_source_title_len(file_name);
  if (title || strlen(file_name) >= 256)
    return title;
  for (size_t i = 0; i < GAME_ENDS && !title; ++i)
    title = ends_with(file_name, game_ends[i]);
  if (!title)
    title = ends_with(file_name, ".zip");   /* on a drive a zip has the name it was downloaded with */
  return title;
}

const char *rom_source_read(const char *path, uint8_t **image, size_t *size) {
  const char *error = NULL;
  *image = NULL;
  *size = 0;
  raw_file *f = raw_open(path);
  if (!f)
    return "The file cannot be opened";
  rom_zip_file zip;
  uint8_t head[4];
  size_t head_n;
  if (zip_in(f, &zip, head, &head_n)) {
    error = rom_zip_read(&zip, ROM_IMAGE_MAX, image, size);
    raw_close(f);
    return error;
  }
  /* a plain image: read from its start, as if its first bytes had not been looked at (were this to fail, the
     read below would come short and say so) */
  raw_seek(f, 0);
  long len = raw_size(f);
  if (len <= 0)
    error = "The file is empty or cannot be read";
  else if ((unsigned long)len > ROM_IMAGE_MAX)
    error = "The file is too big for a game";
  else if ((*image = (uint8_t *)malloc((size_t)len)) == NULL)
    error = "Not enough memory for the ROM";
  else if (raw_read(f, *image, (size_t)len) != (size_t)len)
    error = "The file cannot be read";
  else
    *size = (size_t)len;
  raw_close(f);
  if (error) {
    free(*image);
    *image = NULL;
  }
  return error;
}

size_t rom_source_peek(const char *path, uint8_t *buf, size_t n) {
  raw_file *f = raw_open(path);
  if (!f)
    return 0;
  rom_zip_file zip;
  uint8_t head[4];
  size_t head_n, got;
  if (zip_in(f, &zip, head, &head_n)) {
    got = rom_zip_peek(&zip, buf, n);
  } else {
    /* a plain image: the bytes that were looked at, then the ones after them */
    got = head_n < n ? head_n : n;
    memcpy(buf, head, got);
    if (got == 4)
      got += raw_read(f, buf + 4, n - 4);
  }
  raw_close(f);
  return got;
}
