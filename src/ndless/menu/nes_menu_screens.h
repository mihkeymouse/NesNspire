/* The menu's screens, drawn with the kit (nspire_ui.h): the saves' tiles, the settings' tiles, the lines under
 * GAMES and QUIT, questions, the Keys and About pages. nes_menu.c keeps what the keys do and fills in these
 * views; this only draws them. Lifted from gpSP r19's nspire_ui_screens.h: the same places, the same names, the
 * views cut down to what a NES menu shows. */
#ifndef NES_MENU_SCREENS_H
#define NES_MENU_SCREENS_H

#include "nspire_ui.h"

/* Whether the last screen drawn has a picked name too long for its place: it scrolls with picked_ms, so the
 * screen is drawn again while it does. */
extern int ui_menu_scrolls;

/* ---- SAVES: the paused game's states, the store's grid ----
 * Three by two tiles: a picture (96 x 64) and its name on one line under it, centred. First RESUME (the game as
 * it stands) and SAVE (a "+": enter saves), then each state, the newest first. The picked one is in its own
 * colours and its name is white on a black block; the others are black and white prints. More than six: the
 * grid moves a row at a time, a bar at the right edge says where. */
#define UI_TILE_W 96
#define UI_TILE_H 64
#define UI_SAVES_TILES 6

struct ui_save_tile
{
  const u16 *picture;     /* UI_TILE_W x UI_TILE_H, or NULL */
  char name[20];          /* "Slot 7", "Resume", "Save" */
  u8 action;              /* not a save: UI_SAVE_RESUME (the paused game, its picture as it stands) or
                             UI_SAVE_NEW (a "+" where a picture is: enter saves) */
  char band[48];          /* what the band says while it is picked ("SLOT 3 . 2 HOURS AGO") */
};
#define UI_SAVE_RESUME 1
#define UI_SAVE_NEW 2

struct ui_saves_view
{
  struct ui_save_tile tiles[UI_SAVES_TILES];
  int count, first, picked;     /* all of them, tiles[0]'s place among them, the picked one's */
  const char *const *keys;      /* the band's keys, pairs, NULL-ended (those that fit are said, in order) */
  const char *status;           /* what just happened, or "" */
  unsigned picked_ms;           /* a name too long scrolls */
  const char *const *tabs;      /* the top row's words */
  int tab_count, tab_on;
  int nav_focus;                /* the arrows are on the row: no tile has the block */
};

void ui_saves_draw(const struct ui_saves_view *v);

/* ---- A question or a message: a screen of its own ---- */

struct ui_dialog_view
{
  const char *title;            /* "Replace slot 3?" */
  const char *text;             /* what happens, what to do: 1-3 short lines */
  const char *first, *second;   /* answers ("No, keep it", "Replace"); second may be NULL */
  int picked;                   /* 0: first (the safe one, by default) */
};
void ui_dialog_draw(const struct ui_dialog_view *v);

/* ---- The top row with a word that has no things under it (GAMES here, QUIT): what it says ---- */

struct ui_word_view
{
  const char *const *nav;       /* the row's words */
  int nav_count, nav_on;
  const char *lines[2];         /* one or two lines in the body's middle (NULL: none) */
  const char *status;           /* the band: what just happened, or "" */
};
void ui_word_draw(const struct ui_word_view *v);

/* ---- SETTINGS: tiles three across, a name over its value ----
 * The store's grid with words where its pictures are: x 8 / 112 / 216, 96 wide; the picked one the store's
 * plate, 4 px wider either side; a value being changed is between < >. A tile that only opens something is its
 * name alone, in the tile's middle. Rows of UI_TILE_PITCH from UI_TOP; three rows (nine tiles) spread over the
 * four rows' room (UI_TILE_PITCH_FILL). */
#define UI_TILE_PITCH 45    /* a row of tiles: a tile 29 high (UI_TILE_BLOCK), 16 between */
#define UI_TILE_BLOCK 29    /* a tile: its words, the picked one's plate */
#define UI_TILE_ROWS 4      /* on the screen at once: UI_TOP to row 216 */
#define UI_TILE_PITCH_FILL 64
#define UI_TILE_BLOCK_FILL 52
#define UI_TILE_COLS 3
#define UI_TILES_MAX 12     /* four rows of three: the screen never scrolls */
#define UI_TILE_WIDE  1     /* (gpSP's: a tile that takes a row of its own; none here) */
#define UI_TILE_FIXED 2     /* (gpSP's: a tile that says something, never picked; none here) */

struct ui_tile
{
  const char *name;
  char value[24];         /* "" for a tile that only opens something */
};

