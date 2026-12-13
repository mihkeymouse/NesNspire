/* Zip files made in memory for the unit tests (zip_test.c, rom_source_test.c): a file at a time, then the list and
 * the end record. Where each part lies is kept, so that a test can change any number in it afterwards (put16,
 * put32) to make the zip lie. Needs -lz (the PC's zlib packs the deflated files).
 *
 *   zip_start();
 *   zip_file("Game.nes", data, size, 8, 6);      a file: 0 stored, 8 deflated at that level
 *   zip_end("a note", 6);                        the list, the end record, a note after it
 *   made[] is the zip, made_len its length; part[i] says where file i's header, bytes and line in the list are,
 *   list_at and end_at where the list and the end record are. */
#ifndef TESTS_UNIT_ZIP_MAKE_H
#define TESTS_UNIT_ZIP_MAKE_H

#include <stdint.h>
#include <string.h>
#include <zlib.h>

#define MADE_MAX (1 << 20)
#define MADE_FILES 8

static uint8_t made[MADE_MAX];
static size_t made_len, list_at, end_at;
static int made_files;
static struct made_part {
  size_t header, data, line;   /* places in made[]; the line's is known after zip_end */
  const char *name;
  uint32_t crc, packed, size;
  int method;
} part[MADE_FILES];

/* Places in a file's header (30 bytes, then the name) and in its line of the list (46 bytes, then the name) */
enum { H_FLAGS = 6, H_METHOD = 8, H_CRC = 14, H_PACKED = 18, H_SIZE = 22, H_NAME_LEN = 26, H_EXTRA_LEN = 28 };
enum { L_FLAGS = 8, L_METHOD = 10, L_CRC = 16, L_PACKED = 20, L_SIZE = 24, L_NAME_LEN = 28, L_EXTRA_LEN = 30,
       L_NOTE_LEN = 32, L_HEADER_AT = 42 };
/* and in the end record (22 bytes, then the note) */
enum { E_PART = 4, E_LIST_PART = 6, E_COUNT_HERE = 8, E_COUNT = 10, E_LIST_SIZE = 12, E_LIST_AT = 16,
       E_NOTE_LEN = 20 };

static void put16(size_t at, unsigned v) {
  made[at] = (uint8_t)v;
  made[at + 1] = (uint8_t)(v >> 8);
}

static void put32(size_t at, uint32_t v) {
  put16(at, v & 0xffff);
  put16(at + 2, v >> 16);
}

static void add16(unsigned v) {
  put16(made_len, v);
  made_len += 2;
}

static void add32(uint32_t v) {
  put32(made_len, v);
  made_len += 4;
}

static void add_bytes(const void *bytes, size_t n) {
  if (n)
    memcpy(made + made_len, bytes, n);
  made_len += n;
}

static void zip_start(void) {
  made_len = list_at = end_at = 0;
  made_files = 0;
  memset(part, 0, sizeof part);
}

/* A file with extra bytes between its name and its data, as zip tools put there (times, owners). */
static void zip_file_extra(const char *name, const uint8_t *data, uint32_t size, int method, int level,
                           unsigned extra) {
  struct made_part *p = &part[made_files++];
  p->name = name;
  p->size = size;
  p->method = method;
  p->crc = (uint32_t)crc32(crc32(0, Z_NULL, 0), data, size);
  p->header = made_len;
  add32(0x04034b50);
  add16(20);                  /* the version that reads it */
  add16(0);                   /* flags */
  add16((unsigned)method);
  add32(0);                   /* time and date */
  add32(p->crc);
  add32(0);                   /* packed length: below */
  add32(size);
  add16((unsigned)strlen(name));
  add16(extra);
  add_bytes(name, strlen(name));
  for (unsigned i = 0; i < extra; ++i)
    made[made_len++] = (uint8_t)(0xE0 + i);
  p->data = made_len;
  if (method == 8) {
    z_stream z;
    memset(&z, 0, sizeof z);
    deflateInit2(&z, level, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);   /* (-: bare deflate) */
    z.next_in = (Bytef *)data;
    z.avail_in = size;
    z.next_out = made + made_len;
    z.avail_out = (uInt)(MADE_MAX - made_len);
    deflate(&z, Z_FINISH);
    p->packed = (uint32_t)z.total_out;
    deflateEnd(&z);
    made_len += p->packed;
  } else {
    p->packed = size;
    add_bytes(data, size);
  }
  put32(p->header + H_PACKED, p->packed);
}

static void zip_file(const char *name, const uint8_t *data, uint32_t size, int method, int level) {
  zip_file_extra(name, data, size, method, level, 0);
}

static void zip_end(const void *note, size_t note_len) {
  list_at = made_len;
  for (int i = 0; i < made_files; ++i) {
    struct made_part *p = &part[i];
    p->line = made_len;
    add32(0x02014b50);
    add16(20);                /* the version that made it, the version that reads it */
    add16(20);
    add16(0);                 /* flags */
    add16((unsigned)p->method);
    add32(0);                 /* time and date */
    add32(p->crc);
    add32(p->packed);
    add32(p->size);
    add16((unsigned)strlen(p->name));
    add16(0);                 /* extra bytes, note */
    add16(0);
    add16(0);                 /* part of the zip the file is in */
    add16(0);                 /* attributes */
    add32(0);
    add32((uint32_t)p->header);
    add_bytes(p->name, strlen(p->name));
  }
  end_at = made_len;
  add32(0x06054b50);
  add16(0);                   /* this part, the part the list is in */
  add16(0);
  add16((unsigned)made_files);
  add16((unsigned)made_files);
  add32((uint32_t)(end_at - list_at));
  add32((uint32_t)list_at);
  add16((unsigned)note_len);
  add_bytes(note, note_len);
}

#endif
