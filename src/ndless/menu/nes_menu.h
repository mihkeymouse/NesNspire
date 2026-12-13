/* NesNspire's in-game menu: the one from the owner's gpSP port (r19), adapted to a NES emulator.
 *
 *     SETTINGS            SAVES  GAMES            QUIT
 *
 * One screen: a word in each corner and the selector between them; under it the picked word's things; a band
 * with one line at the bottom. The menu key in a game opens it on SAVES with RESUME picked.
 * src/ndless/menu/README.txt says what every key does and how to wire it in. The module touches no hardware:
 * the screen, the keys and the clock come through menu_port.h, the save states through the host's functions. */
#ifndef NES_MENU_H
#define NES_MENU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint8_t volume;        /* 0..20 */
  uint8_t screen_size;   /* 0 original, 1 fit, 2 stretch */
  uint8_t frameskip;     /* 0 auto, 1 off, 2..4 = skip 1..3 */
  uint8_t fps_counter;   /* 0 off, 1 on */
  uint8_t palette;       /* 0 default, 1 NTSC */
  uint8_t hide_edges;    /* 0 shown, 1 hidden */
  uint8_t reserved[10];
} nes_settings;
void nes_settings_defaults(nes_settings *s);          /* volume 14, stretch, auto, off, default, shown */
/* settings kept inside the program file (the selfstore scheme, its own marker "NESNSETS"); 0 = ok */
int  nes_settings_load(const char *program_path, nes_settings *s);
int  nes_settings_save(const char *program_path, const nes_settings *s);

#define NES_THUMB_W 96
#define NES_THUMB_H 64
typedef struct { int used; uint32_t time; /* seconds since 1970, 0 unknown */ const uint16_t *thumb; /* NES_THUMB_W x NES_THUMB_H RGB565, valid until the next slot_info call */ } nes_slot_info;
typedef struct {
  const char *title;                 /* the game's name */
  const char *version;               /* for ABOUT */
  const uint16_t *picture;           /* the paused game: 256 x 240 RGB565 */
  nes_settings *settings;            /* edited in place */
  int slots;                         /* how many state slots exist (up to 9) */
  int  (*slot_info)(int slot, nes_slot_info *out);                 /* 0 ok */
  int  (*slot_save)(int slot, const uint16_t *thumb);              /* thumb: NES_THUMB_W x NES_THUMB_H made by the menu from picture; 0 ok */
  int  (*slot_load)(int slot);                                     /* 0 ok */
  int  (*slot_delete)(int slot);                                   /* 0 ok */
  void (*settings_changed)(const nes_settings *s);                 /* called on every change, to apply it live */
  const char *(*keys_status)(void);                                /* optional: the KEYS tile's help line ("Controller 1: Xbox 360 pad") */
  const char *(*sound_status)(void);                               /* optional: the Volume tile's help line ("USB audio connected: 48000 Hz"); NULL or returning NULL: "Needs a USB sound adapter" */
} nes_menu_host;
enum { NES_MENU_RESUME, NES_MENU_LOADED, NES_MENU_GAMES, NES_MENU_RESET, NES_MENU_QUIT };
int nes_menu_run(const nes_menu_host *host);
/* in the game, over the picture: a short message for about 2 s ("SAVED", "SLOT 3 LOADED") and the fps readout,
 * drawn by the frontend calling these with its own 320x240 RGB565 frame */
void nes_osd_toast(uint16_t *frame320x240, const char *text);
void nes_osd_fps(uint16_t *frame320x240, int fps);

/* ---- Beside the above (nothing above depends on them) ---- */

/* ABOUT's credits: up to NES_ABOUT_CREDITS lines the host passes, each "NAME\tWHAT" (a tab between the two
 * columns; without one the line goes in the second column, under the one before). The pointers are kept, not
 * copied. Without a call ABOUT shows its own lines (NesNspire, the version, InfoNES). */
#define NES_ABOUT_CREDITS 5
void nes_menu_credits(const char *const *lines, int count);

/* The toast's clock, for a frontend that doesn't want to keep one: nes_osd_message keeps the text (63
 * characters) and when it was said; nes_osd_toast(frame, NULL) then draws it while it is up (2 s, and 70 ms a
 * character past the 14th: its reading time) and nothing afterwards. nes_osd_active: whether it is still up (a
 * picture that doesn't fill the screen has to clear the corner once when this goes back to 0).
 * nes_osd_toast(frame, text) with a text draws that text now, whatever was said. */
void nes_osd_message(const char *text);
int  nes_osd_active(void);
/* What they draw on: a black plate NES_OSD_H rows high in a corner, as wide as its words (the fps at the top
 * left, the message at the bottom left). */
#define NES_OSD_H 13

/* The paused picture as a save's picture (what the menu gives slot_save): rows 13-225 of the 256 x 240 frame, the
 * part a 4:3 television shows at 3:2, scaled to NES_THUMB_W x NES_THUMB_H. For a frontend that saves a state
 * outside the menu and wants the same picture. */
void nes_menu_thumb(uint16_t *thumb, const uint16_t *picture256x240);

#ifdef __cplusplus
}
#endif

#endif
