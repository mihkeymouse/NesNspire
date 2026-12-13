// unit-flags: -Isrc/ndless -lz
/* src/ndless/rom_zip.c: the game out of a zip file, and every way a zip can be wrong or lie refused with a
   message, with nothing read outside the file and no memory asked for by a number the zip made up. The zips are
   made here, in memory (zip_make.h), and read through a function that counts what is asked of the file. */
#include "unit.h"
#include <stdlib.h>
#include <strings.h>
#include "zip_make.h"

/* rom_zip.c's own requests for memory come through here: the biggest is kept, and one of them can be refused */
static size_t biggest;
static int asked, fail_at;
static void *test_malloc(size_t n) {
  if (n > biggest)
    biggest = n;
  return ++asked == fail_at ? NULL : (malloc)(n);
}
#define malloc(n) test_malloc(n)
#include "../../src/ndless/rom_zip.c"
#undef malloc

#define MAX 100000u   /* the most a game may be, where a test does not say another */
#define M_DAMAGED "The zip file is damaged"
#define M_NO_GAME "There is no game in the zip file"
#define M_NOT_READ "The zip file is a zip64 one or in several parts"
#define M_ENCRYPTED "The game in the zip file is encrypted"
#define M_METHOD "The game in the zip file is packed in a way that cannot be read"
#define M_EMPTY "The game in the zip file is empty"
#define M_TOO_BIG "The game in the zip file is too big"
#define M_CHECKSUM "The game in the zip file is damaged (its checksum is wrong)"
#define M_MEMORY "Not enough memory for the ROM"

/* The file: the first file_len bytes of made[]. */
static size_t file_len, read_bytes, outside;
static size_t mem_read(void *from, uint32_t at, void *buf, size_t n) {
  (void)from;
  read_bytes += n;
  if (at > file_len || n > file_len - at) {
    ++outside;
    return 0;
  }
  memcpy(buf, made + at, n);
  return n;
}

static int is_game(const char *name) {
  size_t n = strlen(name);
  return n > 4 && strcasecmp(name + n - 4, ".nes") == 0;
}

/* What the last zip gave: whole, and asked for its first 16 bytes. */
static const char *error;
static uint8_t *image, first[16];
static size_t image_size, first_n, whole_bytes, first_bytes, whole_biggest;

static void take(size_t len, size_t max) {
  rom_zip_file zip = { NULL, (uint32_t)len, mem_read, is_game };
  file_len = len;
  free(image);
  image = (uint8_t *)1;
  image_size = 99;
  read_bytes = biggest = 0;
  asked = 0;
  error = rom_zip_read(&zip, max, &image, &image_size);
  whole_bytes = read_bytes;
  whole_biggest = biggest;
  read_bytes = 0;
  fail_at = 0;
  memset(first, 0xEE, sizeof first);
  first_n = rom_zip_peek(&zip, first, sizeof first);
  first_bytes = read_bytes;
}

static void failed(int line, const char *what) {
  ++unit_failed;
  fprintf(stderr, "%s:%d: %s (the zip said: %s)\n", __FILE__, line, what, error ? error : "nothing");
}

/* The zip in made[] gives this image, and its first bytes without the rest. */
static void good_at(int line, const uint8_t *data, size_t n) {
  take(made_len, MAX);
  ++unit_checks;
  if (error || !image || image_size != n || memcmp(image, data, n) != 0)
    failed(line, "the image did not come out");
  ++unit_checks;
  if (first_n != (n < 16 ? n : 16) || memcmp(first, data, first_n) != 0)
    failed(line, "the image's first bytes did not come out");
}

/* The zip in made[] is refused with this message, and nothing is left of it. */
static void bad_at(int line, const char *message) {
  take(made_len, MAX);
  ++unit_checks;
  if (!error || strcmp(error, message) != 0)
    failed(line, message);
  ++unit_checks;
  if (image != NULL || image_size != 0)
    failed(line, "an image was left");
}
#define GOOD(data, n) good_at(__LINE__, data, n)
#define BAD(message) bad_at(__LINE__, message)

