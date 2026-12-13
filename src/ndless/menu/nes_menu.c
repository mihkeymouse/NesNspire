/* NesNspire's in-game menu: what the keys do (nes_menu.h; the screens are nes_menu_screens.c's, the kit
 * nspire_ui.c's). The structure and the keys are gpSP r19's with a game paused (its docs/ui/r19.txt, its gui.c
 * and nspire_save_manager.c), with what a NES emulator has no use for left out:
 *
 *     SETTINGS            SAVES  GAMES            QUIT          (words 0-3)
 *
 * The arrows are either ON THE TOP ROW or IN THE BODY under the picked word. One black block on the screen says
 * where. On the row: left / right the word before / after, going round; down or enter into the body (SAVES,
 * SETTINGS), or does the word (GAMES: enter or down leaves for the frontend's game picker; QUIT: enter quits);
 * esc or menu back to the game. In the body: up from the first row of items back to the row; esc or menu from
 * SAVES back to the game at once, from SETTINGS to the row.
 *
 * What the PC tests see (ui_shown): "main:N" with the arrows on the row (N the word), "saves:K" in SAVES' tiles
 * (RESUME 0, SAVE 1, then the states), "Settings:K" in the settings' tiles, "dialog:K" on a question, "keys:K"
 * and "About:0" on the two pages. */

#include "nes_menu.h"
#include "menu_port.h"
#include "nes_menu_screens.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK_HZ 32768u
#define FRAME_TICKS (TICK_HZ / 60)

/* ---- The keys (gpSP's get_gui_input) ---- */

enum { A_NONE, A_UP, A_DOWN, A_LEFT, A_RIGHT, A_SELECT, A_BACK, A_EXIT, A_CLEAR };

static int held_direction;
static uint32_t repeat_at, frame_at;
/* A key that was down when the menu opened (the menu key itself, a button of the game's) does nothing until it
 * has been let go. */
static uint8_t stale[MK_COUNT];

static void keys_poll(void)
{
  int k;
  menu_port_poll();
  for (k = 0; k < MK_COUNT; k++)
    if (stale[k] && !menu_port_down(k))
      stale[k] = 0;
}

static int key_pressed(int k)
{
  return !stale[k] && menu_port_pressed(k);
}

static int key_down(int k)
{
  return !stale[k] && menu_port_down(k);
}

static int any_key_down(void)
{
  int k;
  for (k = 0; k < MK_COUNT; k++)
    if (menu_port_down(k))
      return 1;
  return 0;
}

/* Arrows move and repeat while held: after 0.4 s, 15 times a second. enter does, esc goes back, and so does the
 * key on the NES's B (shift): gpSP's rule, "the keys on A and B are enter and esc too" (A's, ctrl, is the
 * port's to give as MK_ENTER). */
static int get_input(void)
{
  int direction = A_NONE;
  uint32_t now;

  keys_poll();
  if (key_pressed(MK_ENTER))
    return A_SELECT;
  if (key_pressed(MK_ESC) || key_pressed(MK_SHIFT))
    return A_BACK;
  if (key_pressed(MK_MENU))
    return A_EXIT;
  if (key_pressed(MK_DEL))
    return A_CLEAR;

  if (key_down(MK_UP))
    direction = A_UP;
  else if (key_down(MK_DOWN))
    direction = A_DOWN;
  else if (key_down(MK_RIGHT))
    direction = A_RIGHT;
  else if (key_down(MK_LEFT))
    direction = A_LEFT;

  now = menu_port_ticks();
  if (direction != held_direction)
  {
    held_direction = direction;
    repeat_at = now + TICK_HZ * 2 / 5;
    return direction;
  }
  if (direction != A_NONE && (int32_t)(now - repeat_at) >= 0)
  {
    repeat_at = now + TICK_HZ / 15;
    return direction;
  }
  return A_NONE;
}

/* A frame's wait (gpSP's update_at_vblank): the menu looks at the keys sixty times a second. */
static void wait_frame(void)
{
  uint32_t now = menu_port_ticks();
  frame_at += FRAME_TICKS;
  if ((int32_t)(frame_at - now) <= 0 || (int32_t)(frame_at - now) > (int32_t)(4 * FRAME_TICKS))
    frame_at = now + FRAME_TICKS;   /* (late, or the first one: a frame from now) */
  menu_port_wait_until(frame_at);
}

static unsigned ms_since(uint32_t then)
{
  uint32_t d = menu_port_ticks() - then;
  return (unsigned)(d / TICK_HZ * 1000u + d % TICK_HZ * 1000u / TICK_HZ);
}

/* ---- Questions and messages (gpSP's nspire_dialog.c) ----
 * A screen of their own; the safe answer picked first. An answer is taken only once every key that was down when
 * the question came (the D or the enter that asked it) has been let go. Returns the answer (0, 1), -1 for esc. */
static int ask_view(struct ui_dialog_view *d)
{
  int redraw = 1, armed = 0;

  for (;;)
  {
    int a;
    if (redraw)
      ui_dialog_draw(d);
    redraw = 0;
    wait_frame();
    a = get_input();
    if (!any_key_down())
      armed = 1;
    if (a == A_NONE || (a == A_SELECT && !armed))
      continue;
    redraw = 1;
    if (d->second && (a == A_LEFT || a == A_RIGHT || a == A_UP || a == A_DOWN))
      d->picked ^= 1;
    else if (a == A_SELECT)
      return d->picked;
    else if (a == A_BACK || a == A_EXIT)
      return -1;
  }
}

/* A question: 1 when the second answer (the one that does it) was picked. */
static int ask(const char *title, const char *text, const char *keep, const char *act)
{
  struct ui_dialog_view d;
  d.title = title;
  d.text = text;
  d.first = keep;
  d.second = act;
  d.picked = 0;
  return ask_view(&d) == 1;
}

static void tell(const char *title, const char *text)
{
  struct ui_dialog_view d;
  d.title = title;
  d.text = text;
  d.first = "OK";
  d.second = NULL;
  d.picked = 0;
  ask_view(&d);
}

/* ---- The menu's state ---- */

enum { WORD_SETTINGS, WORD_SAVES, WORD_GAMES, WORD_QUIT, WORDS };
static const char *const nav_names[WORDS] = { "Settings", "Saves", "Games", "Quit" };

static const nes_menu_host *host;
static int word, on_row;
static char status[64];           /* what just happened: the band says it until the next key */
static uint32_t moved_at;         /* when the picked thing last changed (a name too long scrolls from then) */

/* ---- SAVES: Resume, Save, then the states, the newest first ---- */

#define SLOTS_MAX 32              /* (the host says how many there are: nine, as NesNspire has them) */
#define TILE_RESUME 0
#define TILE_SAVE 1
#define TILE_STATES 2
#define THUMB_PIXELS (NES_THUMB_W * NES_THUMB_H)

static struct
{
  int slot;
  uint32_t time;
  uint8_t has_picture;
} states[SLOTS_MAX];
static int state_count, slot_count;
static int saves_picked, saves_top;
static uint16_t resume_thumb[THUMB_PIXELS];   /* the paused game as a tile, and as a new save's picture */
/* The states' pictures, copied as the host gives them (its pointer is good until its next slot_info). Taken from
 * the heap while the menu is open, given back when it is left (as gpSP's are); without memory the states' tiles
 * show no pictures. */
