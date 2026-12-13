/* drive_list.h: the USB flash drive's folder as the list's rows, the paths on the drive, and where a game's own
 * files lie. */
#include "drive_list.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "nes_devices.h"
#include "rom_source.h"

/* ---- A folder's rows ---- */

static drive_row *rows;
static int count, games;

enum { READ_OK, READ_TOO_MANY, READ_NO_MEMORY };

void drive_list_free(void) {
  for (int i = 0; i < count; ++i)
    free((char *)rows[i].name);
  free(rows);
  rows = NULL;
  count = games = 0;
}

/* devices_drive_list's callback: a folder, or a file that is a game (rom_source.h), kept. */
static int keep(const char *name, int is_dir, void *arg) {
  int *result = (int *)arg;
  if (!is_dir && rom_source_drive_title_len(name) == 0)
    return 1;
  if (count >= DRIVE_LIST_MAX) {
    *result = READ_TOO_MANY;
    return 0;
  }
  if ((count & 63) == 0) {
    drive_row *more = (drive_row *)realloc(rows, (size_t)(count + 64) * sizeof *rows);
    if (!more) {
      *result = READ_NO_MEMORY;
      return 0;
    }
    rows = more;
  }
  char *copy = strdup(name);
  if (!copy) {
    *result = READ_NO_MEMORY;
    return 0;
  }
  rows[count].name = copy;
  rows[count].is_dir = is_dir != 0;
  ++count;
  if (!is_dir)
    ++games;
  return 1;
}

/* Folders before games; each kind by name, the case of the letters not counting (two names that differ only by
 * it: the capital first, so the order is one order). */
static int by_kind_and_name(const void *a, const void *b) {
  const drive_row *x = (const drive_row *)a, *y = (const drive_row *)b;
  if (x->is_dir != y->is_dir)
    return y->is_dir - x->is_dir;
  int order = strcasecmp(x->name, y->name);
  return order ? order : strcmp(x->name, y->name);
}

const char *drive_list_read(const char *folder) {
  int result = READ_OK;
  drive_list_free();
  if (devices_drive_list(folder, keep, &result) != 0) {
    drive_list_free();
    return "This folder of the USB drive can't be read";
  }
  if (result != READ_OK) {
    drive_list_free();
    return result == READ_TOO_MANY ? "This folder has too many folders and games (more than 4096)" :
                                     "Not enough memory to list this folder";
  }
  if (count)
    qsort(rows, (size_t)count, sizeof *rows, by_kind_and_name);
  return NULL;
}

int drive_list_count(void) { return count; }
int drive_list_games(void) { return games; }

const drive_row *drive_list_row(int index) {
  return index >= 0 && index < count ? &rows[index] : NULL;
}

int drive_list_find(const char *name) {
  for (int i = 0; i < count; ++i)
    if (strcmp(rows[i].name, name) == 0)
      return i;
  return -1;
}

/* ---- Paths on the drive ---- */

#define ROOT_LEN (sizeof(DEVICES_DRIVE_ROOT) - 1)   /* "usb:/" */

int drive_path_join(char *out, size_t size, const char *folder, const char *name) {
  size_t f = strlen(folder), n = strlen(name);
  int slash = f > 0 && folder[f - 1] != '/';   /* (the drive's top ends in its own) */
  if (size == 0)
    return 0;
  if (f + (size_t)slash + n >= size) {
    out[0] = '\0';
    return 0;
  }
  memmove(out, folder, f);
  if (slash)
    out[f] = '/';
  memcpy(out + f + slash, name, n + 1);
  return 1;
}

int drive_path_up(char *folder) {
  char *slash = strrchr(folder, '/');
  if (!slash || strlen(folder) <= ROOT_LEN)
    return 0;
  if ((size_t)(slash - folder) < ROOT_LEN)
    folder[ROOT_LEN] = '\0';   /* a folder of the top: the top, with its slash */
  else
    *slash = '\0';
  return 1;
}

const char *drive_path_name(const char *path) {
  const char *slash = strrchr(path, '/');
  return slash ? slash + 1 : path;
}

