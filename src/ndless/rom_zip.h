/* Games in zip files, as they are downloaded: "Game (USA).zip" put on the calculator as "Game (USA).zip.tns"
 * (after gpSP's nspire_zip.c, which is after PocketSNES's romzip.cpp).
 *
 * The game is the first file in the zip's list whose name ends as a game image's does (rom_source.c says which
 * endings those are; folders and anything else beside it are passed over). Stored and deflated files are read,
 * which is what zip tools write, and the image's CRC-32 is checked. Not read: encrypted files, other ways of
 * packing, zip64 and zips in several parts.
 *
 * A zip is somebody else's file. Every place and length in it is checked against the file's own length before it
 * is read from, the image's length against the most the caller allows before memory is asked for, and no more is
 * unpacked than the zip's list said there is.
 *
 * The zip's bytes come through the caller's read function: this file knows nothing of where a file lies. */
#ifndef NES_ROM_ZIP_H
#define NES_ROM_ZIP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rom_zip_file {
  void *from;                                                     /* the caller's own, handed to read */
  uint32_t size;                                                  /* the zip file's length */
  size_t (*read)(void *from, uint32_t at, void *buf, size_t n);   /* n bytes from place at: how many came */
  int (*is_game)(const char *name);                               /* does a name end as a game image's? */
} rom_zip_file;

/* Do a file's first four bytes say it is a zip? */
int rom_zip_is(const uint8_t *head);

/* The game's image, whole and checked. NULL on success: *image is then malloc'ed (the caller frees it) and *size
 * its length, at most max. Otherwise a message for the user, and *image is NULL. */
const char *rom_zip_read(const rom_zip_file *zip, size_t max, uint8_t **image, size_t *size);

/* The image's first bytes, for the list's details: how many of the n asked for came (0: none). The file's list
 * and the start of the game's packed bytes are read, not the game. */
size_t rom_zip_peek(const rom_zip_file *zip, uint8_t *buf, size_t n);

#ifdef __cplusplus
}
#endif

#endif