static uint16_t *thumbs;

void nes_menu_thumb(uint16_t *thumb, const uint16_t *picture)
{
  /* 256 x 240 is drawn 4:3 by a television; a tile is 3:2: the whole width and the middle 213 lines (the 13 and
   * 14 lost at the top and bottom are mostly the 8 a television never showed) */
  ui_scale(thumb, NES_THUMB_W, NES_THUMB_H, picture + 13 * 256, 256, 213, 256);
}

static int slot_used(int slot)
{
  int i;
  for (i = 0; i < state_count; i++)
    if (states[i].slot == slot)
      return 1;
  return 0;
}

/* The states as they are now: asked of the host, the newest first (by when they were saved; the ones whose time
 * isn't known last; then from the highest slot). */
static void states_read(void)
{
  int slot, i;

  state_count = 0;
  for (slot = 0; slot < slot_count && host->slot_info; slot++)
  {
    nes_slot_info info;
    memset(&info, 0, sizeof(info));
    if (host->slot_info(slot, &info) != 0 || !info.used)
      continue;
    for (i = state_count; i > 0 && (states[i - 1].time < info.time ||
                                    (states[i - 1].time == info.time && states[i - 1].slot < slot)); i--)
      states[i] = states[i - 1];
    states[i].slot = slot;
    states[i].time = info.time;
    states[i].has_picture = info.thumb != NULL;
    if (thumbs && info.thumb)
      memcpy(thumbs + slot * THUMB_PIXELS, info.thumb, THUMB_PIXELS * sizeof(uint16_t));
    state_count++;
  }
  if (saves_picked >= TILE_STATES + state_count)
    saves_picked = TILE_STATES + state_count - 1;
}

/* The slot Save saves to: the first free one; -1 when every slot holds a save. */
static int save_target(void)
{
  int slot;
  for (slot = 0; slot < slot_count; slot++)
    if (!slot_used(slot))
      return slot;
  return -1;
}

/* A state's picture for its tile (NULL: none). */
static const uint16_t *state_picture(int i)
{
  return thumbs && states[i].has_picture ? thumbs + states[i].slot * THUMB_PIXELS : NULL;
}

static void saves_draw(void)
{
  static const char *const state_keys[] = { "S", "Save", "D", "Delete", NULL };
  /* (static: 500 bytes that needn't be on the stack; one menu is open at a time) */
  static struct ui_saves_view v;
  int count = TILE_STATES + state_count, r;

  if (saves_picked < saves_top)
    saves_top = saves_picked / 3 * 3;
  if (saves_picked >= saves_top + UI_SAVES_TILES)
    saves_top = saves_picked / 3 * 3 - (UI_SAVES_TILES - 3);

  memset(&v, 0, sizeof(v));
  v.tabs = nav_names;
  v.tab_count = WORDS;
  v.tab_on = WORD_SAVES;
  v.nav_focus = on_row;
  v.count = count;
  v.first = saves_top;
  v.picked = saves_picked;
  v.status = status;
  v.picked_ms = ms_since(moved_at);
  v.keys = saves_picked >= TILE_STATES ? state_keys : NULL;
  for (r = 0; r < UI_SAVES_TILES && saves_top + r < count; r++)
  {
    struct ui_save_tile *t = &v.tiles[r];
    int k = saves_top + r;
    if (k == TILE_RESUME)
    {
      t->action = UI_SAVE_RESUME;
      t->picture = resume_thumb;
      snprintf(t->name, sizeof(t->name), "Resume");
      snprintf(t->band, sizeof(t->band), "%.47s", host->title ? host->title : "");
    }
    else if (k == TILE_SAVE)
    {
      int to = save_target();
      t->action = UI_SAVE_NEW;
      snprintf(t->name, sizeof(t->name), "Save");
      if (to >= 0)
        snprintf(t->band, sizeof(t->band), "To slot %d", to + 1);
      else if (state_count)
        snprintf(t->band, sizeof(t->band), "No free slot: over slot %d, the oldest", states[state_count - 1].slot + 1);
      else
        snprintf(t->band, sizeof(t->band), "No save slots");
    }
    else
    {
      char ago[24];
      int i = k - TILE_STATES;
      t->picture = state_picture(i);
      snprintf(t->name, sizeof(t->name), "Slot %d", states[i].slot + 1);
      ui_when((long)states[i].time, (long)menu_port_time(), 0, ago, sizeof(ago));
      snprintf(t->band, sizeof(t->band), "Slot %d%s%s", states[i].slot + 1, ago[0] ? " " UI_DOT " " : "", ago);
    }
  }
  ui_saves_draw(&v);
}

/* Saves the paused game to slot: 1 when it is saved. */
static int save_to(int slot)
{
  if (slot >= 0 && host->slot_save && host->slot_save(slot, resume_thumb) == 0)
    return 1;
  tell("Couldn't save", "The save wasn't written. The calculator may be full: delete a file, then try again.");
  states_read();
  return 0;
}

/* enter on SAVE (and S on RESUME or SAVE): to a new slot; with every slot used, over the oldest, asked first.
 * 1 when it is saved. */
static int save_new(void)
{
  char title[32], text[120];
  int to = save_target();

  if (to >= 0)
    return save_to(to);
  if (!state_count)
  {
    snprintf(status, sizeof(status), "No save slots.");
    return 0;
  }
  to = states[state_count - 1].slot;
  snprintf(title, sizeof(title), "Replace slot %d?", to + 1);
  snprintf(text, sizeof(text), "Every slot is used. The oldest save, slot %d, is lost. You can't undo this.", to + 1);
  return ask(title, text, "No, keep it", "Replace") && save_to(to);
}

/* S on a state: saved over it, asked first. */
static int save_over(int slot)
{
  char title[32], text[80];
  snprintf(title, sizeof(title), "Replace slot %d?", slot + 1);
  snprintf(text, sizeof(text), "The save in slot %d is lost. You can't undo this.", slot + 1);
  return ask(title, text, "No, keep it", "Replace") && save_to(slot);
}

/* D or del on a state: deleted, asked first; the arrows stay where they were. */
static void delete_state(int slot)
{
  char title[32];
  snprintf(title, sizeof(title), "Delete slot %d?", slot + 1);
  if (!ask(title, "It is gone for good. You can't undo this.", "No, keep it", "Delete"))
  {
    snprintf(status, sizeof(status), "Nothing deleted.");
    return;
  }
  if (host->slot_delete && host->slot_delete(slot) == 0)
    snprintf(status, sizeof(status), "Deleted slot %d.", slot + 1);
  else
    snprintf(status, sizeof(status), "Slot %d couldn't be deleted.", slot + 1);
  states_read();
}

