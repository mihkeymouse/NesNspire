/* tests/zip.sh's program: src/ndless/rom_source.c, and through it rom_zip.c, on zip files on the disk.
 *
 *   zip-fuzz unpack ZIP OUT
 *       The game in ZIP written to OUT, after a look that its first bytes come out the same without unpacking
 *       it. Exit 1 with the reader's message if the zip is refused.
 *   zip-fuzz damage ZIP GAME ROUNDS SEED WORK
 *       ZIP, whose game is the file GAME, is spoiled ROUNDS times (one to three changes each: bits and bytes
 *       changed anywhere or in the zip's own records, its numbers set to ones a careless reader trips over, the
 *       file cut short, bytes added, taken out or put in), written to WORK and read. Each time the reader has to
 *       refuse it with a message and leave nothing, or give exactly the game; a file that no longer starts as a
 *       zip has to come back as it is, like any plain file. Exit 1 if one did anything else. (What the
 *       sanitizers this is built with see ends the run by itself.) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rom_source.h"
#include "rom_zip.h"

/* No USB flash drive in this program: every path is a file of the machine's (nes_devices.h). */
int devices_drive_path(const char *path) { (void)path; return 0; }
FILE *devices_drive_fopen(const char *path) { (void)path; return NULL; }

static uint8_t *load(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    fprintf(stderr, "zip-fuzz: cannot open %s\n", path);
    exit(2);
  }
  fseek(f, 0, SEEK_END);
  *len = (size_t)ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *data = (uint8_t *)malloc(*len + 1);
  if (fread(data, 1, *len, f) != *len) {
    fprintf(stderr, "zip-fuzz: cannot read %s\n", path);
    exit(2);
  }
  fclose(f);
  return data;
}

static void save(const char *path, const uint8_t *data, size_t len) {
  FILE *f = fopen(path, "wb");
  if (!f || fwrite(data, 1, len, f) != len || fclose(f) != 0) {
    fprintf(stderr, "zip-fuzz: cannot write %s\n", path);
    exit(2);
  }
}

static uint32_t seed;
static uint32_t rnd(void) {
  seed ^= seed << 13;
  seed ^= seed >> 17;
  seed ^= seed << 5;
  return seed;
}
static size_t below(size_t n) {   /* 0 .. n-1 */
  return n ? rnd() % n : 0;
}

/* A place in the zip's own records: a file's header at its start, or the list and the end record at its end. */
static size_t record_place(size_t len) {
  if (below(4) == 0)
    return below(len < 80 ? len : 80);
  return len - 1 - below(len < 300 ? len : 300);
}

static size_t spoil(uint8_t *zip, size_t len, size_t whole) {
  static const uint32_t numbers[] = { 0, 1, 8, 99, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x10000, 0x7fffffff,
                                      0x80000000, 0xfffffffe, 0xffffffff };
  size_t at, n;
  if (len == 0)
    return 0;
  switch (below(9)) {
    case 0:   /* a bit, anywhere */
      zip[below(len)] ^= (uint8_t)(1u << below(8));
      break;
    case 1:   /* a byte, anywhere */
      zip[below(len)] = (uint8_t)rnd();
      break;
    case 2:   /* a byte of the records */
      zip[record_place(len)] = (uint8_t)rnd();
      break;
    case 3:   /* a number of the records: one of the list above, or the one there a little off */
    case 4: {
      at = record_place(len);
      n = below(2) ? 2 : 4;
      if (at + n > len)
        break;
      uint32_t v = 0;
      for (size_t i = 0; i < n; ++i)
        v |= (uint32_t)zip[at + i] << (8 * i);
      switch (below(4)) {
        case 0: v += 1 + (uint32_t)below(40); break;
        case 1: v -= 1 + (uint32_t)below(40); break;
        case 2: v = (uint32_t)(below(2) ? whole : len); break;
        default: v = numbers[below(sizeof numbers / sizeof numbers[0])]; break;
      }
      for (size_t i = 0; i < n; ++i)
        zip[at + i] = (uint8_t)(v >> (8 * i));
      break;
    }
    case 5:   /* cut short: anywhere, or in its last bytes */
      len = below(2) ? below(len) : len - 1 - below(len < 400 ? len : 400);
      break;
    case 6:   /* bytes added after it */
      n = 1 + below(100);
      for (size_t i = 0; i < n; ++i)
        zip[len + i] = (uint8_t)(below(4) ? rnd() : 0);
      len += n;
      break;
    case 7:   /* a piece taken out */
      at = below(len);
      n = 1 + below(64);
      if (at + n > len)
        n = len - at;
      memmove(zip + at, zip + at + n, len - at - n);
      len -= n;
      break;
    default:   /* a piece put in */
      at = record_place(len);
      n = 1 + below(64);
      memmove(zip + at + n, zip + at, len - at);
      for (size_t i = 0; i < n; ++i)
        zip[at + i] = (uint8_t)rnd();
      len += n;
      break;
  }
  return len;
}