struct ui_settings_view
{
  struct ui_tile tiles[UI_TILES_MAX];
  int count, picked;            /* picked -1 with the arrows on the row */
  int editing;                  /* the picked value is being changed: between < > */
  const char *help;             /* the picked tile's one sentence, or NULL */
  const char *status;           /* what just happened, or "" */
  const char *const *nav;       /* the top row's words */
  int nav_count, nav_on, nav_focus;
  unsigned picked_ms;
  const char *from, *title;     /* a page of tiles of its own (Settings > More): its header instead of the row */
  const char *name;             /* then ui_shown's word ("More:2") */
};
void ui_settings_draw(const struct ui_settings_view *v);
/* Where tile i is: its row, its column, how many columns it takes; returns the rows. */
int ui_tiles_place(const u8 *flags, int count, int cols, u8 *row, u8 *col, u8 *span);
/* The tile picked after an arrow from picked: dx -1 / 1 (left, right: the one before or after, in order, going
 * round), or dy -1 / 1 (up, down: the row above or below, the same column or the row's nearest, going round);
 * flags[i] the tiles' UI_TILE_* (count of them, in cols columns). */
int ui_tile_step(const u8 *flags, int count, int cols, int picked, int dx, int dy);

/* ---- A page that is a list, tiles over it maybe (gpSP 2.0's ui_list_page: Settings > Bluetooth, Controller) ----
 * The page's first `tiles` lines are tiles, two across (a name over its value: Bluetooth's switch and SEARCH);
 * the rest a list under them, a line each: its name at the left (one too long is cut, or scrolls while picked),
 * what it is or does at the right; a heading is a section's name, in grey, never picked. More lines than the
 * screen's scroll (`first`), a bar at the right says where. The band: what just happened, else the picked line's
 * one sentence, else its keys. */
#define UI_PAGE_LINES 24

struct ui_page_line
{
  char name[52];          /* its name, or a device's address until its name is heard */
  char kind[32];          /* what it is or does ("Controller", "Connected", "On"), or "" */
  u8 heading;             /* a section's name: never picked, up and down pass it */
};

struct ui_list_page_view
{
  const char *from, *title, *note;   /* the header: where from, the page, a note at the right (or NULL) */
  const char *name;                  /* ui_shown's word ("Bluetooth:3") */
  struct ui_page_line lines[UI_PAGE_LINES];
  int count, picked, first;          /* first: the list's first line shown (the tiles never scroll) */
  int tiles;                         /* the first `tiles` lines are tiles, two across */
  const char *const *keys;           /* the picked line's keys, pairs, NULL-ended */
  const char *status;                /* what just happened, or NULL */
  const char *help;                  /* the picked line's one sentence, or NULL */
  const char *empty;                 /* said in the body when there are no lines under the tiles */
  unsigned picked_ms;
};
void ui_list_page_draw(const struct ui_list_page_view *v);
/* The line picked after an arrow (dx left / right, dy up / down): among the tiles left and right, down from
 * them into the list, up from its first line back to them; in the list up and down, passing the headings,
 * round from the last line to the tiles. */
int ui_list_page_step(const struct ui_list_page_view *v, int picked, int dx, int dy);
/* The list's lines on the screen at once, under the tiles. */
int ui_list_page_lines(const struct ui_list_page_view *v);

/* ---- Settings > About: a label's worth each ---- */
#define UI_ABOUT_LINES UI_LINES
void ui_about_draw(const char *(*lines)[2], int count);

/* ---- Settings > Keys: what each key and button does, and the calculator's keypad with every key where it is ----
 * Left, a line each thing a key can do (the NES's buttons, then the hotkeys, then RESET KEYS): its name, its
 * keys at the right ("NO KEY" in grey). Right, the keypad of the TI-Nspire CX and CX II as it is laid out, drawn
 * in type alone: a key that does nothing is its own name in grey; a key that does something says what in black
 * ("A", "ST", an arrow); the picked line's keys are the black blocks. The controller's view (pad): its buttons
 * instead of the keys, the list the whole width, no keypad. More lines than the screen's scroll. While a key is
 * waited for (capturing), the picked line says so and the band says what for. */
struct ui_control_row
{
  const char *name;       /* "A", "Save state" */
  const char *mark;       /* its label on the key ("A", "START") */
  const char *mark_short; /* when the label doesn't fit the key ("ST") */
  u8 key, key2;           /* its keys (nes_platform.h's numbers, the keypad table's); 0 none */
  const char *key_text;   /* what the line says at its right: "ctrl", "up / 8"; NULL or "": no key */
};

struct ui_controls_view
{
  const struct ui_control_row *rows;
  int count;              /* the rows; with reset_row, a line RESET KEYS after them */
  int reset_row;
  int picked, first;      /* first: the first line shown */
  int pad;                /* the controller's view */
  const char *note;       /* the header's note ("Calculator", the controller's name), or NULL */
  int capturing;          /* the picked line waits for its key */
  const char *band;       /* the band's words (what just happened, what is waited for), or NULL: its keys */
  const char *const *keys;   /* the band's keys, pairs, NULL-ended */
};
void ui_controls_draw(const struct ui_controls_view *v);
/* The lines of the list on the screen at once. */
#define UI_CONTROLS_LINES UI_LINES

#endif
