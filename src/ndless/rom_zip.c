/* rom_zip.h: the game in a zip file. */
#include "rom_zip.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

/* A zip, from its end: one record that says where the list of files is; the list, a line for each file with its
 * name, lengths, CRC and the place of its header; and at that place a second, short header and then the file's
 * bytes. The lengths and the CRC are taken from the list: a file's own header may leave them out. */
#define END_SIZE 22       /* the end record, without the note after it */
#define LINE_SIZE 46      /* a file's line in the list, without the name after it */
#define HEADER_SIZE 30    /* the header before a file's bytes, without the name after it */
#define NAME_KEPT 255     /* this much of the end of a file's name is looked at */
#define CHUNK 16384       /* packed bytes are read this many at a time for a whole game */
#define PEEK_CHUNK 512    /* and this many for its first bytes */

static const char damaged[] = "The zip file is damaged";
static const char no_memory[] = "Not enough memory for the ROM";
static const char not_read[] = "The zip file is a zip64 one or in several parts";

/* The game's line in the zip's list. */
typedef struct zip_game {
  uint32_t flags, method, crc, packed, size, header_at;
} zip_game;

static uint32_t get16(const uint8_t *p) {
  return p[0] | (uint32_t)p[1] << 8;
}

static uint32_t get32(const uint8_t *p) {
  return get16(p) | get16(p + 2) << 16;
}

/* n bytes of the zip from place at. 0 unless all of them lie in the file and came. */
static int get(const rom_zip_file *zip, uint32_t at, void *buf, uint32_t n) {
  if (at > zip->size || n > zip->size - at)
    return 0;
  return zip->read(zip->from, at, buf, n) == n;
}

/* The end record. A note of up to 65535 bytes may follow it, so it is looked for from the file's end backwards:
 * in the last 22 bytes, where nearly every zip has it, then behind a short note, then as far back as a zip
 * allows. A note can hold anything, the record's mark too: the place whose note ends where the file ends is the
 * record; if there is none (bytes were added after the zip), the last place with the mark is. */
static const char *find_end(const rom_zip_file *zip, uint8_t *end) {
  static const uint32_t tails[] = { END_SIZE, END_SIZE + 1024, END_SIZE + 0xffff };
  for (unsigned step = 0; step < 3; ++step) {
    uint32_t n = tails[step] < zip->size ? tails[step] : zip->size;
    int last = step == 2 || n == zip->size, found = 0;
    uint32_t found_at = 0;
    if (n < END_SIZE)
      break;
    uint8_t *tail = (uint8_t *)malloc(n);
    if (!tail)
      return no_memory;
    if (!get(zip, zip->size - n, tail, n)) {
      free(tail);
      break;
    }
    for (uint32_t at = n - END_SIZE + 1; at-- > 0 && found < 2;) {
      if (get32(tail + at) != 0x06054b50)
        continue;
      uint32_t note_end = at + END_SIZE + get16(tail + at + 20);
      if (note_end == n || (note_end < n && last && !found)) {
        found_at = at;
        found = note_end == n ? 2 : 1;
      }
    }
    if (found) {
      memcpy(end, tail + found_at, END_SIZE);
      free(tail);
      return NULL;
    }
    free(tail);
    if (last)
      break;
  }
  return damaged;
}

/* The first file in the zip's list whose name is a game's. NULL: *game is its line. */
static const char *find_game(const rom_zip_file *zip, zip_game *game) {
  uint8_t end[END_SIZE];
  const char *error = find_end(zip, end);
  if (error)
    return error;
  uint32_t count = get16(end + 10), at = get32(end + 16);
  /* a zip in several parts, or a zip64 one: these numbers are then not the real ones */
  if (get16(end + 4) || get16(end + 6) || get16(end + 8) != count || count == 0xffff ||
      get32(end + 12) == 0xffffffff || at == 0xffffffff)
    return not_read;
  for (; count; --count) {
    uint8_t line[LINE_SIZE];
    char name[NAME_KEPT + 1];
    if (!get(zip, at, line, LINE_SIZE) || get32(line) != 0x02014b50)
      return damaged;
    /* what a file is, its name's end says (a folder's ends in '/') */
    uint32_t name_len = get16(line + 28), kept = name_len < NAME_KEPT ? name_len : NAME_KEPT;
    if (!get(zip, at + LINE_SIZE + (name_len - kept), name, kept))
      return damaged;
    name[kept] = '\0';
    if (zip->is_game(name)) {
      game->flags = get16(line + 8);
      game->method = get16(line + 10);
      game->crc = get32(line + 16);
      game->packed = get32(line + 20);
      game->size = get32(line + 24);
      game->header_at = get32(line + 42);
      return NULL;
    }
    at += LINE_SIZE + name_len + get16(line + 30) + get16(line + 32);
  }
  return "There is no game in the zip file";
}