static uint8_t game[60000];    /* a game: its header and bytes that pack a little */
static uint8_t game2[2000];    /* another */
static uint8_t text[300];      /* what else lies in a downloaded zip */
static uint8_t zeros[4 << 20];

/* The plain zip most tests begin with and then spoil: the text, the game (file 1), packed as said. */
static void usual(int method) {
  zip_start();
  zip_file("Read me.txt", text, sizeof text, 8, 6);
  zip_file("Game (USA).nes", game, sizeof game, method, 6);
  zip_end(NULL, 0);
}

int main(void) {
  uint32_t x = 1;
  memcpy(game, "NES\x1a", 4);
  for (size_t i = 4; i < sizeof game; ++i) {
    x = x * 1103515245u + 12345u;
    game[i] = (i & 1) ? (uint8_t)(x >> 16) : (uint8_t)(i >> 7);
  }
  memcpy(game2, "NES\x1a\x02", 5);
  for (size_t i = 5; i < sizeof game2; ++i)
    game2[i] = (uint8_t)(i * 7);
  memset(text, 'a', sizeof text);

  /* What says a file is a zip: a file's header first, or the end record of a zip with nothing in it. */
  CHECK(rom_zip_is((const uint8_t *)"PK\3\4"));
  CHECK(rom_zip_is((const uint8_t *)"PK\5\6"));
  CHECK(!rom_zip_is((const uint8_t *)"NES\x1a"));
  CHECK(!rom_zip_is((const uint8_t *)"PK\1\2"));
  CHECK(!rom_zip_is((const uint8_t *)"PK\3\3"));
  CHECK(!rom_zip_is((const uint8_t *)"\0\0\0\0"));

  /* A stored game and a deflated one, alone in their zips. The packed game is more than three chunks of reading,
     and the image more than deflate's 32 KB window. */
  zip_start();
  zip_file("Game (USA).nes", game, sizeof game, 0, 0);
  zip_end(NULL, 0);
  GOOD(game, sizeof game);
  CHECK(first_bytes <= END_SIZE + LINE_SIZE + 14 + HEADER_SIZE + 16);   /* the first bytes: not the game */
  zip_start();
  zip_file("Game (USA).nes", game, sizeof game, 8, 6);
  zip_end(NULL, 0);
  CHECK(part[0].packed > 3 * CHUNK && part[0].packed < sizeof game);
  GOOD(game, sizeof game);
  CHECK(first_bytes <= END_SIZE + LINE_SIZE + 14 + HEADER_SIZE + PEEK_CHUNK);
  CHECK_EQ(whole_biggest, sizeof game + 1);
  /* every way of deflating: level 0 is stored blocks inside the deflate stream */
  for (int level = 0; level <= 9; ++level) {
    zip_start();
    zip_file("Game (USA).nes", game, sizeof game, 8, level);
    zip_end(NULL, 0);
    GOOD(game, sizeof game);
  }
  /* the end of a packed stream in a chunk of its own: the whole image is out when the first chunk of packed
     bytes is used up, and the stream's last block, an empty one, lies in the next */
  {
    static uint8_t stream[CHUNK + 5];
    uint32_t n = CHUNK - 5;
    stream[0] = 0;   /* a block of bytes as they are, not the last: its length twice, the bytes */
    stream[1] = (uint8_t)n;
    stream[2] = (uint8_t)(n >> 8);
    stream[3] = (uint8_t)~n;
    stream[4] = (uint8_t)(~n >> 8);
    memcpy(stream + 5, game, n);
    memcpy(stream + CHUNK, "\1\0\0\xff\xff", 5);   /* the last block: no bytes */
    zip_start();
    zip_file("Game.nes", stream, sizeof stream, 0, 0);
    zip_end(NULL, 0);
    put16(part[0].line + L_METHOD, 8);
    put32(part[0].line + L_SIZE, n);
    put32(part[0].line + L_CRC, (uint32_t)crc32(crc32(0, Z_NULL, 0), game, n));
    GOOD(game, n);
  }
  /* a short game, and the first bytes of one asked for in every amount */
  zip_start();
  zip_file("s.nes", game, 5, 8, 6);
  zip_end(NULL, 0);
  GOOD(game, 5);
  CHECK_EQ(first[5], 0xEE);   /* (nothing written past what there is) */
  for (int method = 0; method <= 8; method += 8) {
    static uint8_t much[70000];
    static const size_t amounts[] = { 0, 1, 15, 16, 17, 511, 512, 513, 5000, 59999, 60000, 60001, 70000 };
    usual(method);
    rom_zip_file zip = { NULL, (uint32_t)made_len, mem_read, is_game };
    file_len = made_len;
    for (unsigned i = 0; i < sizeof amounts / sizeof amounts[0]; ++i) {
      size_t want = amounts[i], there = want < sizeof game ? want : sizeof game;
      memset(much, 0xEE, sizeof much);
      CHECK_EQ(rom_zip_peek(&zip, much, want), there);
      CHECK(memcmp(much, game, there) == 0);
      CHECK(there == sizeof much || much[there] == 0xEE);
    }
  }

  /* The game is the first file whose name ends as a game's does: not first in the zip, behind a folder, in a
     folder, the first of two, its ending in capitals. Only the game's bytes are read. */
  zip_start();
  zip_file("Read me.txt", zeros, 40000, 0, 0);
  zip_file("Game (USA).nes", game, sizeof game, 8, 6);
  zip_file("z.txt", zeros, 40000, 0, 0);
  zip_end(NULL, 0);
  GOOD(game, sizeof game);
  CHECK(whole_bytes < part[1].packed + 1000 && whole_bytes < made_len - 80000);
  zip_start();
  zip_file("roms/", game, 0, 0, 0);
  zip_file("roms/Game.nes", game, sizeof game, 8, 6);
  zip_end(NULL, 0);
  GOOD(game, sizeof game);
  zip_start();
  zip_file("Game.nes/", game, 0, 0, 0);   /* a folder named like a game is no game */
  zip_file("Game.nes/read.txt", text, sizeof text, 0, 0);
  zip_end(NULL, 0);
  BAD(M_NO_GAME);
  CHECK_EQ(first_n, 0);
  zip_start();
  zip_file("Game.nes/", game, 0, 0, 0);
  zip_file("Game.nes/Two.NES", game2, sizeof game2, 0, 0);
  zip_file("One.nes", game, sizeof game, 8, 6);
  zip_end(NULL, 0);
  GOOD(game2, sizeof game2);
  zip_start();
  zip_file(".nes", game2, sizeof game2, 0, 0);   /* an ending alone is not a name */
  zip_file("Game.nes.txt", text, sizeof text, 0, 0);
  zip_file("Game.nes.sav", text, sizeof text, 0, 0);
  zip_end(NULL, 0);
  BAD(M_NO_GAME);

  /* A name longer than is kept: its end is what is looked at. */
  {
    static char name[400];
    static const int lengths[] = { 254, 255, 256, 257, 399 };
    for (unsigned i = 0; i < sizeof lengths / sizeof lengths[0]; ++i) {
      memset(name, 'n', sizeof name);
      strcpy(name + lengths[i] - 4, ".nes");
      zip_start();
      zip_file("Read me.txt", text, sizeof text, 8, 6);
      zip_file(name, game, sizeof game, 8, 6);
      zip_end(NULL, 0);
      GOOD(game, sizeof game);
      strcpy(name + lengths[i] - 4, ".txt");
      zip_start();
      zip_file(name, game, sizeof game, 8, 6);
      zip_end(NULL, 0);
      BAD(M_NO_GAME);
    }
  }

  /* No game inside: other files only, or no file at all. */
  zip_start();
  zip_file("Read me.txt", text, sizeof text, 8, 6);
  zip_end(NULL, 0);
  BAD(M_NO_GAME);
  CHECK_EQ(first_n, 0);
  zip_start();
  zip_end(NULL, 0);
  CHECK_EQ(made_len, 22);
  CHECK(rom_zip_is(made));
  BAD(M_NO_GAME);

  /* A note after the end record: none, short, as long as the second look back reaches and one byte longer, the
     longest there can be; with the end record's mark in it; and bytes that are no note after the zip. */
  {
    static uint8_t note[65535];
    static const size_t lengths[] = { 1, 30, 1023, 1024, 1025, 5000, 65534, 65535 };
    memset(note, '.', sizeof note);
    for (unsigned i = 0; i < sizeof lengths / sizeof lengths[0]; ++i) {
      for (int marked = 0; marked < 2; ++marked) {
        /* (the mark as the note's last 22 bytes: what a look at the file's last 22 bytes finds) */
        memset(note, '.', sizeof note);
        if (marked && lengths[i] >= 22)
          memcpy(note + lengths[i] - 22, "PK\5\6", 4);
        if (marked && lengths[i] >= 300)
          memcpy(note + 100, "PK\5\6\0\0\0\0\1\0\1\0\0\0\0\0\0\0\0\0\0\0", 22);
        usual(8);
        made_len = list_at;   /* (the list and the end again, with the note) */
        zip_end(note, lengths[i]);
        GOOD(game, sizeof game);
        if (lengths[i] <= 1024)   /* a short note costs the first bytes a second, short look back */
          CHECK(first_bytes <= 2 * END_SIZE + 1024 + LINE_SIZE * 2 + 25 + HEADER_SIZE + PEEK_CHUNK);
      }
    }
    for (int n = 1; n <= 3000; n = n * 3 + 7) {
      usual(8);
      memset(made + made_len, 0, (size_t)n);
      made_len += (size_t)n;
      GOOD(game, sizeof game);
      usual(0);
      memset(made + made_len, 0xff, (size_t)n);
      made_len += (size_t)n;
      GOOD(game, sizeof game);
    }
    /* a note said to be longer than the file has left: no end record */
    usual(8);
    put16(end_at + E_NOTE_LEN, 5);
    BAD(M_DAMAGED);
    /* two places with the mark and a note that ends where the file ends, the first of them a file of the zip
       (a zip in a zip, say, that holds nothing): the one nearest the file's end is the record */
    {
      static const uint8_t inner[END_SIZE] = "PK\5\6";
      zip_start();
      zip_file("Game (USA).nes", game, sizeof game, 8, 6);
      zip_file("inner.zip", inner, sizeof inner, 0, 0);
      zip_end("a note", 6);
      put16(part[1].data + E_NOTE_LEN, (uint32_t)(made_len - part[1].data - END_SIZE));
      GOOD(game, sizeof game);
    }
  }

  /* What zip tools do that changes nothing: lengths and CRC left out of the file's own header and put after
     its bytes (a zip written in one go), lengths of the zip64 form there, extra bytes after its name. */
  zip_start();
  zip_file("Read me.txt", text, sizeof text, 8, 6);
  zip_file("Game (USA).nes", game, sizeof game, 8, 6);
  add32(0x08074b50);
  add32(part[1].crc);
  add32(part[1].packed);
  add32(part[1].size);
  zip_end(NULL, 0);
  put16(part[1].header + H_FLAGS, 8);
  put16(part[1].line + L_FLAGS, 8);
  put32(part[1].header + H_CRC, 0);
  put32(part[1].header + H_PACKED, 0);
  put32(part[1].header + H_SIZE, 0);
  GOOD(game, sizeof game);
  put32(part[1].header + H_PACKED, 0xffffffff);
  put32(part[1].header + H_SIZE, 0xffffffff);
  GOOD(game, sizeof game);
  zip_start();
  zip_file_extra("Read me.txt", text, sizeof text, 8, 6, 36);
  zip_file_extra("Game (USA).nes", game, sizeof game, 8, 6, 36);
  zip_end(NULL, 0);
  GOOD(game, sizeof game);
  zip_start();
  zip_file_extra("Game (USA).nes", game, sizeof game, 0, 0, 1000);
  zip_end(NULL, 0);
  GOOD(game, sizeof game);

  /* zip64, and a zip in several parts: the numbers that say so, each alone. */
  {
    static const struct { int where; int wide; uint32_t value; } says[] = {
      { E_COUNT, 0, 0xffff }, { E_LIST_SIZE, 1, 0xffffffff }, { E_LIST_AT, 1, 0xffffffff },
      { E_PART, 0, 1 }, { E_LIST_PART, 0, 1 }, { E_COUNT_HERE, 0, 1 },
    };
    for (unsigned i = 0; i < sizeof says / sizeof says[0]; ++i) {
      usual(8);
      if (says[i].where == E_COUNT)
        put16(end_at + E_COUNT_HERE, says[i].value);
      if (says[i].wide)
        put32(end_at + (size_t)says[i].where, says[i].value);
      else
        put16(end_at + (size_t)says[i].where, says[i].value);
      BAD(M_NOT_READ);
      CHECK_EQ(first_n, 0);
    }
    static const int fields[] = { L_SIZE, L_PACKED, L_HEADER_AT };
    for (unsigned i = 0; i < 3; ++i) {
      usual(8);
      put32(part[1].line + (size_t)fields[i], 0xffffffff);
      BAD(M_NOT_READ);
      CHECK_EQ(first_n, 0);
      CHECK(whole_biggest <= END_SIZE);
    }
  }

  /* An encrypted game; a game packed another way (deflate64, bzip2, LZMA, zstd, AES's 99, and 1). */
  usual(8);
  put16(part[1].line + L_FLAGS, 1);
  BAD(M_ENCRYPTED);
  CHECK_EQ(first_n, 0);
  usual(8);
  put16(part[1].line + L_FLAGS, 0x41);
  put16(part[1].line + L_METHOD, 99);
  BAD(M_ENCRYPTED);
  {
    static const int methods[] = { 1, 6, 9, 12, 14, 93, 95, 99, 0x108, 0xffff };
    for (unsigned i = 0; i < sizeof methods / sizeof methods[0]; ++i) {
      usual(8);
      put16(part[1].line + L_METHOD, (unsigned)methods[i]);
      BAD(M_METHOD);
      CHECK_EQ(first_n, 0);
      CHECK(whole_biggest <= END_SIZE);
    }
  }
  /* (the file's own header is not asked: only the list's line counts) */
  usual(8);
  put16(part[1].header + H_METHOD, 99);
  put16(part[1].header + H_FLAGS, 1);
  GOOD(game, sizeof game);

  /* Lengths. A game of no bytes; one over the most a game may be, by one byte and by the biggest number, for
     which no memory is asked; one of exactly the most. */
  zip_start();
  zip_file("Game.nes", game, 0, 0, 0);
  zip_end(NULL, 0);
  BAD(M_EMPTY);
  zip_start();
  zip_file("Game.nes", game, 0, 8, 6);
  zip_end(NULL, 0);
  BAD(M_EMPTY);
  for (int method = 0; method <= 8; method += 8) {
    usual(method);
    take(made_len, sizeof game);
    CHECK(error == NULL && image_size == sizeof game && memcmp(image, game, sizeof game) == 0);
    take(made_len, sizeof game - 1);
    CHECK_STR(error, M_TOO_BIG);
    CHECK(image == NULL && image_size == 0);
    CHECK(whole_biggest <= END_SIZE);
    usual(method);
    put32(part[1].line + L_SIZE, 0xfffffffe);
    if (method == 0)
      put32(part[1].line + L_PACKED, 0xfffffffe);
    BAD(M_TOO_BIG);
    CHECK(whole_biggest <= END_SIZE);
    usual(method);
    put32(part[1].line + L_SIZE, 0x80000000);
    BAD(M_TOO_BIG);
  }

  /* The list lies about the image's length. Deflated: said one longer, one shorter, half, half as long again,
     and as long as a game may be at all (that much memory is asked for, the most there is to lose, and given
     back). */
  {
    static const uint32_t said[] = { sizeof game + 1, sizeof game - 1, sizeof game / 2, sizeof game * 3 / 2, 1, 16,
                                     MAX };
    for (unsigned i = 0; i < sizeof said / sizeof said[0]; ++i) {
      usual(8);
      put32(part[1].line + L_SIZE, said[i]);
      BAD(M_DAMAGED);
      CHECK_EQ(whole_biggest, said[i] + 1 > CHUNK ? said[i] + 1 : CHUNK);
    }
    /* stored: the two lengths are one, and the bytes have to lie in the file */
    usual(0);
    put32(part[1].line + L_SIZE, sizeof game - 1);
    BAD(M_DAMAGED);
    usual(0);
    put32(part[1].line + L_PACKED, sizeof game - 1);
    BAD(M_DAMAGED);
    usual(0);
    put32(part[1].line + L_SIZE, sizeof game - 1);
    put32(part[1].line + L_PACKED, sizeof game - 1);
    BAD(M_CHECKSUM);
    usual(0);
    put32(part[1].line + L_SIZE, MAX);
    put32(part[1].line + L_PACKED, MAX);
    BAD(M_DAMAGED);
    CHECK(whole_biggest <= END_SIZE);
  }
  /* ... and about the packed bytes' length: more than the file has left; fewer than the stream needs; more than
     the stream needs but in the file (the image is whole and its CRC right: it is the game). */
  usual(8);
  put32(part[1].line + L_PACKED, (uint32_t)(made_len - part[1].data + 1));
  BAD(M_DAMAGED);
  CHECK(whole_biggest <= END_SIZE);
  usual(8);
  put32(part[1].line + L_PACKED, part[1].packed - 1);
  BAD(M_DAMAGED);
  usual(8);
  put32(part[1].line + L_PACKED, 100);
  BAD(M_DAMAGED);
  usual(8);
  put32(part[1].line + L_PACKED, 0);
  BAD(M_DAMAGED);
  usual(8);
  put32(part[1].line + L_PACKED, part[1].packed + 20);
  GOOD(game, sizeof game);

  /* A packed stream far bigger than the list says, and one that never ends: unpacking stops one byte past what
     the list said, whatever follows. */
  zip_start();
  zip_file("Game.nes", zeros, sizeof zeros, 8, 6);
  zip_end(NULL, 0);
  CHECK(part[0].packed > 4000);
  put32(part[0].line + L_SIZE, 1000);
  BAD(M_DAMAGED);
  CHECK_EQ(whole_biggest, CHUNK);   /* (the chunk of packed bytes: the image's 1001 bytes are fewer) */
  CHECK_EQ(first_n, 16);            /* (its first bytes are there) */
  {
    /* four games in one stream, 220 KB packed: one chunk of it is read */
    static uint8_t four[4 * sizeof game];
    for (int i = 0; i < 4; ++i)
      memcpy(four + i * sizeof game, game, sizeof game);
    zip_start();
    zip_file("Game.nes", four, sizeof four, 8, 6);
    zip_end(NULL, 0);
    CHECK(part[0].packed > 6 * CHUNK);
    put32(part[0].line + L_SIZE, 1000);
    BAD(M_DAMAGED);
    CHECK_EQ(whole_bytes, END_SIZE + LINE_SIZE + 8 + HEADER_SIZE + CHUNK);
  }
  {
    /* a deflate stream of blocks none of which is the last */
    static uint8_t endless[70000];
    z_stream z;
    memset(&z, 0, sizeof z);
    deflateInit2(&z, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    z.next_in = game;
    z.avail_in = sizeof game;
    z.next_out = endless;
    z.avail_out = sizeof endless;
    deflate(&z, Z_FULL_FLUSH);
    uint32_t n = (uint32_t)z.total_out;
    deflateEnd(&z);
    zip_start();
    zip_file("Game.nes", endless, n, 0, 0);
    zip_end(NULL, 0);
    put16(part[0].line + L_METHOD, 8);
    put32(part[0].line + L_SIZE, sizeof game);
    put32(part[0].line + L_CRC, (uint32_t)crc32(crc32(0, Z_NULL, 0), game, sizeof game));
    BAD(M_DAMAGED);
  }

  /* Damage. The CRC in the list wrong; a byte of a stored game changed; a byte of a deflated one. */
  usual(8);
  put32(part[1].line + L_CRC, part[1].crc ^ 1);
  BAD(M_CHECKSUM);
  usual(0);
  made[part[1].data + 30000] ^= 0x10;
  BAD(M_CHECKSUM);
  for (size_t at = 0; at < 30000; at += 997) {
    usual(8);
    made[part[1].data + at] ^= 0x04;
    take(made_len, MAX);
    CHECK(error != NULL && (!strcmp(error, M_DAMAGED) || !strcmp(error, M_CHECKSUM)));
    CHECK(image == NULL && image_size == 0);
  }

  /* Places that are wrong: the list's, the game's header's (outside the file; inside it but not a header),
     more lines said than there are. */
  usual(8);
  put32(end_at + E_LIST_AT, (uint32_t)made_len + 10);
  BAD(M_DAMAGED);
  usual(8);
  put32(end_at + E_LIST_AT, (uint32_t)list_at + 1);
  BAD(M_DAMAGED);
  usual(8);
  put32(part[1].line + L_HEADER_AT, (uint32_t)made_len - 10);
  BAD(M_DAMAGED);
  usual(8);
  put32(part[1].line + L_HEADER_AT, 0x7fffffff);
  BAD(M_DAMAGED);
  usual(8);
  put32(part[1].line + L_HEADER_AT, (uint32_t)part[1].header + 1);
  BAD(M_DAMAGED);
  CHECK_EQ(first_n, 0);
  usual(8);   /* (the right places, but what lies there does not begin as a header or a line does) */
  put32(part[1].header, 0x04034b51);
  BAD(M_DAMAGED);
  CHECK_EQ(first_n, 0);
  usual(8);
  put32(part[0].line, 0x02014b51);
  BAD(M_DAMAGED);
  usual(8);   /* (a header whose name is said to run past the file's end: the game's bytes then lie outside it) */
  put16(part[1].header + H_NAME_LEN, 0xffff);
  put16(part[1].header + H_EXTRA_LEN, 0xffff);
  BAD(M_DAMAGED);
  zip_start();
  zip_file("Read me.txt", text, sizeof text, 8, 6);
  zip_end(NULL, 0);
  put16(end_at + E_COUNT, 7);
  put16(end_at + E_COUNT_HERE, 7);
  BAD(M_DAMAGED);
  usual(8);   /* (the game is found before the lines that are not there) */
  put16(end_at + E_COUNT, 7);
  put16(end_at + E_COUNT_HERE, 7);
  GOOD(game, sizeof game);
  usual(8);   /* (a line's name said to be longer than the file) */
  put16(part[0].line + L_NAME_LEN, 0xffff);
  BAD(M_DAMAGED);

  /* Cut short, at every length there is: a message every time, and no first bytes. */
  for (int method = 0; method <= 8; method += 8) {
    zip_start();
    zip_file("Read me.txt", text, 40, 0, 0);
    zip_file("Game.nes", game, 600, method, 6);
    zip_end("a note", 6);
    GOOD(game, 600);
    size_t refused = 0;
    for (size_t len = 0; len < made_len; ++len) {
      take(len, MAX);
      if (error && !strcmp(error, M_DAMAGED) && image == NULL && image_size == 0 && first_n == 0)
        ++refused;
    }
    CHECK_EQ(refused, made_len);
  }

  /* No memory, at each request in turn: the message, and nothing kept (the run ends with a look for memory
     that was not given back). */
  for (int method = 0; method <= 8; method += 8) {
    int n = 0;
    do {
      usual(method);
      fail_at = ++n;
      take(made_len, MAX);
      if (error)
        CHECK_STR(error, M_MEMORY);
      CHECK(error ? image == NULL && image_size == 0 : image_size == sizeof game);
    } while (error && n < 20);
    CHECK(n > 1 && n < 20);
  }

  /* In all of it, nothing was asked of the file outside its length. */
  CHECK_EQ(outside, 0);
  free(image);
  return unit_done();
}