/* A key in SAVES' tiles. Returns a result of the menu's (NES_MENU_*), or -1: the menu goes on. */
static int saves_key(int a)
{
  int count = TILE_STATES + state_count, was = saves_picked;
  int on_state = saves_picked >= TILE_STATES;
  int slot = on_state ? states[saves_picked - TILE_STATES].slot : -1;

  /* esc or the menu key: back to the game at once (it is the paused menu's first screen: menu, then menu or esc
   * again, resumes) */
  if (a == A_BACK || a == A_EXIT)
    return NES_MENU_RESUME;
  /* the arrows: left and right stop at the row's ends, nothing goes round; up from the first row is the top row */
  if (a == A_RIGHT && saves_picked + 1 < count && saves_picked % 3 < 2)
    saves_picked++;
  else if (a == A_LEFT && saves_picked % 3 > 0)
    saves_picked--;
  else if (a == A_DOWN && saves_picked / 3 < (count - 1) / 3)
    saves_picked = saves_picked + 3 < count ? saves_picked + 3 : count - 1;
  else if (a == A_UP && saves_picked >= 3)
    saves_picked -= 3;
  else if (a == A_UP)
    on_row = 1;
  else if (a == A_SELECT && saves_picked == TILE_RESUME)
    return NES_MENU_RESUME;
  else if (!on_state && (a == A_SELECT || key_pressed(MK_S)))
  {
    /* Save (S on Resume: as Save): to a new slot, and back to the game */
    if (save_new())
      return NES_MENU_RESUME;
  }
  else if (a == A_SELECT)
  {
    if (host->slot_load && host->slot_load(slot) == 0)
      return NES_MENU_LOADED;
    tell("That save can't be loaded", "The save is damaged, or it is another game's. The game goes on.");
    states_read();
  }
  else if (key_pressed(MK_S))
  {
    if (save_over(slot))
      return NES_MENU_RESUME;
  }
  else if (a == A_CLEAR || key_pressed(MK_D))
  {
    if (on_state)
      delete_state(slot);
  }
  if (saves_picked != was)
    moved_at = menu_port_ticks();
  return -1;
}

/* ---- SETTINGS: tiles three across, a name over its value (gpSP 2.0's docs/ui/r19.txt, section 3) ----
 * A setting with up to four values: enter is the next value (one press: no edit state). A range (more than
 * four): enter puts the value between < >, left / right change it (stopping at the ends), enter keeps it, esc
 * puts it back. A tile that only opens something is its name alone. As gpSP 2.0 has them: the settings changed
 * most and the pages (KEYS, CONTROLLER, BLUETOOTH) on Settings itself, the rest on a page behind its last tile,
 * MORE. Neither scrolls. */

enum { SET_DISK, SET_VOLUME, SET_SCREEN, SET_FPS, SET_PALETTE, SET_KEYS, SET_CONTROLLER, SET_BLUETOOTH, SET_MORE,
       SET_FRAMESKIP, SET_EDGES, SET_MODE, SET_FF, SET_RESET, SET_ABOUT, SETS };
enum { PAGE_SETTINGS, PAGE_MORE };
#define TILES_LEAVE (-2)   /* (tiles_key: esc on MORE's tiles, back to Settings) */

static const struct
{
  const char *name;
  uint8_t values;         /* how many values it has; 0: it opens something */
  uint8_t page;           /* Settings itself, or MORE */
} sets[SETS] = {
  { "Disk", 0, PAGE_SETTINGS }, { "Volume", 21, PAGE_SETTINGS }, { "Screen size", 3, PAGE_SETTINGS },
  { "FPS counter", 2, PAGE_SETTINGS }, { "Palette", 2, PAGE_SETTINGS }, { "Keys", 0, PAGE_SETTINGS },
  { "Controller", 0, PAGE_SETTINGS }, { "Bluetooth", 0, PAGE_SETTINGS }, { "More", 0, PAGE_SETTINGS },
  { "Frameskip", 5, PAGE_MORE }, { "Edges", 2, PAGE_MORE }, { "Screen mode", 2, PAGE_MORE },
  { "Fast forward", 2, PAGE_MORE }, { "Reset game", 0, PAGE_MORE }, { "About", 0, PAGE_MORE },
};

/* (the Disk tile only for a Disk System game, the Bluetooth tile only with a host that has Bluetooth, the Screen
 * mode tile only on a calculator with the fast screen. A tile's place among those shown is not its number: set_at
 * gives the number.) */
static int set_shown(int page, int i)
{
  if (sets[i].page != page)
    return 0;
  return i == SET_DISK ? host && host->disk_sides > 0 && host->disk_side && host->disk_insert :
         i == SET_BLUETOOTH ? host && host->bluetooth != NULL : i == SET_MODE ? host && host->fast_screen : 1;
}
static int set_count(int page)
{
  int i, n = 0;
  for (i = 0; i < SETS; i++)
    n += set_shown(page, i);
  return n;
}
static int set_at(int page, int place)
{
  int i;
  for (i = 0; i < SETS; i++)
    if (set_shown(page, i) && place-- == 0)
      return i;
  return page == PAGE_MORE ? SET_FRAMESKIP : SET_VOLUME;
}
#define CYCLE_MAX 4

static int set_picked, more_picked, editing;
static uint8_t edit_from;

static uint8_t *set_value(int i)
{
  nes_settings *s = host->settings;
  switch (i)
  {
    case SET_VOLUME: return &s->volume;
    case SET_SCREEN: return &s->screen_size;
    case SET_FRAMESKIP: return &s->frameskip;
    case SET_FPS: return &s->fps_counter;
    case SET_PALETTE: return &s->palette;
    case SET_EDGES: return &s->hide_edges;
    case SET_MODE: return &s->full_colour;
    case SET_FF: return &s->ff_hold;
    default: return NULL;
  }
}

static const char *bt_summary(void);

/* The Disk tile's value: the side in the drive, "Side A" or "Side B"; a game on more than two sides (more than one
 * disk, two sides each) "Disk 2 side A"; "No disk" when the drive is empty. */
static void disk_text(int side, char *out, size_t size)
{
  if (side < 0)
    snprintf(out, size, "No disk");
  else if (host->disk_sides <= 2)
    snprintf(out, size, "Side %c", 'A' + side);
  else
    snprintf(out, size, "Disk %d side %c", side / 2 + 1, 'A' + side % 2);
}

static void set_text(int i, char *out, size_t size)
{
  static const char *const screen[3] = { "Original", "Fit", "Stretch" };
  const uint8_t *p = set_value(i);
  int v = p ? *p : 0;

  out[0] = 0;
  if (i == SET_BLUETOOTH)
    snprintf(out, size, "%s", bt_summary());   /* (it opens its page, and says how things stand) */
  if (i == SET_DISK)
    disk_text(host->disk_side(), out, size);
  if (!p)
    return;
  if (v >= sets[i].values)
    v = sets[i].values - 1;
  switch (i)
  {
    case SET_VOLUME: snprintf(out, size, "%d/20", v); break;
    case SET_SCREEN: snprintf(out, size, "%s", screen[v]); break;
    case SET_FRAMESKIP:
      if (v < 2)
        snprintf(out, size, "%s", v ? "Off" : "Auto");
      else
        snprintf(out, size, "%d", v - 1);
      break;
    case SET_FPS: snprintf(out, size, "%s", v ? "On" : "Off"); break;
    case SET_PALETTE: snprintf(out, size, "%s", v ? "NTSC" : "Default"); break;
    case SET_EDGES: snprintf(out, size, "%s", v ? "Hidden" : "Shown"); break;
    case SET_MODE: snprintf(out, size, "%s", v ? "16-bit" : "Fast"); break;
    case SET_FF: snprintf(out, size, "%s", v ? "Hold" : "Toggle"); break;
  }
}