static int unpack(const char *zip_path, const char *out_path) {
  uint8_t *image, first[16];
  size_t size, first_n = rom_source_peek(zip_path, first, sizeof first);
  const char *error = rom_source_read(zip_path, &image, &size);
  if (error) {
    printf("refused: %s\n", error);
    return 1;
  }
  if (first_n != (size < 16 ? size : 16) || memcmp(first, image, first_n) != 0) {
    printf("the first bytes asked for alone are not the image's\n");
    return 1;
  }
  save(out_path, image, size);
  printf("%u bytes\n", (unsigned)size);
  free(image);
  return 0;
}

static int damage(const char *zip_path, const char *game_path, long rounds, const char *work) {
  size_t whole, game_len;
  uint8_t *zip = load(zip_path, &whole), *game = load(game_path, &game_len);
  uint8_t *spoiled = (uint8_t *)malloc(whole + 3 * 100 + 1);
  long read_whole = 0, refused = 0, plain = 0, wrong = 0;
  for (long round = 0; round < rounds; ++round) {
    size_t len = whole;
    memcpy(spoiled, zip, whole);
    for (size_t changes = 1 + below(3); changes; --changes)
      len = spoil(spoiled, len, whole);
    save(work, spoiled, len);

    uint8_t *image = (uint8_t *)1, first[16];
    size_t size = 99, first_n = rom_source_peek(work, first, sizeof first);
    const char *error = rom_source_read(work, &image, &size);
    const char *what = NULL;
    if (len < 4 || !rom_zip_is(spoiled)) {
      /* no zip any more: a plain file, which comes back as it is (one of no bytes is refused) */
      ++plain;
      if (len == 0 ? error == NULL : (error != NULL || size != len || memcmp(image, spoiled, len) != 0))
        what = "a file that is no zip did not come back as it is";
    } else if (error) {
      ++refused;
      if (image != NULL || size != 0)
        what = "refused, but an image was left";
      else if (strstr(error, "memory"))
        what = "more memory asked for than a game can be";
    } else {
      ++read_whole;
      if (size != game_len || memcmp(image, game, game_len) != 0)
        what = "read, but not the game";
      else if (first_n != 16 || memcmp(first, game, 16) != 0)
        what = "read, but its first bytes asked for alone are not the game's";
    }
    if (what) {
      char kept[600];
      snprintf(kept, sizeof kept, "%s.wrong-%ld", work, round);
      save(kept, spoiled, len);
      printf("round %ld: %s (%s): kept as %s\n", round, what, error ? error : "no message", kept);
      ++wrong;
    }
    if (image != (uint8_t *)1)
      free(image);
  }
  printf("%ld spoiled: %ld refused, %ld still the game, %ld no zip any more; %ld wrong\n", rounds, refused,
         read_whole, plain, wrong);
  free(spoiled);
  free(game);
  free(zip);
  return wrong ? 1 : 0;
}

int main(int argc, char **argv) {
  if (argc == 4 && !strcmp(argv[1], "unpack"))
    return unpack(argv[2], argv[3]);
  if (argc == 7 && !strcmp(argv[1], "damage")) {
    seed = (uint32_t)strtoul(argv[5], NULL, 10) * 2654435761u + 1;
    if (!seed)
      seed = 1;
    return damage(argv[2], argv[3], strtol(argv[4], NULL, 10), argv[6]);
  }
  fprintf(stderr, "zip-fuzz unpack ZIP OUT | zip-fuzz damage ZIP GAME ROUNDS SEED WORK\n");
  return 2;
}