/* Can the game be read? NULL: yes, its bytes begin at *data_at and all the list says it has lie in the file. */
static const char *open_game(const rom_zip_file *zip, const zip_game *game, size_t max, uint32_t *data_at) {
  uint8_t header[HEADER_SIZE];
  if (game->flags & 1)
    return "The game in the zip file is encrypted";
  if (game->method != 0 && game->method != 8)
    return "The game in the zip file is packed in a way that cannot be read";
  if (game->size == 0xffffffff || game->packed == 0xffffffff || game->header_at == 0xffffffff)
    return not_read;
  if (game->size == 0)
    return "The game in the zip file is empty";
  if (game->size > max)
    return "The game in the zip file is too big";
  if (!get(zip, game->header_at, header, HEADER_SIZE) || get32(header) != 0x04034b50)
    return damaged;
  *data_at = game->header_at + HEADER_SIZE + get16(header + 26) + get16(header + 28);
  /* (a stored file's bytes are the image itself) */
  if (*data_at > zip->size || game->packed > zip->size - *data_at ||
      (game->method == 0 && game->packed != game->size))
    return damaged;
  return NULL;
}

/* Unpacks a deflated file from its start until room bytes are out or its packed stream ends; the packed bytes
 * (there are `packed` of them, from place at) are read a chunk at a time as they are needed. How many bytes
 * came out; *state is zlib's last word: Z_STREAM_END if the stream ended, Z_OK if the room or the packed bytes
 * ran out before it did, else what was wrong. */
static uint32_t unpack(const rom_zip_file *zip, uint32_t at, uint32_t packed, uint8_t *out, uint32_t room,
                       uint32_t chunk_size, int *state) {
  z_stream z;
  memset(&z, 0, sizeof z);
  *state = Z_MEM_ERROR;
  uint8_t *chunk = (uint8_t *)malloc(chunk_size);
  if (!chunk || inflateInit2(&z, -MAX_WBITS) != Z_OK) {   /* (-: bare deflate, as a zip holds it) */
    free(chunk);
    return 0;
  }
  z.next_out = out;
  z.avail_out = room;
  *state = Z_OK;
  while (*state == Z_OK && z.avail_out) {
    if (z.avail_in == 0) {
      uint32_t n = packed < chunk_size ? packed : chunk_size;
      if (n == 0 || !get(zip, at, chunk, n))
        break;
      at += n;
      packed -= n;
      z.next_in = chunk;
      z.avail_in = n;
    }
    *state = inflate(&z, Z_NO_FLUSH);
  }
  room -= z.avail_out;
  inflateEnd(&z);
  free(chunk);
  return room;
}

int rom_zip_is(const uint8_t *head) {
  /* a file's header first, or, in a zip with no files, the end record */
  return head[0] == 'P' && head[1] == 'K' && ((head[2] == 3 && head[3] == 4) || (head[2] == 5 && head[3] == 6));
}

const char *rom_zip_read(const rom_zip_file *zip, size_t max, uint8_t **image, size_t *size) {
  zip_game game;
  uint32_t data_at = 0;
  *image = NULL;
  *size = 0;
  const char *error = find_game(zip, &game);
  if (!error)
    error = open_game(zip, &game, max, &data_at);
  if (error)
    return error;
  /* room for one byte more than the list says: a packed stream that goes on past the image's end is found out
   * there, and not followed further */
  uint8_t *data = (uint8_t *)malloc((size_t)game.size + 1);
  if (!data)
    return no_memory;
  if (game.method == 0) {
    if (!get(zip, data_at, data, game.size))
      error = damaged;
  } else {
    int state;
    uint32_t got = unpack(zip, data_at, game.packed, data, game.size + 1, CHUNK, &state);
    if (state == Z_MEM_ERROR)
      error = no_memory;
    else if (state != Z_STREAM_END || got != game.size)
      error = damaged;
  }
  if (!error && crc32(crc32(0, Z_NULL, 0), data, game.size) != game.crc)
    error = "The game in the zip file is damaged (its checksum is wrong)";
  if (error) {
    free(data);
    return error;
  }
  *image = data;
  *size = game.size;
  return NULL;
}

size_t rom_zip_peek(const rom_zip_file *zip, uint8_t *buf, size_t n) {
  zip_game game;
  uint32_t data_at = 0;
  int state;
  if (find_game(zip, &game) || open_game(zip, &game, (size_t)-1, &data_at))
    return 0;
  if (n > game.size)
    n = game.size;
  if (game.method == 0)
    return get(zip, data_at, buf, (uint32_t)n) ? n : 0;
  return unpack(zip, data_at, game.packed, buf, (uint32_t)n, PEEK_CHUNK, &state);
}