/* How many bytes the character at s takes in UTF-8 (1 for ASCII and for a byte that starts no character). */
static size_t char_bytes(const unsigned char *s) {
  size_t n = s[0] >= 0xF0 ? 4 : s[0] >= 0xE0 ? 3 : s[0] >= 0xC0 ? 2 : 1;
  for (size_t i = 1; i < n; ++i)
    if ((s[i] & 0xC0) != 0x80)
      return 1;
  return n;
}

void drive_name_shown(char *out, size_t size, const char *name) {
  const unsigned char *s = (const unsigned char *)name;
  size_t o = 0;
  if (size == 0)
    return;
  while (*s && o + 1 < size) {
    size_t n = char_bytes(s);
    out[o++] = (n == 1 && *s >= 32 && *s < 127) ? (char)*s : '?';
    s += n;
  }
  out[o] = '\0';
}

void drive_row_shown(char *out, size_t size, const drive_row *row) {
  char name[256];
  size_t len = strlen(row->name);
  if (!row->is_dir) {
    size_t title = rom_source_drive_title_len(row->name);
    if (title)
      len = title;
  }
  if (len >= sizeof name)
    len = sizeof name - 1;
  memcpy(name, row->name, len);
  name[len] = '\0';
  drive_name_shown(out, size, name);
  if (row->is_dir) {
    size_t o = strlen(out);
    if (o + 1 < size) {
      out[o] = '/';
      out[o + 1] = '\0';
    }
  } else {
    /* (the calculator's games are shown so: build_rom_title) */
    for (char *p = out; *p; ++p)
      if (*p == '_' || *p == '.')
        *p = ' ';
  }
}

/* ---- Where a game's own files lie ---- */

/* The longest name the frontend makes from the path: ".tns" replaced by ".st9.tns". */
#define FILES_TAIL 8

int game_files_path(char *out, size_t size, const char *program_dir, const char *game_path) {
  if (size == 0)
    return 0;
  if (!devices_drive_path(game_path)) {
    /* on the calculator: beside the game itself */
    size_t n = strlen(game_path);
    if (n >= size) {
      out[0] = '\0';
      return 0;
    }
    memcpy(out, game_path, n + 1);
    return 1;
  }

  const unsigned char *base = (const unsigned char *)drive_path_name(game_path);
  size_t len = strlen((const char *)base);
  if (len > 4 && strcasecmp((const char *)base + len - 4, ".tns") == 0)
    len -= 4;   /* "Zelda.nes.tns" on the drive is "Zelda.nes", as its copy on the calculator is named */

  /* the name in characters the calculator and a PC both take, and a sum of the name as the drive has it */
  char name[256];
  size_t n = 0;
  int as_it_is = 1;
  uint32_t sum = 2166136261u;   /* (FNV-1a) */
  for (size_t i = 0; i < len;) {
    size_t bytes = char_bytes(base + i);
    for (size_t k = 0; k < bytes; ++k)
      sum = (sum ^ base[i + k]) * 16777619u;
    unsigned char c = base[i];
    if (bytes > 1 || c < 32 || c > 126 || strchr("\\/:*?\"<>|", c)) {
      c = '_';
      as_it_is = 0;
    }
    if (n + 1 < sizeof name)
      name[n++] = (char)c;
    i += bytes;
  }
  name[n] = '\0';

  size_t dir = strlen(program_dir);
  if (dir + 1 + FILES_TAIL + 1 >= size) {   /* (not even a name of one character) */
    out[0] = '\0';
    return 0;
  }
  size_t room = size - 1 - dir - 1 - FILES_TAIL;   /* for the name */
  if (as_it_is && n <= room && n == len) {
    snprintf(out, size, "%s/%s.tns", program_dir, name);
    return 1;
  }
  if (room < 10) {   /* (a character, '-' and the sum's eight digits) */
    out[0] = '\0';
    return 0;
  }
  if (n > room - 9)
    n = room - 9;
  snprintf(out, size, "%s/%.*s-%08x.tns", program_dir, (int)n, name, (unsigned)sum);
  return 1;
}
