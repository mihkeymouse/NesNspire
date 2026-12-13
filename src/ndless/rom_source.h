/* Where a game's file comes from and what is in it.
 *
 * The frontend knows a game by one path. Whatever that path names (a .nes file beside the program, or one on the
 * USB flash drive: a path that starts with "usb:/", nes_devices.h), the
 * game's image, the bytes of the .nes file itself, is read whole into memory here and handed to the core
 * (src/InfoNES_RomFile.h, InfoNES_ReadRomImage). The list of games asks the same file for its name and its first
 * bytes. Every kind of file a game can be in, and every place it can lie, is added in rom_source.c and nowhere
 * else. */
/* A game can also lie in a zip file, as it was downloaded: "Game (USA).zip" as "Game (USA).zip.tns", a game to the
 * list by that name, its title what stands before ".zip.tns". The image is then the first file in the zip that is
 * named as a game image (rom_zip.h reads it, through this file's raw_* functions like everything else). Whether a
 * file is a zip, its first bytes say, not its name. */
#ifndef NES_ROM_SOURCE_H
#define NES_ROM_SOURCE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Is a file of this name a game's? The length of the name without what marks it as one (".nes.tns"), which is
 * the game's title as the file has it; 0 if it is not. */
size_t rom_source_title_len(const char *file_name);

/* The same question for a file on the USB flash drive, where a game's file is named as on a PC ("Zelda.nes") or
 * as on the calculator ("Zelda.nes.tns"). */
size_t rom_source_drive_title_len(const char *file_name);

/* The game's image, whole. NULL on success: *image is then malloc'ed (the caller frees it) and *size its length.
 * Otherwise a message for the user, and *image is NULL. */
const char *rom_source_read(const char *path, uint8_t **image, size_t *size);

/* The image's first bytes, for the list's details: how many of the n asked for were there (0: none). */
size_t rom_source_peek(const char *path, uint8_t *buf, size_t n);

#ifdef __cplusplus
}
#endif

#endif
