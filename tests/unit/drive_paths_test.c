// unit-sources: src/ndless/drive_list.c src/ndless/rom_source.c src/ndless/rom_zip.c src/ndless/dev/dev_drive.c
// unit-sources: src/ndless/dev/nspire_drive.c tests/unit/fake_usbms.c
// unit-flags: -DNSPIRE_HOST -Isrc/ndless -Isrc/ndless/dev -Ithird_party/nspire-usbms -lz
/* The USB flash drive's path rules (src/ndless/drive_list.h, nes_devices.h, rom_source.h): which path is on the
 * drive, a folder's path and the one above it, which of a drive's files are games, how a name is shown, and where
 * a game's battery save and save states lie. */
#include "unit.h"
#include <stdlib.h>
#include "drive_list.h"
#include "nes_devices.h"
#include "nspire_drive.h"
#include "rom_source.h"

/* The frontend's two ways from a game's files path to a file's (InfoNES_System_Ndless.cpp build_save_path,
 * build_related_path): the last extension replaced. */
static const char *related(const char *files_path, const char *ext) {
  static char out[256];
  strncpy(out, files_path, sizeof out - 1);
  out[sizeof out - 1] = '\0';
  char *dot = strrchr(out, '.');
  if (dot)
    strcpy(dot, ext);
  return out;
}