/* The band: the picked tile's one sentence, where its name and value can't say what it does. */
static const char *set_help(int i)
{
  static const char *const screen[3] = { "The NES's own pixels, with a border.", "The NES's true 4:3 shape. Bars at the sides.",
                                         "Fills the screen. A little wider." };
  static const char *const skip[5] = { "Skips frames only when the game runs slow.", "Every frame is drawn.",
                                       "Every 2nd frame is drawn.", "Every 3rd frame is drawn.",
                                       "Every 4th frame is drawn." };
  const uint8_t *p = set_value(i);
  int v = p ? *p : 0;

  switch (i)
  {
    case SET_VOLUME: return host && host->sound_status && host->sound_status() ? host->sound_status() : "Needs a USB sound adapter";
    case SET_SCREEN: return screen[v < 3 ? v : 2];
    case SET_FRAMESKIP: return skip[v < 5 ? v : 0];
    case SET_PALETTE: return v ? "The colours of an NTSC television." : "InfoNES's own colours.";
    case SET_EDGES: return v ? "Hides the top and bottom 8 lines, as a TV did." : "All 240 lines, the top and bottom 8 too.";
    case SET_KEYS: return "What each key and button does.";
    case SET_CONTROLLER: return host && host->keys_status ? host->keys_status() : NULL;
    case SET_RESET: return "Starts the game again from its first screen.";
    case SET_DISK: return "Enter: next side. Auto when the game asks.";
    case SET_BLUETOOTH: return "Controllers and headphones by a USB dongle.";
    case SET_MODE: return v ? "The picture as the menu is drawn. Slower." : "The screen's 8-bit mode. Faster.";
    case SET_MORE: return "Frameskip, edges, fast forward, reset, about.";
    case SET_FF: return v ? "Fast forward while its key is held." : "Its key turns fast forward on, then off.";
    default: return NULL;
  }
}

static void set_changed(void)
{
  if (host->settings_changed)
    host->settings_changed(host->settings);
}

/* Settings itself (its tiles under the top row) or MORE (a page of its own). */
static void tiles_draw(int page, int picked)
{
  static struct ui_settings_view v;
  int i;

  memset(&v, 0, sizeof(v));
  v.nav = nav_names;
  v.nav_count = WORDS;
  v.nav_on = WORD_SETTINGS;
  v.nav_focus = page == PAGE_SETTINGS && on_row;
  v.count = set_count(page);
  v.picked = v.nav_focus ? -1 : picked;
  v.editing = editing;
  v.status = status;
  v.help = v.nav_focus ? NULL : set_help(set_at(page, picked));
  v.picked_ms = ms_since(moved_at);
  if (page == PAGE_MORE)
  {
    v.from = "Settings";
    v.title = "More";
    v.name = "More";
  }
  for (i = 0; i < v.count; i++)
  {
    v.tiles[i].name = sets[set_at(page, i)].name;
    set_text(set_at(page, i), v.tiles[i].value, sizeof(v.tiles[i].value));
  }
  ui_settings_draw(&v);
}

static void settings_draw(void)
{
  tiles_draw(PAGE_SETTINGS, set_picked);
}

/* ---- Settings > Keys: what each key and button does, and changing it (gpSP's Keys page, nspire_controls.c) ----
 * A line each thing a key can do: the NES's buttons, then the hotkeys, then RESET KEYS. Enter, then a key: that
 * key is the line's (its only one); tab, then a key: a key more (two at the most); del: none. A key another line
 * has: asked first, and that line loses it. With a controller in, left and right switch to its buttons (the same
 * lines, set the same way) and back. Esc while a key is waited for: nothing changes (esc itself can't be set).
 * The menu always keeps a key on the calculator. The menus' own keys (the arrows, enter, esc) don't change. */

#define KEY_ESC 104            /* (the keypad's numbers: nes_platform.h's PK_ESC) */
#define KEY_MENU 102

static const struct
{
  const char *name, *mark, *mark_short;
} act_rows[NES_ACTIONS] = {
  { "Up", UI_ARROW_U, NULL }, { "Down", UI_ARROW_D, NULL }, { "Left", UI_ARROW_L, NULL },
  { "Right", UI_ARROW_R, NULL }, { "A", "A", NULL }, { "B", "B", NULL }, { "Start", "START", "ST" },
  { "Select", "SEL", "SE" }, { "Turbo A", "TA", NULL }, { "Turbo B", "TB", NULL }, { "Menu", "MENU", "MN" },
  { "Fast forward", "FF", NULL }, { "Save state", "SAVE", "SV" }, { "Load state", "LOAD", "LD" },
  { "Palette", "PAL", "P" }, { "FPS counter", "FPS", "F" }, { "Quit", "QUIT", "Q" },
};

static struct ui_control_row key_rows[NES_ACTIONS];
static char key_texts[NES_ACTIONS][32];

static uint8_t *slots_of(int pad, int action)
{
  return pad ? host->settings->pad[action] : host->settings->keys[action];
}

static const char *slot_name(int pad, int k)
{
  const char *n = pad ? nes_pad_name(k) : nes_key_name(k);
  return n ? n : "?";
}

static void keys_fill(int pad)
{
  int a;
  for (a = 0; a < NES_ACTIONS; a++)
  {
    struct ui_control_row *r = &key_rows[a];
    const uint8_t *s = slots_of(pad, a);
    r->name = act_rows[a].name;
    r->mark = act_rows[a].mark;
    r->mark_short = act_rows[a].mark_short;
    r->key = pad ? 0 : s[0];
    r->key2 = pad ? 0 : s[1];
    if (s[0] && s[1])
      snprintf(key_texts[a], sizeof(key_texts[a]), "%s / %s", slot_name(pad, s[0]), slot_name(pad, s[1]));
    else if (s[0] || s[1])
      snprintf(key_texts[a], sizeof(key_texts[a]), "%s", slot_name(pad, s[0] ? s[0] : s[1]));
    else
      key_texts[a][0] = 0;
    r->key_text = key_texts[a];
  }
}

/* The line that has key k (in the calculator's view or the controller's), but except; -1 none. */
static int key_owner(int pad, int k, int except)
{
  int a, s;
  for (a = 0; a < NES_ACTIONS; a++)
    for (s = 0; s < NES_KEY_SLOTS; s++)
      if (a != except && slots_of(pad, a)[s] == k)
        return a;
  return -1;
}

static int key_count(int pad, int action)
{
  const uint8_t *s = slots_of(pad, action);
  return (s[0] != 0) + (s[1] != 0);
}

static void key_drop(int pad, int action, int k)
{
  uint8_t *s = slots_of(pad, action);
  if (s[1] == k)
    s[1] = 0;
  if (s[0] == k)
  {
    s[0] = s[1];
    s[1] = 0;
  }
}

/* Waits for the key (or the controller's button) for the picked line: it, or 0 for esc (nothing changes). */
static int key_capture(struct ui_controls_view *v, int pad, int action)
{
  char band[64];

  snprintf(band, sizeof(band), pad ? "Press a button for %s" : "Press a key for %s", act_rows[action].name);
  v->capturing = 1;
  v->band = band;
  for (;;)
  {
    int k, b;
    ui_controls_draw(v);
    wait_frame();
    keys_poll();
    k = menu_port_key_new();
    b = menu_port_pad_new();
    if (k == KEY_ESC)
      k = 0;
    else if (!pad && k)
      ;
    else if (pad && b)
      k = b;
    else
    {
      /* the other kind: said, and the wait goes on */
      if (k || b)
        snprintf(band, sizeof(band), pad ? "Use a button on the controller" : "Use a key on the calculator");
      continue;
    }
    v->capturing = 0;
    v->band = NULL;
    /* (the key taken may be one of the menu's too, an arrow: it does nothing here until it is let go) */
    for (b = 0; b < MK_COUNT; b++)
      stale[b] = (uint8_t)(menu_port_down(b) != 0);
    return k;
  }
}

