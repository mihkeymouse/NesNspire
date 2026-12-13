/* The USB flash drive in the game list: a folder's rows, the paths on the drive, and where a game's own files
 * lie. The drive itself is nes_devices.h's (devices_drive_*); which files are games is rom_source.h's. Nothing
 * here draws or reads a key: the list (InfoNES_System_Ndless.cpp) does, and the PC's unit tests call these
 * (tests/unit/drive_list_test.c, drive_paths_test.c). */
#ifndef NES_DRIVE_LIST_H
#define NES_DRIVE_LIST_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- A folder's rows: its folders first, then its games, each kind by name whatever the case of its letters
 * (gpSP's drive page). One folder is held at a time. ---- */
/* gpSP's bound (nspire_drive_list): a folder with more folders and games than this is not shown cut short. */
#define DRIVE_LIST_MAX 4096
typedef struct {
  const char *name;   /* as the drive has it (UTF-8) */
  int is_dir;
} drive_row;
/* Reads a folder ("usb:/" is the drive's top, "usb:/NES/A-M" a folder). NULL: its rows are held; otherwise a line
 * for the user, and no rows are held. */
const char *drive_list_read(const char *folder);
int drive_list_count(void);
int drive_list_games(void);                     /* the rows that are games */
const drive_row *drive_list_row(int index);     /* NULL outside 0 .. count - 1 */
int drive_list_find(const char *name);          /* the row of that name, or -1 */
void drive_list_free(void);

/* ---- Paths on the drive ---- */
/* folder and a name in it as one path: "usb:/" + "NES" is "usb:/NES", "usb:/NES" + "Zelda.nes" is
 * "usb:/NES/Zelda.nes". 1, or 0 when it does not fit in size (out is then empty). */
int drive_path_join(char *out, size_t size, const char *folder, const char *name);
/* The folder above, in place: "usb:/NES/A-M" becomes "usb:/NES", "usb:/NES" becomes "usb:/". 1, or 0 for the
 * drive's top (left as it is). */
int drive_path_up(char *folder);
/* The last name of a path: "A-M" of "usb:/NES/A-M", "" of "usb:/". */
const char *drive_path_name(const char *path);
/* A name for the list's font, which has ASCII only: each character outside it as one '?'. */
void drive_name_shown(char *out, size_t size, const char *name);
/* A row as the list shows it: a folder's name and "/"; a game's title, which is its file's name without what
 * marks it as a game, '_' and '.' as spaces (the calculator's games are shown so). */
void drive_row_shown(char *out, size_t size, const drive_row *row);

/* ---- Where a game's own files lie (its battery save, its save states) ----
 * The frontend names them after one path, the game's file's: NAME.nes.tns gives NAME.nes.srm and
 * NAME.nes.st1.tns beside it. For a game on the calculator that path is the game's own. A game on the USB drive
 * keeps them on the calculator, beside the program, under the name its copy there would have: "usb:/NES/Zelda.nes"
 * gives <program's folder>/Zelda.nes.tns, so the drive's game and a copy on the calculator share one save and
 * one set of states (gpSP: docs/usb-drive.txt), and nothing is written to the drive.
 *
 * A drive's name the calculator may not hold as it is gets one it can hold: every character outside printable
 * ASCII, and the ones no file name on the calculator or a PC has (\ / : * ? " < > |), becomes '_'; a name too
 * long for the frontend's 256-byte paths is cut; and either way eight hex digits of a sum of the whole name
 * follow it ("Pok_mon.nes-9f3a61c2.tns"), so two such games keep their saves apart.
 *
 * 1, or 0 when no name fits in size (the program's folder alone fills it): out is then empty. The result leaves
 * room in size for the longest name made from it (".st9.tns" for ".tns"). */
int game_files_path(char *out, size_t size, const char *program_dir, const char *game_path);

#ifdef __cplusplus
}
#endif

#endif