int main(void) {
  char out[600];

  /* ---- Which path is on the drive: gpSP's prefix, and nothing else ---- */
  CHECK_STR(DEVICES_DRIVE_ROOT, DRIVE_PREFIX);
  CHECK(devices_drive_path("usb:/"));
  CHECK(devices_drive_path("usb:/Zelda.nes"));
  CHECK(devices_drive_path("usb:/NES/A-M/Zelda.nes.tns"));
  CHECK(!devices_drive_path("usb:"));
  CHECK(!devices_drive_path("usb:Zelda.nes"));
  CHECK(!devices_drive_path("USB:/Zelda.nes"));
  CHECK(!devices_drive_path("/documents/ndless/Zelda.nes.tns"));
  CHECK(!devices_drive_path("/documents/usb:/Zelda.nes.tns"));
  CHECK(!devices_drive_path("Zelda.nes.tns"));
  CHECK(!devices_drive_path(""));
  CHECK(!devices_drive_path(NULL));

  /* ---- A folder and a name in it; the folder above; a path's last name ---- */
  CHECK(drive_path_join(out, 256, "usb:/", "NES") == 1);
  CHECK_STR(out, "usb:/NES");
  CHECK(drive_path_join(out, 256, "usb:/NES", "A-M") == 1);
  CHECK_STR(out, "usb:/NES/A-M");
  CHECK(drive_path_join(out, 256, "usb:/NES/A-M", "Zelda (USA).nes") == 1);
  CHECK_STR(out, "usb:/NES/A-M/Zelda (USA).nes");
  {
    /* what fits and what does not: 255 bytes and the end in 256 */
    char name[300];
    memset(name, 'n', sizeof name);
    name[255 - 9] = '\0';                       /* "usb:/NES/" + 246 = 255 */
    CHECK(drive_path_join(out, 256, "usb:/NES", name) == 1);
    CHECK_EQ(strlen(out), 255);
    name[255 - 9] = 'n';
    name[255 - 8] = '\0';                       /* one more */
    strcpy(out, "before");
    CHECK(drive_path_join(out, 256, "usb:/NES", name) == 0);
    CHECK_STR(out, "");
    /* into the folder's own buffer */
    char folder[256] = "usb:/NES";
    CHECK(drive_path_join(folder, sizeof folder, folder, "A-M") == 1);
    CHECK_STR(folder, "usb:/NES/A-M");
  }
  {
    char folder[256] = "usb:/NES/A-M/Deep";
    CHECK_STR(drive_path_name(folder), "Deep");
    CHECK(drive_path_up(folder) == 1);
    CHECK_STR(folder, "usb:/NES/A-M");
    CHECK(drive_path_up(folder) == 1);
    CHECK_STR(folder, "usb:/NES");
    CHECK_STR(drive_path_name(folder), "NES");
    CHECK(drive_path_up(folder) == 1);
    CHECK_STR(folder, "usb:/");
    CHECK_STR(drive_path_name(folder), "");
    CHECK(drive_path_up(folder) == 0);          /* the top has nothing above */
    CHECK_STR(folder, "usb:/");
    /* down and up again is the same folder */
    CHECK(drive_path_join(folder, sizeof folder, folder, "Crème brûlée") == 1);
    CHECK(devices_drive_path(folder));
    CHECK(drive_path_up(folder) == 1);
    CHECK_STR(folder, "usb:/");
  }

  /* ---- Which of a drive's files are games: named as on a PC or as on the calculator ---- */
  CHECK_EQ(rom_source_drive_title_len("Zelda.nes"), 5);
  CHECK_EQ(rom_source_drive_title_len("Zelda.nes.tns"), 5);
  CHECK_EQ(rom_source_drive_title_len("ZELDA.NES"), 5);
  CHECK_EQ(rom_source_drive_title_len("Zelda.Nes.TNS"), 5);
  CHECK_EQ(rom_source_drive_title_len("a.b.c (USA).nes"), 11);
  CHECK_EQ(rom_source_drive_title_len("Crème brûlée.nes"), 15);   /* bytes: UTF-8 */
  CHECK_EQ(rom_source_drive_title_len("Zelda.txt"), 0);
  CHECK_EQ(rom_source_drive_title_len("Zelda.tns"), 0);
  CHECK_EQ(rom_source_drive_title_len("Zelda.nes.srm"), 0);       /* a save is not a game */
  CHECK_EQ(rom_source_drive_title_len("Zelda.nes.st1.tns"), 0);
  CHECK_EQ(rom_source_drive_title_len("Zelda.nes.bak"), 0);
  CHECK_EQ(rom_source_drive_title_len(".nes"), 0);                /* no name at all */
  CHECK_EQ(rom_source_drive_title_len(".nes.tns"), 0);
  CHECK_EQ(rom_source_drive_title_len("nes"), 0);
  CHECK_EQ(rom_source_drive_title_len(""), 0);
  {
    char name[400];
    memset(name, 'x', sizeof name);
    strcpy(name + 251, ".nes");                 /* 255 bytes: the longest name a drive has */
    CHECK_EQ(rom_source_drive_title_len(name), 251);
    memset(name, 'x', sizeof name);
    strcpy(name + 380, ".nes");
    CHECK_EQ(rom_source_drive_title_len(name), 0);
  }
  /* (the calculator's own rule is as it was: a game there has ".tns") */
  CHECK_EQ(rom_source_title_len("Zelda.nes"), 0);
  CHECK_EQ(rom_source_title_len("Zelda.nes.tns"), 5);

  /* ---- A name as the list's ASCII font shows it ---- */
  drive_name_shown(out, sizeof out, "Zelda (USA).nes");
  CHECK_STR(out, "Zelda (USA).nes");
  drive_name_shown(out, sizeof out, "Crème brûlée");              /* two bytes a letter: one ? each */
  CHECK_STR(out, "Cr?me br?l?e");
  drive_name_shown(out, sizeof out, "ゼルダの伝説 1");              /* three bytes a letter */
  CHECK_STR(out, "?????? 1");
  drive_name_shown(out, sizeof out, "a\xF0\x9F\x8E\xAE" "b");     /* four bytes */
  CHECK_STR(out, "a?b");
  drive_name_shown(out, sizeof out, "bad\xC3");                   /* a letter cut short at the end */
  CHECK_STR(out, "bad?");
  drive_name_shown(out, sizeof out, "bad\xE3\x82z");              /* ... in the middle: each byte one ? */
  CHECK_STR(out, "bad??z");
  drive_name_shown(out, sizeof out, "\x80\xBFz\x7F\x01");         /* bytes that start no letter, controls */
  CHECK_STR(out, "??z??");
  drive_name_shown(out, 5, "Zelda (USA)");                        /* cut to the buffer */
  CHECK_STR(out, "Zeld");
  drive_name_shown(out, 1, "Zelda");
  CHECK_STR(out, "");
  {
    drive_row row = { "Zelda_II.The.Adventure (USA).nes", 0 };
    drive_row_shown(out, sizeof out, &row);
    CHECK_STR(out, "Zelda II The Adventure (USA)");
    row.name = "Zelda_II.nes.tns";
    drive_row_shown(out, sizeof out, &row);
    CHECK_STR(out, "Zelda II");
    row.name = "Crème.nes";
    drive_row_shown(out, sizeof out, &row);
    CHECK_STR(out, "Cr?me");
    row.name = "NES_Games.v2";                  /* a folder keeps its name, and gets a slash */
    row.is_dir = 1;
    drive_row_shown(out, sizeof out, &row);
    CHECK_STR(out, "NES_Games.v2/");
    row.name = "Games.nes";                     /* a folder named like a game is a folder */
    drive_row_shown(out, sizeof out, &row);
    CHECK_STR(out, "Games.nes/");
    drive_row_shown(out, 4, &row);
    CHECK_STR(out, "Gam");
  }

  /* ---- Where a game's own files lie ---- */
  /* on the calculator: named after the game's own path, as ever */
  CHECK(game_files_path(out, 256, "/documents/ndless", "/documents/ndless/Zelda.nes.tns") == 1);
  CHECK_STR(out, "/documents/ndless/Zelda.nes.tns");
  CHECK_STR(related(out, ".srm"), "/documents/ndless/Zelda.nes.srm");
  CHECK(game_files_path(out, 256, "/documents/ndless", "/documents/games/Zelda.nes.tns") == 1);
  CHECK_STR(out, "/documents/games/Zelda.nes.tns");
  /* on the drive: beside the program, under the name the calculator's copy has; never on the drive */
  CHECK(game_files_path(out, 256, "/documents/ndless", "usb:/NES/A-M/Zelda (USA).nes") == 1);
  CHECK_STR(out, "/documents/ndless/Zelda (USA).nes.tns");
  CHECK(!devices_drive_path(out));
  CHECK_STR(related(out, ".srm"), "/documents/ndless/Zelda (USA).nes.srm");
  CHECK_STR(related(out, ".st1.tns"), "/documents/ndless/Zelda (USA).nes.st1.tns");
  CHECK_STR(related(out, ".st9.tns"), "/documents/ndless/Zelda (USA).nes.st9.tns");
  /* the drive's game named with .tns, in any folder of the drive, and the calculator's copy: one save */
  {
    char a[256], b[256], c[256], d[256];
    CHECK(game_files_path(a, sizeof a, "/documents/ndless", "usb:/Zelda (USA).nes") == 1);
    CHECK(game_files_path(b, sizeof b, "/documents/ndless", "usb:/Zelda (USA).nes.tns") == 1);
    CHECK(game_files_path(c, sizeof c, "/documents/ndless", "usb:/NES/Zelda (USA).nes.TNS") == 1);
    CHECK(game_files_path(d, sizeof d, "/documents/ndless", "/documents/ndless/Zelda (USA).nes.tns") == 1);
    CHECK_STR(a, d);
    CHECK_STR(b, d);
    CHECK_STR(c, d);
  }
  /* a name the calculator may not hold as it is: ASCII, with a sum of the real name */
  {
    char a[256], b[256], c[256];
    CHECK(game_files_path(a, sizeof a, "/documents/ndless", "usb:/NES/Crème brûlée.nes") == 1);
    CHECK_EQ(strncmp(a, "/documents/ndless/Cr_me br_l_e.nes-", 35), 0);
    CHECK_EQ(strlen(a), 35 + 8 + 4);
    CHECK_STR(a + strlen(a) - 4, ".tns");
    for (const char *p = a; *p; ++p)
      CHECK(*p >= 32 && *p < 127);
    /* the same game named with .tns: the same files */
    CHECK(game_files_path(b, sizeof b, "/documents/ndless", "usb:/Crème brûlée.nes.tns") == 1);
    CHECK_STR(a, b);
    /* another name that comes out the same in ASCII: other files */
    CHECK(game_files_path(c, sizeof c, "/documents/ndless", "usb:/NES/Crême brülée.nes") == 1);
    CHECK_EQ(strncmp(c, "/documents/ndless/Cr_me br_l_e.nes-", 35), 0);
    CHECK(strcmp(a, c) != 0);
    /* and the plain name itself is a third */
    CHECK(game_files_path(c, sizeof c, "/documents/ndless", "usb:/NES/Cr_me br_l_e.nes") == 1);
    CHECK_STR(c, "/documents/ndless/Cr_me br_l_e.nes.tns");
    CHECK(strcmp(a, c) != 0);
    /* letters of three bytes: one _ each */
    CHECK(game_files_path(c, sizeof c, "/documents/ndless", "usb:/ゼルダ.nes") == 1);
    CHECK_EQ(strncmp(c, "/documents/ndless/___.nes-", 26), 0);
    /* the characters no file name has on a PC or the calculator (exFAT and FAT do not store them either; a
     * drive that does is damaged, and its name still becomes a file's) */
    CHECK(game_files_path(c, sizeof c, "/documents/ndless", "usb:/NES/What?:<x>|\"*\\.nes") == 1);
    CHECK_EQ(strncmp(c, "/documents/ndless/What___x_____.nes-", 36), 0);
    CHECK(strchr(c + 18, '/') == NULL);
    CHECK(game_files_path(c, sizeof c, "/documents/ndless", "usb:/NES/Tab\there.nes") == 1);
    CHECK_EQ(strncmp(c, "/documents/ndless/Tab_here.nes-", 31), 0);
  }
  /* a name too long for the frontend's 256-byte paths: cut, with the sum; every file made from it fits */
  {
    char game[600], other[600], a[256], b[256];
    char name[256];
    memset(name, 'L', 251);
    strcpy(name + 251, ".nes");                 /* 255 bytes */
    snprintf(game, sizeof game, "usb:/%s", name);
    CHECK(game_files_path(a, sizeof a, "/documents/ndless", game) == 1);
    CHECK_EQ(strlen(a), 255 - 4);               /* ".st9.tns" for ".tns" is four more: 255 */
    CHECK_EQ(strlen(related(a, ".st9.tns")), 255);
    CHECK_STR(related(a, ".st9.tns") + 247, ".st9.tns");
    CHECK_EQ(strncmp(a, "/documents/ndless/LLLL", 22), 0);
    CHECK_STR(a + strlen(a) - 4, ".tns");
    CHECK(a[strlen(a) - 13] == '-');
    /* a second long name that differs only at its end: other files */
    name[250] = 'M';
    snprintf(other, sizeof other, "usb:/%s", name);
    CHECK(game_files_path(b, sizeof b, "/documents/ndless", other) == 1);
    CHECK_EQ(strlen(b), strlen(a));
    CHECK(strcmp(a, b) != 0);
    /* a name that just fits is kept as it is */
    memset(name, 'F', sizeof name);
    strcpy(name + (255 - 18 - 8 - 4), ".nes");  /* dir 17 + '/' + name + ".st9.tns" = 255 */
    snprintf(game, sizeof game, "usb:/%s", name);
    CHECK(game_files_path(a, sizeof a, "/documents/ndless", game) == 1);
    CHECK_EQ(strlen(a), 251);
    CHECK(strchr(a + 18, '-') == NULL);
    CHECK_EQ(strlen(related(a, ".st9.tns")), 255);
  }
  /* no room beside the program for any name: said, and nothing made */
  {
    char dir[300];
    memset(dir, 'd', sizeof dir);
    dir[0] = '/';
    dir[240] = '\0';
    strcpy(out, "before");
    CHECK(game_files_path(out, 256, dir, "usb:/Crème.nes") == 0);
    CHECK_STR(out, "");
    dir[200] = '\0';                            /* room for a cut name */
    CHECK(game_files_path(out, 256, dir, "usb:/Crème.nes") == 1);
    CHECK(strlen(out) <= 251);
    CHECK(game_files_path(out, 10, "/documents/ndless", "usb:/Zelda.nes") == 0);
    CHECK_STR(out, "");
    CHECK(game_files_path(out, 10, "/d", "/documents/ndless/Zelda.nes.tns") == 0);   /* a calculator path cut: no */
  }

  return unit_done();
}