/* Key k for the line: its only one (add 0), or one more (add 1). A key another line has: asked first. */
static void key_set(int pad, int action, int k, int add)
{
  uint8_t *s = slots_of(pad, action);
  int other = key_owner(pad, k, action);

  if (other >= 0)
  {
    char title[48], text[96], use[32];
    if (!pad && other == NES_ACT_MENU && key_count(0, NES_ACT_MENU) == 1)
    {
      snprintf(status, sizeof(status), "%s is the menu's only key.", slot_name(0, k));
      return;
    }
    snprintf(title, sizeof(title), "%s is %s", slot_name(pad, k), act_rows[other].name);
    snprintf(text, sizeof(text), "Use it for %s instead? %s loses it.", act_rows[action].name, act_rows[other].name);
    snprintf(use, sizeof(use), "Use for %s", act_rows[action].name);
    if (!ask(title, text, "Keep", use))
      return;
    key_drop(pad, other, k);
  }
  if (!add)
  {
    s[0] = (uint8_t)k;
    s[1] = 0;
  }
  else if (s[0] != k && s[1] != k)
  {
    if (!s[0])
      s[0] = (uint8_t)k;
    else
      s[1] = (uint8_t)k;
  }
  set_changed();
}

static void keys_page(void)
{
  static const char *const keys_calc[] = { "!enter", "Set", "tab", "Add", "del", "Clear", NULL };
  static const char *const keys_calc_pad[] = { "!enter", "Set", "del", "Clear", UI_ARROW_L UI_ARROW_R, "Controller", NULL };
  static const char *const keys_pad[] = { "!enter", "Set", "del", "Clear", UI_ARROW_L UI_ARROW_R, "Calculator", NULL };
  static const char *const keys_reset[] = { "!enter", "Reset all", NULL };
  static struct ui_controls_view v;
  const int lines = NES_ACTIONS + 1;
  int pad = 0, redraw = 1, had_pad = 0;

  memset(&v, 0, sizeof(v));
  v.rows = key_rows;
  v.count = NES_ACTIONS;
  v.reset_row = 1;
  status[0] = 0;
  for (;;)
  {
    const char *pad_name = menu_port_pad_name();
    int a, tab, k;

    if (!pad_name)
      pad = 0;
    if ((pad_name != NULL) != had_pad)
      redraw = 1;   /* (a controller came or went: the note and the band change) */
    had_pad = pad_name != NULL;
    if (redraw)
    {
      keys_fill(pad);
      v.pad = pad;
      v.note = pad_name ? (pad ? pad_name : "Calculator") : NULL;
      if (v.picked < v.first)
        v.first = v.picked;
      if (v.picked >= v.first + UI_CONTROLS_LINES)
        v.first = v.picked - UI_CONTROLS_LINES + 1;
      v.band = status[0] ? status : NULL;
      v.keys = v.picked == NES_ACTIONS ? keys_reset : !pad_name ? keys_calc : pad ? keys_pad : keys_calc_pad;
      ui_controls_draw(&v);
    }
    redraw = 0;
    wait_frame();
    a = get_input();
    tab = key_pressed(MK_TAB);
    if (a == A_NONE && !tab)
      continue;
    redraw = 1;
    status[0] = 0;
    if (a == A_UP)
      v.picked = (v.picked + lines - 1) % lines;
    else if (a == A_DOWN)
      v.picked = (v.picked + 1) % lines;
    else if ((a == A_LEFT || a == A_RIGHT) && pad_name)
      pad ^= 1;
    else if (a == A_BACK || a == A_EXIT)
    {
      status[0] = 0;   /* (what the page said is the page's) */
      return;
    }
    else if (v.picked == NES_ACTIONS)
    {
      if (a == A_SELECT &&
          ask("Reset all keys?", "Every key and button does what it did when NesNspire came.", "No, keep mine", "Reset"))
      {
        nes_keys_defaults(host->settings);
        set_changed();
        snprintf(status, sizeof(status), "Every key is as NesNspire came.");
      }
    }
    else if (a == A_SELECT || tab)
    {
      if ((k = key_capture(&v, pad, v.picked)) != 0)
        key_set(pad, v.picked, k, tab);
    }
    else if (a == A_CLEAR)
    {
      if (!pad && v.picked == NES_ACT_MENU)
        snprintf(status, sizeof(status), "The menu keeps a key: set another instead.");
      else if (key_count(pad, v.picked))
      {
        uint8_t *s = slots_of(pad, v.picked);
        s[0] = s[1] = 0;
        set_changed();
      }
    }
  }
}

/* Settings > About: what it is, which build, whose it is, who to thank; esc goes back. */
static const char *const *credit_lines;
static int credit_count;

void nes_menu_credits(const char *const *lines, int count)
{
  credit_lines = lines;
  credit_count = lines ? (count > NES_ABOUT_CREDITS ? NES_ABOUT_CREDITS : count < 0 ? 0 : count) : 0;
}

static void about_page(void)
{
  static char credit[NES_ABOUT_CREDITS][2][48];
  const char *lines[5 + NES_ABOUT_CREDITS][2];
  int n = 0, i, redraw = 1;

  lines[n][0] = "NesNspire";
  lines[n++][1] = "NES emulator";
  lines[n][0] = "Version";
  lines[n++][1] = host->version ? host->version : "";
  lines[n][0] = "For";
  lines[n++][1] = "TI-Nspire CX, CX II";
  lines[n][0] = "Core";
  lines[n++][1] = "InfoNES";
  lines[n][0] = "Type";
  lines[n++][1] = "IBM Plex Mono";
  for (i = 0; i < credit_count; i++)
  {
    /* "NAME\tWHAT"; without a tab: under the line before, in the second column */
    const char *s = credit_lines[i] ? credit_lines[i] : "", *tab = strchr(s, '\t');
    snprintf(credit[i][0], sizeof(credit[i][0]), "%.*s", tab ? (int)(tab - s) : 0, s);
    snprintf(credit[i][1], sizeof(credit[i][1]), "%s", tab ? tab + 1 : s);
    lines[n][0] = credit[i][0];
    lines[n++][1] = credit[i][1];
  }
  for (;;)
  {
    int a;
    if (redraw)
      ui_about_draw(lines, n);
    redraw = 0;
    wait_frame();
    a = get_input();
    if (a == A_BACK || a == A_EXIT)
      return;
  }
}

/* A list page's picked line kept on the screen: the list under the tiles scrolls. */
static void page_scroll(struct ui_list_page_view *v)
{
  int shown = ui_list_page_lines(v), at = v->picked - v->tiles;
  if (at < 0)
    at = 0;
  if (at < v->first)
    v->first = at;
  if (at >= v->first + shown)
    v->first = at - shown + 1;
  if (v->first > v->count - v->tiles - shown)
    v->first = v->count - v->tiles - shown;
  if (v->first < 0)
    v->first = 0;
}

