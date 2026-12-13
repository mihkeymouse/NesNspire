/* rom_source.h: a game's image from the file the list named. */
#include "rom_source.h"
#include "nes_devices.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The most a game's image can be: the biggest cartridge the core takes (NES 2.0 under 4 MB of program, as much
 * again of pictures) and its header and trainer. */
#define ROM_IMAGE_MAX (8u * 1024 * 1024 + 1024)

/* What a game's image is called: the file's name ends in one of these and ".tns". */
static const char *const game_ends[] = { ".nes" };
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
  return 0;
}

size_t rom_source_drive_title_len(const char *file_name) {
  size_t title = rom_source_title_len(file_name);
  if (title || strlen(file_name) >= 256)
    return title;
  for (size_t i = 0; i < GAME_ENDS && !title; ++i)
    title = ends_with(file_name, game_ends[i]);
  return title;
}

const char *rom_source_read(const char *path, uint8_t **image, size_t *size) {
  const char *error = NULL;
  *image = NULL;
  *size = 0;
  raw_file *f = raw_open(path);
  if (!f)
    return "The file cannot be opened";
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
  size_t got = raw_read(f, buf, n);
  raw_close(f);
  return got;
}