/* ---- Settings > Controller (gpSP 2.0's page, as a list): a line each controller that is in, its name at the left
 * and its player and how it is connected at the right; with none, one sentence. It changes by itself: drawn
 * again a few times a second. Esc goes back. ---- */
#define PADS_MAX 6

static void controller_page(void)
{
  static struct ui_list_page_view v;
  nes_pad_line pads[PADS_MAX];
  int passes = 0, redraw = 1, i, n;

  memset(&v, 0, sizeof(v));
  for (;;)
  {
    int a;
    n = host->controllers ? host->controllers(pads, PADS_MAX) : 0;
    if (n > PADS_MAX)
      n = PADS_MAX;
    v.from = "Settings";
    v.title = "Controller";
    v.name = "Controller";
    v.empty = host->bluetooth ? "No controller. Plug one into the USB port (an OTG adapter), or pair one in "
                                "Settings > Bluetooth." :
                                "No controller. Plug one into the USB port (an OTG adapter).";
    v.count = n;
    for (i = 0; i < n; i++)
    {
      snprintf(v.lines[i].name, sizeof(v.lines[i].name), "%.47s", pads[i].name[0] ? pads[i].name : "Controller");
      if (pads[i].player)
        snprintf(v.lines[i].kind, sizeof(v.lines[i].kind), "Player %d " UI_DOT " %s", pads[i].player,
                 pads[i].bluetooth ? "Bluetooth" : "USB");
      else
        snprintf(v.lines[i].kind, sizeof(v.lines[i].kind), "%s", pads[i].bluetooth ? "Bluetooth" : "USB");
      v.lines[i].heading = 0;
    }
    if (v.picked >= n)
      v.picked = n ? n - 1 : 0;
    v.help = n ? "Its buttons: Settings > Keys, then " UI_ARROW_R : NULL;
    v.picked_ms = ms_since(moved_at);
    page_scroll(&v);
    if (redraw || ui_menu_scrolls || passes % 15 == 0)
      ui_list_page_draw(&v);
    redraw = 0;
    passes++;
    wait_frame();
    a = get_input();
    if (a == A_NONE)
      continue;
    redraw = 1;
    if (a == A_BACK || a == A_EXIT)
      return;
    if ((a == A_UP || a == A_DOWN) && n)
    {
      v.picked = ui_list_page_step(&v, v.picked, 0, a == A_DOWN ? 1 : -1);
      moved_at = menu_port_ticks();
    }
  }
}

/* ---- Settings > Bluetooth (gpSP 2.0's nspire_bluetooth_page, nspire_devices.c): its switch and SEARCH two tiles,
 * the devices a list under them (PAIRED, FOUND). Enter on a found device pairs it, on a paired one connects or
 * disconnects, on one being paired or connected stops that; del forgets a paired one (asked first); esc goes
 * back. The page searches as it opens and again every few seconds while nothing else has the radio. It is drawn
 * again a few times a second: it changes by itself. ---- */
#define BT_MAX 40           /* everything named that a search hears; the page shows what fits */
#define BT_SEARCH_REST 5u   /* seconds between the page's own searches */

static nes_bt_device bt_list[BT_MAX];   /* (the tile's summary's, then the page's: one at a time) */

static int bt_is_paired(const nes_bt_device *d)
{
  return d->state != NES_BT_FOUND && d->state != NES_BT_PAIRING;
}

/* the order (as a phone's list): paired first, then what can be used (controllers, headphones), then the rest;
 * each the stronger first (a signal not known last) */
static int bt_group(const nes_bt_device *d)
{
  return bt_is_paired(d) ? 0 : d->usable ? 1 : 2;
}

static int bt_before(const nes_bt_device *a, const nes_bt_device *b)
{
  if (bt_group(a) != bt_group(b))
    return bt_group(a) < bt_group(b);
  return (a->rssi ? a->rssi : -128) > (b->rssi ? b->rssi : -128);
}

static const char *bt_summary(void)
{
  static char text[24];
  nes_bt_device *d = bt_list;
  const nes_bt_ops *bt = host ? host->bluetooth : NULL;
  int n, i, connected = 0;

  if (!bt)
    return "";
  if (bt->present && !bt->present())
    return "No dongle";
  if (!bt->on())
    return "Off";
  n = bt->devices(d, BT_MAX);
  for (i = 0; i < n; i++)
    connected += d[i].state == NES_BT_CONNECTED;
  if (!connected)
    return "On";
  snprintf(text, sizeof(text), "%d connected", connected);   /* (what fits a tile three across) */
  return text;
}

/* The page's lines; which[] says what each is: -1 the switch, -2 Search, -3 a heading, else the device's index.
 * UI_PAGE_LINES in all: the weakest of what was found left out first when there are more, a paired one last. */
static int bt_lines(const nes_bt_ops *bt, struct ui_list_page_view *v, int *which, const nes_bt_device *d, int n)
{
  int count = 0, i, j, pass, room, n_paired = 0, n_found, on = bt->on();
  int sw = bt->switching ? bt->switching() : 0;
  int order[BT_MAX];

  memset(v->lines, 0, sizeof(v->lines));
  snprintf(v->lines[count].name, sizeof(v->lines[0].name), "Bluetooth");
  snprintf(v->lines[count].kind, sizeof(v->lines[0].kind), "%s",
           on ? (sw == 1 ? "Starting" : "On") : (sw == 2 ? "Stopping" : "Off"));
  which[count++] = -1;
  v->tiles = count;
  if (!on)
    return count;
  snprintf(v->lines[count].name, sizeof(v->lines[0].name), "Search");
  snprintf(v->lines[count].kind, sizeof(v->lines[0].kind), "%s", bt->searching() ? "Searching" : "Search again");
  which[count++] = -2;
  v->tiles = count;
  if (n > BT_MAX)
    n = BT_MAX;
  for (i = 0; i < n; i++)
  {
    for (j = i; j > 0 && bt_before(&d[i], &d[order[j - 1]]); j--)
      order[j] = order[j - 1];
    order[j] = i;
    n_paired += bt_is_paired(&d[i]);
  }
  n_found = n - n_paired;
  room = UI_PAGE_LINES - count - (n_paired > 0) - (n_found > 0);
  if (n_paired > room)
    n_paired = room;
  if (n_found > room - n_paired)
    n_found = room - n_paired;
  for (pass = 0; pass < 2; pass++)
  {
    int want = pass ? n_found : n_paired, any = 0;
    for (i = 0; i < n && want > 0; i++)
    {
      const nes_bt_device *e = &d[order[i]];
      const char *word;
      if (bt_is_paired(e) != !pass)
        continue;
      if (!any)
      {
        snprintf(v->lines[count].name, sizeof(v->lines[0].name), pass ? "Found" : "Paired");
        v->lines[count].heading = 1;
        which[count++] = -3;
        any = 1;
      }
      want--;
      snprintf(v->lines[count].name, sizeof(v->lines[0].name), "%s", e->name[0] ? e->name : e->address);
      word = e->state == NES_BT_CONNECTED ? "Connected" : e->state == NES_BT_CONNECTING ? "Connecting" :
             e->state == NES_BT_PAIRING ? "Pairing" : e->state == NES_BT_PAIRED ? "Paired" : e->what;
      snprintf(v->lines[count].kind, sizeof(v->lines[0].kind), "%s%s", word,
               !e->weak ? "" : word[0] ? " " UI_DOT " Weak" : "Weak");
      which[count++] = order[i];
    }
  }
  return count;
}

static void bluetooth_page(void)
{
  static const char *const keys_none[] = { NULL };
  static const char *const keys_found[] = { "!enter", "Pair", NULL };
  static const char *const keys_paired[] = { "!enter", "Connect", "del", "Forget", NULL };
  static const char *const keys_connected[] = { "!enter", "Disconnect", "del", "Forget", NULL };
  static const char *const keys_pairing[] = { "!enter", "Stop", NULL };
  static const char *const keys_connecting[] = { "!enter", "Stop", "del", "Forget", NULL };
  static struct ui_list_page_view v;
  nes_bt_device *d = bt_list;
  const nes_bt_ops *bt = host->bluetooth;
  char picked_address[sizeof(bt_list[0].address)] = "";
  int which[UI_PAGE_LINES];
  int picked = 0, n, opening = 1, passes = 0, redraw = 1;
  uint32_t picked_at = menu_port_ticks(), search_ended = menu_port_ticks();

  if (!bt)
    return;
  memset(&v, 0, sizeof(v));
  for (;;)
  {
    int a, w, k, link_active = 0;

    n = bt->devices(d, BT_MAX);
    if (n > BT_MAX)
      n = BT_MAX;
    for (k = 0; k < n; k++)
      if (d[k].state == NES_BT_CONNECTED || d[k].state == NES_BT_PAIRING ||
          (d[k].state == NES_BT_CONNECTING && (!opening || !d[k].reconnecting)))
      {
        link_active = 1;
        break;
      }
    /* a link the player chose has the radio; else the page searches as it opens, and again after a rest */
    if (bt->searching() || link_active)
      search_ended = menu_port_ticks();
    else if (opening && bt->on())
      bt->search(3);
    else if (bt->on() && menu_port_ticks() - search_ended > BT_SEARCH_REST * TICK_HZ)
    {
      bt->search(2);
      search_ended = menu_port_ticks();
    }
    opening = 0;

    v.from = "Settings";
    v.title = "Bluetooth";
    v.name = "Bluetooth";
    v.count = bt_lines(bt, &v, which, d, n);
    if (picked_address[0])
    {
      /* a signal that changes, a new pairing: the picked device may be on another line now (gone: Search) */
      picked = v.tiles - 1;
      for (k = v.tiles; k < v.count; k++)
        if (which[k] >= 0 && !strcmp(d[which[k]].address, picked_address))
        {
          picked = k;
          break;
        }
    }
    if (picked >= v.count)
      picked = v.count - 1;
    while (picked > 0 && v.lines[picked].heading)
      picked--;
    v.picked = picked;
    w = which[picked];
    v.keys = w < 0 ? keys_none :
             d[w].state == NES_BT_FOUND ? keys_found :
             d[w].state == NES_BT_PAIRING ? (bt->stop ? keys_pairing : keys_found) :
             d[w].state == NES_BT_CONNECTING ? (bt->stop ? keys_connecting : keys_paired) :
             d[w].state == NES_BT_CONNECTED ? keys_connected : keys_paired;
    /* the band: what is going on; else why the picked one can't be used here; else its keys */
    v.status = bt->status ? bt->status() : NULL;
    v.help = w >= 0 && bt->why_not ? bt->why_not(d[w].address) : NULL;
    if ((!v.help || !v.help[0]) && bt->present && !bt->present())
      v.help = "Plug a USB Bluetooth dongle in.";
    v.empty = bt->on() && !bt->searching() ? "Nothing heard. Put a controller in pairing mode, then Search." : NULL;
    v.picked_ms = ms_since(picked_at);
    page_scroll(&v);
    if (redraw || ui_menu_scrolls || passes % 6 == 0)
      ui_list_page_draw(&v);
    redraw = 0;
    passes++;

    wait_frame();
    a = get_input();
    if (a == A_NONE)
      continue;
    redraw = 1;
    if (a == A_BACK || a == A_EXIT)
      break;
    if (a == A_UP || a == A_DOWN || a == A_LEFT || a == A_RIGHT)
    {
      /* the tiles side by side, down from them into the list, up and down along it */
      k = ui_list_page_step(&v, picked, a == A_LEFT ? -1 : a == A_RIGHT ? 1 : 0,
                            a == A_UP ? -1 : a == A_DOWN ? 1 : 0);
      if (k != picked)
        picked_at = menu_port_ticks();
      picked = k;
    }
    else if (a == A_SELECT)
    {
      if (w == -1)
      {
        bt->set_on(!bt->on());
        if (!host->settings->bluetooth_set || host->settings->bluetooth != (uint8_t)(bt->on() != 0))
        {
          /* the switch is a setting: kept with the others, as the player's */
          host->settings->bluetooth = (uint8_t)(bt->on() != 0);
          host->settings->bluetooth_set = 1;
          set_changed();
        }
      }
      else if (w == -2)
        bt->search(1);   /* (always searches; one running starts over) */
      else if (d[w].state == NES_BT_FOUND)
        bt->pair(d[w].address);
      else if (d[w].state == NES_BT_PAIRED || d[w].state == NES_BT_CONNECTED)
        bt->connect(d[w].address, d[w].state != NES_BT_CONNECTED);
      else if (bt->stop)
        bt->stop(d[w].address);   /* (being paired or connected: found or paired again, as before) */
    }
    else if (a == A_CLEAR && w >= 0 && bt_is_paired(&d[w]))
    {
      char title[64];
      snprintf(title, sizeof(title), "Forget %.40s?", d[w].name[0] ? d[w].name : d[w].address);
      if (ask(title, "It has to be paired again to connect.", "No, keep it", "Forget"))
        bt->forget(d[w].address);
    }
    if (picked < v.count && which[picked] >= 0)
      memcpy(picked_address, d[which[picked]].address, sizeof(picked_address));
    else
      picked_address[0] = 0;
  }
  if (bt->searching())
    bt->search(0);
}

/* A key in the tiles of Settings (page PAGE_SETTINGS, *picked set_picked) or of MORE. Returns a result of the
 * menu's, TILES_LEAVE (esc on MORE), or -1. */
static int more_page(void);

static int tiles_key(int page, int *picked, int a)
{
  int i = set_at(page, *picked), count = set_count(page), was = *picked;
  uint8_t *p = set_value(i);
  int values = sets[i].values;

  if (!editing && a == A_SELECT && p)
  {
    /* a setting of a few values: enter is the next one (a switch flips); a range is changed between chevrons,
     * by the arrows */
    if (values <= CYCLE_MAX)
    {
      *p = (uint8_t)((*p + 1) % values);
      set_changed();
      return -1;
    }
    editing = 1;
    edit_from = *p;
    return -1;
  }
  if (editing)
  {
    if (a == A_BACK || a == A_EXIT)
    {
      /* esc: the value goes back to what it was */
      if (*p != edit_from)
      {
        *p = edit_from;
        set_changed();
      }
      editing = 0;
      return -1;
    }
    if (a == A_SELECT)
    {
      editing = 0;
      return -1;
    }
    if (a == A_LEFT || a == A_RIGHT)
    {
      /* a range stops at its ends */
      int now = *p + (a == A_RIGHT ? 1 : -1);
      if (now >= 0 && now < values)
      {
        *p = (uint8_t)now;
        set_changed();
      }
      return -1;
    }
    /* up and down keep the value and move on */
    if (a == A_UP || a == A_DOWN)
      editing = 0;
  }

  switch (a)
  {
    case A_UP:
    case A_DOWN:
    case A_LEFT:
    case A_RIGHT:
    {
      /* left and right: the tile before or after, in order, going round; up and down: the row above or below,
       * going round; up from Settings' first row: the top row */
      static const u8 flags[SETS];
      if (a == A_UP && *picked < UI_TILE_COLS && page == PAGE_SETTINGS)
      {
        on_row = 1;
        break;
      }
      *picked = ui_tile_step(flags, count, UI_TILE_COLS, *picked, a == A_LEFT ? -1 : a == A_RIGHT ? 1 : 0,
                             a == A_UP ? -1 : a == A_DOWN ? 1 : 0);
      break;
    }

    case A_BACK:
    case A_EXIT:
      if (page == PAGE_MORE)
        return TILES_LEAVE;
      on_row = 1;   /* from the tiles: to the top row */
      break;

    case A_SELECT:
      if (i == SET_DISK)
      {
        /* the next side, after the last none (for a game that waits for the disk to be taken out), then the
         * first again */
        char text[24];
        int side = host->disk_side(), next = side < 0 ? 0 : side + 1 < host->disk_sides ? side + 1 : -1;
        host->disk_insert(next);
        disk_text(next, text, sizeof(text));
        if (next < 0)
          snprintf(status, sizeof(status), "The disk is out.");
        else
          snprintf(status, sizeof(status), "%s is in.", text);
      }
      else if (i == SET_KEYS)
        keys_page();
      else if (i == SET_CONTROLLER)
        controller_page();
      else if (i == SET_BLUETOOTH)
        bluetooth_page();
      else if (i == SET_MORE)
      {
        int r = more_page();
        if (r >= 0)
          return r;
      }
      else if (i == SET_ABOUT)
        about_page();
      else if (i == SET_RESET &&
               ask("Reset the game?", "It goes back to its first screen. Anything you haven't saved is lost.",
                   "Keep playing", "Reset"))
        return NES_MENU_RESET;
      break;

    default:
      break;
  }
  if (*picked != was)
    moved_at = menu_port_ticks();
  return -1;
}

/* Settings > More: the rest of the settings, tiles as Settings' own; esc or menu back to its tile. Returns a result
 * of the menu's (RESET), or -1. */
static int more_page(void)
{
  int redraw = 1, r;

  editing = 0;
  status[0] = 0;
  moved_at = menu_port_ticks();
  if (more_picked >= set_count(PAGE_MORE))
    more_picked = 0;
  for (;;)
  {
    int a;
    if (redraw || ui_menu_scrolls)
      tiles_draw(PAGE_MORE, more_picked);
    redraw = 0;
    wait_frame();
    a = get_input();
    if (a == A_NONE)
      continue;
    redraw = 1;
    status[0] = 0;
    r = tiles_key(PAGE_MORE, &more_picked, a);
    if (r == TILES_LEAVE)
    {
      editing = 0;
      return -1;
    }
    if (r >= 0)
      return r;
  }
}

/* A key in Settings' tiles. Returns a result of the menu's, or -1. */
static int settings_key(int a)
{
  return tiles_key(PAGE_SETTINGS, &set_picked, a);
}

/* ---- The top row ---- */

static void word_draw(void)
{
  struct ui_word_view v;
  v.nav = nav_names;
  v.nav_count = WORDS;
  v.nav_on = word;
  v.status = status;
  v.lines[1] = NULL;
  if (word == WORD_GAMES)
  {
    v.lines[0] = "Enter: pick another game.";
    v.lines[1] = "The game's save is written first.";
  }
  else
    v.lines[0] = "The game's save is written first.";
  ui_word_draw(&v);
}

static void draw(void)
{
  if (word == WORD_SAVES)
    saves_draw();
  else if (word == WORD_SETTINGS)
    settings_draw();
  else
    word_draw();
}

/* A key with the arrows on the row. */
static int row_key(int a)
{
  switch (a)
  {
    case A_LEFT:
      word = (word + WORDS - 1) % WORDS;
      break;
    case A_RIGHT:
      word = (word + 1) % WORDS;
      break;
    case A_DOWN:
    case A_SELECT:
      if (word == WORD_SAVES || word == WORD_SETTINGS)
      {
        /* into the body: the arrows on the tile they left */
        on_row = 0;
        moved_at = menu_port_ticks();
      }
      else if (word == WORD_GAMES)
        return NES_MENU_GAMES;
      else if (a == A_SELECT)
        return NES_MENU_QUIT;
      break;
    case A_BACK:
    case A_EXIT:
      return NES_MENU_RESUME;
    default:
      break;
  }
  return -1;
}

int nes_menu_run(const nes_menu_host *h)
{
  int result = -1, redraw = 1, k;
  uint32_t until;

  host = h;
  slot_count = h->slots < 0 ? 0 : h->slots > SLOTS_MAX ? SLOTS_MAX : h->slots;
  /* the keys down now (the menu key that opened this, a button of the game's): nothing until they are let go */
  menu_port_poll();
  for (k = 0; k < MK_COUNT; k++)
    stale[k] = (uint8_t)(menu_port_down(k) != 0);
  held_direction = A_NONE;
  frame_at = menu_port_ticks();

  ui_begin();
  if (h->picture)
    nes_menu_thumb(resume_thumb, h->picture);
  else
    memset(resume_thumb, 0, sizeof(resume_thumb));
  thumbs = slot_count ? (uint16_t *)malloc((size_t)slot_count * THUMB_PIXELS * sizeof(uint16_t)) : NULL;

  /* the menu key in a game: SAVES with the arrows in its tiles, RESUME picked (enter, esc or menu go back to
   * the game; right, enter saves) */
  word = WORD_SAVES;
  on_row = 0;
  saves_picked = saves_top = 0;
  set_picked = more_picked = 0;
  editing = 0;
  status[0] = 0;
  moved_at = menu_port_ticks();
  states_read();

  while (result < 0)
  {
    int a;
    if (redraw || ui_menu_scrolls)
      draw();
    redraw = 0;
    wait_frame();
    a = get_input();
    if (a == A_NONE && !(word == WORD_SAVES && !on_row && (key_pressed(MK_S) || key_pressed(MK_D))))
      continue;
    redraw = 1;
    status[0] = 0;
    if (on_row)
      result = row_key(a);
    else if (word == WORD_SAVES)
      result = saves_key(a);
    else
      result = settings_key(a);
  }

  free(thumbs);
  thumbs = NULL;
  ui_shown[0] = 0;
  /* the key that left the menu is let go before the game (or the frontend's picker) sees the keys: enter is the
   * NES's Start and esc its Select. A second and a half at the most (a key that sticks). */
  until = menu_port_ticks() + TICK_HZ * 3 / 2;
  for (;;)
  {
    menu_port_poll();
    if (!any_key_down() || (int32_t)(menu_port_ticks() - until) >= 0)
      break;
    wait_frame();
  }
  host = NULL;
  return result;
}
