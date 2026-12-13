/* The menu's screens: see nes_menu_screens.h. Places are in pixels of the 320x240 frame; text y is its
 * baseline. Lifted from gpSP r19's nspire_ui_screens.c (the items' grid, the saves, the question, the top-level
 * screen, the settings' tiles, About, Keys): the drawing is that file's, the views are cut down to what
 * NesNspire shows. Every place is the grid's (nspire_ui.h: the top row, the body from UI_TOP in lines of
 * UI_LINE_H, the band); a text too long for its place is cut or, picked, scrolls (ui_line_text), the same
 * everywhere. */

#include "nes_menu_screens.h"

#include <stdio.h>
#include <string.h>

#define X0 UI_MARGIN            /* the left edge */
#define X1 (UI_W - UI_MARGIN)   /* text ends */
#define TOP UI_TOP              /* the body's first line */
#define RH UI_LINE_H
#define BASE UI_LINE_BASE
#define LINE_Y(n) (TOP + (n) * RH)          /* the body's line n: its top */
#define LINE_BASE(n) (LINE_Y(n) + BASE)     /* its baseline */

int ui_menu_scrolls;

/* ---- The items (r19): a grid of pictures, each with one name under it, as yeezy.com shows what it sells ----
 * Three by two tiles: a picture (96 x 64) and its name on one line under it, centred, in capitals; nothing else
 * on a tile. The picked one is in its own colours and its name is white on a black block as wide as the tile's
 * plate; the others are black and white prints. A name too long is cut ("..."); picked, it runs round
 * (ui_line_text). What the picked item is is the band's left; the keys that aren't obvious its right.
 * The tiles fill the width: x 8, 112, 216. */

#define G_PW UI_TILE_W    /* a picture */
#define G_PH UI_TILE_H
#define G_STEP (G_PW + 8)   /* a column: x 8, 112, 216 */
#define G_X(c) (8 + (c) * G_STEP)
#define G_Y0 30           /* the first row's picture; the second's G_RSTEP lower */
#define G_RSTEP 96
#define G_BLOCK (G_PH + 1)    /* the name's block under the picture: rows G_BLOCK to G_BLOCK + RH - 1 from its top */
#define G_NAME (G_BLOCK + BASE)   /* the name's baseline */
#define G_PLATE 4         /* the picked one's block reaches this far either side of its picture */

/* A tile's name under its picture at x, y: centred; picked: white on the block. Returns 1 while it runs (picked,
 * too long). */
static int tile_name(int x, int y, const char *name, int picked, unsigned ms)
{
  const struct ui_font *f = &ui_font_small_strong;
  u16 ink = picked ? UI_FOCUS_INK : UI_TEXT;
  int w = ui_text_width(name, f);
  if (picked)
    ui_rect(x - G_PLATE, y + G_BLOCK, G_PW + 2 * G_PLATE, RH, UI_ACCENT);
  if (w > G_PW && !picked)
  {
    /* too long, not picked: cut ("..."), and what is left centred as the others are */
    char fit[200];
    name = ui_fit(name, f, G_PW, fit, sizeof(fit));
    ui_text(x + (G_PW - ui_text_width(name, f)) / 2, y + G_NAME, name, f, ink);
    return 0;
  }
  if (w <= G_PW)
  {
    ui_text(x + (G_PW - w) / 2, y + G_NAME, name, f, ink);
    return 0;
  }
  return ui_line_text(x, y + G_NAME, G_PW, name, f, ink, picked, ms);
}

/* ---- Saves (r19): the paused game's states, the store's grid ----
 * The top row's SAVES: first RESUME (the game as it stands) and SAVE (a "+": enter saves), then each state, the
 * newest first. The band: what just happened; else what the picked tile is and the keys. */
void ui_saves_draw(const struct ui_saves_view *v)
{
  int r;
  const struct ui_save_tile *picked = NULL;

  ui_begin();
  ui_fill(UI_BG);
  ui_menu_scrolls = 0;

  ui_nav(v->tabs, v->tab_count, v->tab_on, v->nav_focus);

  for (r = 0; r < UI_SAVES_TILES && v->first + r < v->count; r++)
  {
    const struct ui_save_tile *t = &v->tiles[r];
    int here = v->first + r == v->picked, on = here && !v->nav_focus;
    int x = G_X(r % 3), y = G_Y0 + (r / 3) * G_RSTEP;
    if (here)
      picked = t;
    if (t->action == UI_SAVE_NEW)
      ui_text_center(x + G_PW / 2, y + G_PH / 2 + 4, "+", &ui_font_small_strong, UI_TEXT);
    else if (t->picture)
      ui_picture_fit(x, y, G_PW, G_PH, t->picture, G_PW, G_PH, G_PW, !here);
    ui_menu_scrolls |= tile_name(x, y, t->name, on, v->picked_ms);
  }
  ui_scrollbar(UI_W - 2, G_Y0, G_Y0 + G_RSTEP + G_BLOCK + RH, v->first / 3, UI_SAVES_TILES / 3, (v->count + 2) / 3);

  if (v->status && v->status[0])
    ui_footer_status(v->status, UI_TEXT);
  else
  {
    int n = 0;
    while (v->keys && v->keys[2 * n])
      n++;
    ui_band(v->nav_focus || !picked ? "" : picked->band, v->keys, v->nav_focus ? 0 : n);
  }
  if (v->nav_focus)
    snprintf(ui_shown, sizeof(ui_shown), "main:%d", v->tab_on);
  else
    snprintf(ui_shown, sizeof(ui_shown), "saves:%d", v->picked);
  ui_present();
}

/* ---- A question or a message ---- */

void ui_dialog_draw(const struct ui_dialog_view *v)
{
  /* r16, one thing on the screen: the question alone on the white, its words where a page's are (its title in
   * capitals on the body's second line, what happens under it), its answers in the band as choices (the picked
   * one a black block the band's height). */
  const struct ui_font *f = &ui_font_small_strong;
  char fit[96];
  int x, i;
  const char *answers[2];

  answers[0] = v->first;
  answers[1] = v->second;
  ui_begin();
  ui_fill(UI_BG);
  ui_text(X0, LINE_BASE(1), ui_fit(ui_caps(v->title), &ui_font_small_strong, X1 - X0, fit, sizeof(fit)),
          &ui_font_small_strong, UI_TEXT);
  ui_wrap(X0, LINE_BASE(3), RH, X1 - X0, 5, v->text, &ui_font_small, UI_TEXT);
  for (i = 0, x = X0; i < 2 && answers[i]; i++)
  {
    int w = ui_text_width(ui_caps(answers[i]), f);
    if (i == v->picked)
      ui_rect(x - 4, UI_FOOT_Y, w + 7, UI_H - UI_FOOT_Y, UI_ACCENT);
    x = ui_text(x, UI_FOOT_BASE, ui_caps(answers[i]), f, i == v->picked ? UI_FOCUS_INK : UI_TEXT) + 16;
  }
  snprintf(ui_shown, sizeof(ui_shown), "dialog:%d", v->picked);
  ui_present();
}

/* ---- The top-level screen (r19) ----
 * One screen, as the site is one page: the top row (ui_nav) has a word in each corner (SETTINGS, QUIT) and the
 * selector between them (SAVES GAMES); under it the picked word's things; the band at the bottom. SAVES is the
 * paused game's saves (ui_saves_draw) and SETTINGS its tiles (ui_settings_draw): both draw this same row. Here:
 * a word with nothing under it but what it says (QUIT's one line; in NesNspire GAMES too, whose grid is the
 * frontend's own picker). Left and right move along the row; down or enter goes into what is under it, up or
 * esc comes back (nes_menu.c). One black block on the screen: the word while the arrows are on the row, else
 * the picked thing under it. */
void ui_word_draw(const struct ui_word_view *v)
{
  int i;

  ui_begin();
  ui_menu_scrolls = 0;
  ui_fill(UI_BG);
  ui_nav(v->nav, v->nav_count, v->nav_on, 1);

  /* under the row: what the picked word says */
  for (i = 0; i < 2; i++)
    if (v->lines[i] && v->lines[i][0])
      ui_wrap_center(UI_W / 2, LINE_BASE(4 + i), RH, X1 - X0, 1, v->lines[i], &ui_font_small, UI_TEXT);

  /* the band: what the last choice did */
  if (v->status && v->status[0])
    ui_footer_status(v->status, UI_TEXT);
  snprintf(ui_shown, sizeof(ui_shown), "main:%d", v->nav_on);
  ui_present();
}

/* ---- Settings as tiles (ui18; nes_menu_screens.h) ----
 * The store's grid with words where its pictures are: a tile is its name (small strong capitals) over its value
 * (small capitals, the exact same font size); three columns, the store's: 8 from the edges and between them
 * (x 8 / 112 / 216, 96 wide); the picked one the store's plate. */
#define T_VFONT (&ui_font_small)          /* the value: same font size as name */
#define T_NFONT (&ui_font_small_strong)   /* the name: bold capitals, as the store's tile title */
#define T_NAME 12                         /* the name's baseline under the tile's top */
#define T_VALUE 24                        /* the value's baseline (5 over the 29 px plate's bottom, as the store's) */
#define T_ONE 18                          /* a tile with a name and no value: its baseline, the tile's middle */
#define T_EDIT (2 * ui_text_width("<", T_VFONT))         /* what the chevrons take beside a value */

/* A tile's width in cols columns, span of them. */
static int tile_w(int cols, int span)
{
  int cell = (UI_W - 16 - (cols - 1) * 8) / cols;
  return span * cell + (span - 1) * 8;
}

static int tile_x(int cols, int col)
{
  return 8 + col * (tile_w(cols, 1) + 8);
}

int ui_tiles_place(const u8 *flags, int count, int cols, u8 *row, u8 *col, u8 *span)
{
  int r = 0, c = 0, i;
  for (i = 0; i < count; i++)
  {
    if (flags[i] & UI_TILE_WIDE)
    {
      /* a row of its own */
      if (c)
        r++;
      row[i] = (u8)r;
      col[i] = 0;
      span[i] = (u8)cols;
      r++;
      c = 0;
      continue;
    }
    row[i] = (u8)r;
    col[i] = (u8)c;
    span[i] = 1;
    if (++c == cols)
    {
      r++;
      c = 0;
    }
  }
  return c ? r + 1 : r;
}

int ui_tile_step(const u8 *flags, int count, int cols, int picked, int dx, int dy)
{
  u8 row[UI_TILES_MAX], col[UI_TILES_MAX], span[UI_TILES_MAX];
  int rows, k, tries, r, c;
  if (count <= 0 || picked < 0 || picked >= count)
    return picked;
  if (count > UI_TILES_MAX)
    count = UI_TILES_MAX;
  if (dx)
  {
    /* the one before or after, in order (across rows), wrapping */
    for (k = picked, tries = 0; tries < count; tries++)
    {
      k = (k + dx + count) % count;
      if (!(flags[k] & UI_TILE_FIXED))
        return k;
    }
    return picked;
  }
  if (!dy)
    return picked;
  rows = ui_tiles_place(flags, count, cols, row, col, span);
  r = row[picked];
  c = col[picked];
  for (tries = 0; tries < rows; tries++)
  {
    int best = -1, best_d = 99;
    r = (r + dy + rows) % rows;
    if (r == row[picked])
      break;
    /* in that row: the tile over this column (a wide one is over every column), else the nearest */
    for (k = 0; k < count; k++)
      if (row[k] == r && !(flags[k] & UI_TILE_FIXED))
      {
        int d = c < col[k] ? col[k] - c : c >= col[k] + span[k] ? c - (col[k] + span[k] - 1) : 0;
        if (d < best_d)
        {
          best = k;
          best_d = d;
        }
      }
    if (best >= 0)
      return best;
  }
  return picked;
}

/* One tile, its top at y: its name, then its value; picked: the plate, the words white; editing: the value
 * between chevrons. Returns 1 while a text in it scrolls (picked, too long). */
static int tile(int x, int y, int w, int h, const char *name, const char *value, int picked, int editing,
                unsigned ms)
{
  /* r19: its two lines centred in it, as an item's name is under its picture */
  u16 ink = picked ? UI_FOCUS_INK : UI_TEXT;
  char line[96];
  int nw, vw;
  if (picked)
    ui_rect(x - G_PLATE, y, w + 2 * G_PLATE, h, UI_ACCENT);
  y += (h - UI_TILE_BLOCK) / 2;   /* (a taller tile, UI_TILE_BLOCK_FILL: its words in its middle) */
  snprintf(line, sizeof(line), "%s", name);
  nw = ui_text_width(line, T_NFONT);
#if defined(NES_MENU_HOST)
  /* no name or value is ever cut: the PC build says so when one is (the PC tests fail a run that says anything
   * on stderr) */
  if (nw > w || ui_text_width(value, T_VFONT) + (editing ? T_EDIT : 0) > w)
    fprintf(stderr, "nes-menu: text cut short: %s: %s\n", name, value);
#endif
  if (!value[0])
  {
    /* r19: a tile that only opens something (KEYS, ABOUT): its name alone, in the tile's middle */
    if (nw <= w)
    {
      ui_text(x + (w - nw) / 2, y + T_ONE, line, T_NFONT, ink);
      return 0;
    }
    return ui_line_text(x, y + T_ONE, w, line, T_NFONT, ink, picked, ms);
  }
  if (nw <= w)
    ui_text(x + (w - nw) / 2, y + T_NAME, line, T_NFONT, ink);
  else
    ui_line_text(x, y + T_NAME, w, line, T_NFONT, ink, picked, ms);
  /* its value; being changed: between chevrons */
  snprintf(line, sizeof(line), editing ? "<%s>" : "%s", value);
  vw = ui_text_width(line, T_VFONT);
  if (vw <= w)
  {
    ui_text(x + (w - vw) / 2, y + T_VALUE, line, T_VFONT, ink);
    return 0;
  }
  return ui_line_text(x, y + T_VALUE, w, line, T_VFONT, ink, picked, ms);
}

/* Settings, the screen under the top row (r19): its options as tiles, the picked one the store's plate, its
 * value between chevrons while it is being changed. */
void ui_settings_draw(const struct ui_settings_view *v)
{
  u8 flags[UI_TILES_MAX] = { 0 }, row[UI_TILES_MAX] = { 0 }, col[UI_TILES_MAX], span[UI_TILES_MAX];
  int i, rows, count = v->count < UI_TILES_MAX ? v->count : UI_TILES_MAX, cols = UI_TILE_COLS;
  int pitch = UI_TILE_PITCH, block = UI_TILE_BLOCK;

  ui_begin();
  ui_menu_scrolls = 0;
  ui_fill(UI_BG);
  if (v->title)
    ui_header_from(v->from, v->title, NULL);   /* (a page of its own: Settings > More) */
  else
    ui_nav(v->nav, v->nav_count, v->nav_on, v->nav_focus);

  rows = ui_tiles_place(flags, count, cols, row, col, span);
  if (rows == UI_TILE_ROWS - 1)
  {
    /* three rows (nine tiles) fill the four's room */
    pitch = UI_TILE_PITCH_FILL;
    block = UI_TILE_BLOCK_FILL;
  }
  for (i = 0; i < count; i++)
  {
    const struct ui_tile *t = &v->tiles[i];
    int picked = i == v->picked && !v->nav_focus;
    ui_menu_scrolls |= tile(tile_x(cols, col[i]), TOP + row[i] * pitch, tile_w(cols, span[i]), block, t->name,
                            t->value, picked, picked && v->editing && t->value[0], v->picked_ms);
  }

  /* the band: what just happened, else the picked tile's one sentence, where it has one (r16: only where its
   * name and value can't say what it does) */
  if (v->status && v->status[0])
    ui_footer_status(v->status, UI_TEXT);
  else if (v->help && v->help[0])
    ui_footer_help(v->help);
  if (v->title)
    snprintf(ui_shown, sizeof(ui_shown), "%s:%d", v->name ? v->name : v->title, v->picked);
  else if (v->nav_focus)
    snprintf(ui_shown, sizeof(ui_shown), "main:%d", v->nav_on);
  else
    snprintf(ui_shown, sizeof(ui_shown), "Settings:%d", v->picked);
  ui_present();
}

/* ---- A page that is a list, tiles over it maybe (gpSP 2.0's ui_list_page_draw: Bluetooth, Controller) ---- */

#define PAGE_COLS 2

static int page_tiles(const struct ui_list_page_view *v)
{
  int n = v->tiles < v->count ? v->tiles : v->count;
  return n > UI_TILES_MAX ? UI_TILES_MAX : n;
}

static int page_tile_rows(const struct ui_list_page_view *v)
{
  int n = page_tiles(v);
  return (n + PAGE_COLS - 1) / PAGE_COLS;
}

int ui_list_page_lines(const struct ui_list_page_view *v)
{
  int rows = page_tile_rows(v);
  return rows ? (UI_FOOT_Y - 6 - (TOP + rows * UI_TILE_PITCH)) / RH : UI_LINES;
}

int ui_list_page_step(const struct ui_list_page_view *v, int picked, int dx, int dy)
{
  static const u8 flags[UI_TILES_MAX];
  int n = page_tiles(v), rows = page_tile_rows(v), k, tries;

  if (picked < n)
  {
    int row = picked / PAGE_COLS;
    if (dy > 0 && row == rows - 1)
    {
      /* down from the tiles' last row: the list's first line */
      for (k = n; k < v->count; k++)
        if (!v->lines[k].heading)
          return k;
      return picked;
    }
    if (dy < 0 && row == 0)
    {
      /* up from the first row: the list's last line */
      for (k = v->count - 1; k >= n; k--)
        if (!v->lines[k].heading)
          return k;
      return picked;
    }
    return ui_tile_step(flags, n, PAGE_COLS, picked, dx, dy);
  }
  if (!dy)
    return picked;
  for (k = picked, tries = 0; tries < v->count; tries++)
  {
    k += dy;
    if (k >= v->count || k < n)
    {
      /* past the list's end or its first line: the tiles (up: their last row's first; down: the first), or
       * round the list on a page with none */
      if (n)
        return dy > 0 ? 0 : (rows - 1) * PAGE_COLS;
      k = k < 0 ? v->count - 1 : 0;
    }
    if (!v->lines[k].heading)
      return k;
  }
  return picked;
}

void ui_list_page_draw(const struct ui_list_page_view *v)
{
  int i, n = page_tiles(v), top = TOP, lines = ui_list_page_lines(v), x0 = X0, x1 = X1;

  ui_begin();
  ui_fill(UI_BG);
  ui_menu_scrolls = 0;
  ui_header_from(v->from, v->title, v->note);
  /* the tiles first, two across; the list under them, from the tiles' plates' edges */
  for (i = 0; i < n; i++)
    ui_menu_scrolls |= tile(tile_x(PAGE_COLS, i % PAGE_COLS), TOP + (i / PAGE_COLS) * UI_TILE_PITCH,
                            tile_w(PAGE_COLS, 1), UI_TILE_BLOCK, v->lines[i].name, v->lines[i].kind, i == v->picked,
                            0, v->picked_ms);
  if (n)
  {
    top = TOP + page_tile_rows(v) * UI_TILE_PITCH;
    x0 = G_X(0);
    x1 = UI_W - G_X(0);
  }
  if (v->count <= n && v->empty)
    ui_wrap(x0, top + BASE, RH, x1 - x0, lines, v->empty, &ui_font_small, UI_TEXT);
  for (i = 0; i < lines && n + v->first + i < v->count; i++)
  {
    const struct ui_page_line *l = &v->lines[n + v->first + i];
    int y = top + i * RH, picked = n + v->first + i == v->picked && !l->heading;
    u16 ink = picked ? UI_FOCUS_INK : UI_TEXT;
    int right = x1 - (v->count - n > lines ? 6 : 0), kw;

    if (l->heading)
    {
      ui_label(x0, y + BASE, l->name, UI_MUTED);
      continue;
    }
    if (picked)
      ui_rect(G_PLATE, y, UI_W - 2 * G_PLATE, RH, UI_ACCENT);   /* (as wide as the tiles' plates) */
    if (l->kind[0])
    {
      kw = ui_text_width(ui_caps(l->kind), &ui_font_small);
      if (kw > (x1 - x0) / 2)
        kw = (x1 - x0) / 2;   /* at most half the line: cut, or scrolling while picked */
      ui_menu_scrolls |= ui_line_text(right - kw, y + BASE, kw, l->kind, &ui_font_small, ink, picked, v->picked_ms);
      right -= kw + 12;
    }
    ui_menu_scrolls |= ui_line_text(x0, y + BASE, right - x0, l->name, &ui_font_small, ink, picked, v->picked_ms);
  }
  if (v->count - n > lines)
    ui_scrollbar(UI_W - 2, top, top + lines * RH, v->first, lines, v->count - n);
  if (v->status && v->status[0])
    ui_footer_status(v->status, UI_TEXT);
  else if (v->help && v->help[0])
    ui_footer_help(v->help);
  else
  {
    int k = 0;
    while (v->keys && v->keys[2 * k])
      k++;
    ui_footer(v->keys, k);
  }
  snprintf(ui_shown, sizeof(ui_shown), "%s:%d", v->name ? v->name : "list", v->picked);
  ui_present();
}

/* ---- Settings > About ---- */

/* a label's worth each: what it is, which build, whose it is, who to thank. (The second column ten characters
 * in, 66, where gpSP's is at 64: "NESNSPIRE" is a letter longer than its longest label, and wants its space.) */
#define ABOUT_COL 66
void ui_about_draw(const char *(*lines)[2], int count)
{
  char fit[96];
  int i, y = LINE_BASE(0);

  ui_begin();
  ui_menu_scrolls = 0;
  ui_fill(UI_BG);
  ui_header_from("Settings", "About", NULL);
  for (i = 0; i < count && i < UI_ABOUT_LINES; i++, y += RH)
  {
    if (lines[i][0] && lines[i][0][0])
      ui_text(X0, y, ui_fit(lines[i][0], &ui_font_small, ABOUT_COL - 6, fit, sizeof(fit)), &ui_font_small, UI_TEXT);
    if (lines[i][1] && lines[i][1][0])
      ui_text(X0 + ABOUT_COL, y, ui_fit(lines[i][1], &ui_font_small, X1 - X0 - ABOUT_COL, fit, sizeof(fit)),
              &ui_font_small, UI_TEXT);
  }
  snprintf(ui_shown, sizeof(ui_shown), "About:0");
  ui_present();
}

/* ---- Keys (r19): the list of the buttons, and the calculator's keypad with every one where it is ----
 * Left, the buttons, a line each: its name, its key at the right. Right, the keypad of the TI-Nspire CX and CX II
 * as it is laid out (the touchpad in the middle of the top, the letters at the bottom), drawn in type alone: a
 * key that does nothing is its own name in grey; a key that does something is what it does, in black ("A", "ST",
 * an arrow); the picked line's key is the black block. The keys' numbers are gpSP's (its nspire_keys.h): they
 * only tie a row to its place in this table. */
#define KP_W 168
#define KP_X (X1 - KP_W)   /* its right edge on the right margin */
#define KP_Y TOP
#define KL_W (KP_X - 12)   /* the list's lines end here (their block 4 further) */

struct kp_key
{
  u8 key, x, y, w, h;
  const char *cap;        /* its own name, shown when nothing is on it */
};

static const struct kp_key kp_keys[] = {
  /* top: esc, scratchpad, tab | home, doc, menu */
  { 104, 0, 0, 24, 13, "esc" }, { 91, 0, 15, 24, 13, "pad" }, { 106, 0, 30, 24, 13, "tab" },
  { 10, 144, 0, 24, 13, "on" }, { 100, 144, 15, 24, 13, "doc" }, { 102, 144, 30, 24, 13, "menu" },
  /* under the touchpad */
  { 122, 0, 46, 24, 13, "ctrl" }, { 121, 30, 46, 32, 13, "shift" }, { 82, 106, 46, 32, 13, "var" },
  { 90, 144, 46, 24, 13, "del" },
  /* left: = trig, ^ x2, e^x 10^x, ( ) */
  { 72, 0, 62, 11, 13, "=" }, { 26, 13, 62, 11, 13, NULL }, { 74, 0, 77, 11, 13, "^" }, { 42, 13, 77, 11, 13, NULL },
  { 58, 0, 92, 11, 13, NULL }, { 27, 13, 92, 11, 13, NULL }, { 86, 0, 107, 11, 13, "(" }, { 84, 13, 107, 11, 13, ")" },
  /* right: templates catalog, * /, + -, enter */
  { 89, 144, 62, 11, 13, NULL }, { 88, 157, 62, 11, 13, NULL }, { 73, 144, 77, 11, 13, "*" },
  { 57, 157, 77, 11, 13, "/" }, { 99, 144, 92, 11, 13, "+" }, { 83, 157, 92, 11, 13, "-" },
  { 2, 144, 107, 24, 13, "ent" },
  /* the numbers */
  { 56, 30, 62, 32, 13, "7" }, { 103, 68, 62, 32, 13, "8" }, { 52, 106, 62, 32, 13, "9" },
  { 40, 30, 77, 32, 13, "4" }, { 87, 68, 77, 32, 13, "5" }, { 36, 106, 77, 32, 13, "6" },
  { 24, 30, 92, 32, 13, "1" }, { 101, 68, 92, 32, 13, "2" }, { 20, 106, 92, 32, 13, "3" },
  { 8, 30, 107, 32, 13, "0" }, { 85, 68, 107, 32, 13, "." }, { 4, 106, 107, 32, 13, "-" },
};

/* the letters: four rows of nine from y 123, 14 apart (keys 16 x 13, 19 apart) */
static const u8 kp_letters[4][9] = {
  { 41, 71, 70, 69, 67, 66, 65, 55, 9 },
  { 25, 54, 53, 51, 50, 49, 39, 38, 97 },
  { 123, 37, 35, 34, 33, 23, 22, 21, 1 },
  { 0, 19, 18, 17, 7, 6, 5, 5, 0 },
};
static const char *const kp_letter_caps[4][9] = {
  { "EE", "A", "B", "C", "D", "E", "F", "G", "?" },
  { NULL, "H", "I", "J", "K", "L", "M", "N", NULL },
  { ",", "O", "P", "Q", "R", "S", "T", "U", NULL },
  { NULL, "V", "W", "X", "Y", "Z", "space", NULL, NULL },
};

/* How a key is drawn: its own name; what is on it; the picked line's (the block). */
enum { KS_NONE, KS_MARK, KS_LIT };

static void kp_draw_key(int x, int y, int w, int h, int state, const struct ui_control_row *row, const char *cap)
{
  x += KP_X;
  y += KP_Y;
  if (row && state != KS_NONE)
  {
    /* what it does, as long as fits the key ("START", "ST"); on a key too narrow for either, the key's own
     * name, in the black of a key that does something (the list says what) */
    const char *m = row->mark;
    int mw;
    if (m && ui_text_width(m, &ui_font_small_strong) > w + 2)
    {
      m = row->mark_short ? row->mark_short : m;
      if (ui_text_width(m, &ui_font_small_strong) > w && cap)
        m = cap;
    }
    mw = m ? ui_text_width(m, &ui_font_small_strong) : 0;
    if (state == KS_LIT && mw > w)
      /* (NesNspire: a word a hair wider than its key, "MENU" on menu, has a block as wide as itself: in gpSP's
       * the word's first and last strokes are white on the white beside the block) */
      ui_rect(x + w / 2 + (w & 1) - mw / 2 - 1, y, mw + 2, h, UI_ACCENT);
    else if (state == KS_LIT)
      ui_rect(x, y, w, h, UI_ACCENT);
    if (m)
      ui_text_center(x + w / 2 + (w & 1), y + 10, m, &ui_font_small_strong, state == KS_LIT ? UI_ON_ACCENT : UI_TEXT);
  }
  else if (cap && ui_text_width(cap, &ui_font_small) <= w + 6)
    ui_text_center(x + w / 2 + (w & 1), y + 10, cap, &ui_font_small, UI_MUTED);
}

/* The row whose button is on key k, the picked one first. */
static int row_on_key(const struct ui_controls_view *v, int k)
{
  int i;
  if (!k)
    return -1;
#define ON_KEY(r) ((r)->key == k || (r)->key2 == k)
  if (v->picked >= 0 && v->picked < v->count && ON_KEY(&v->rows[v->picked]))
    return v->picked;
  for (i = 0; i < v->count; i++)
    if (ON_KEY(&v->rows[i]))
      return i;
#undef ON_KEY
  return -1;
}

static int key_state(const struct ui_controls_view *v, int k, const struct ui_control_row **row)
{
  int r = row_on_key(v, k);
  *row = r >= 0 ? &v->rows[r] : NULL;
  if (r < 0)
    return KS_NONE;
  return r == v->picked ? KS_LIT : KS_MARK;
}

/* The touchpad: its four edges are the arrow keys (113 up, 117 down, 119 left, 115 right), drawn as the other
 * keys are: what is on each (an arrow as they come), its own arrow in grey when nothing is. */
static void kp_touchpad(const struct ui_controls_view *v)
{
  static const char *const arrows[4] = { UI_ARROW_U, UI_ARROW_D, UI_ARROW_L, UI_ARROW_R };
  static const u8 keys[4] = { 113, 117, 119, 115 };
  static const s8 at[4][2] = { { 54, 0 }, { 54, 30 }, { 34, 15 }, { 74, 15 } };   /* each arrow's cell, 20 x 13 */
  const struct ui_control_row *row;
  int i;
  for (i = 0; i < 4; i++)
  {
    int st = key_state(v, keys[i], &row);
    kp_draw_key(30 + at[i][0] - 10, at[i][1], 20, 13, st, row, arrows[i]);
  }
}

static void kp_draw(const struct ui_controls_view *v)
{
  const struct ui_control_row *row;
  size_t i;
  int r, c;

  kp_touchpad(v);
  for (i = 0; i < sizeof(kp_keys) / sizeof(kp_keys[0]); i++)
  {
    const struct kp_key *k = &kp_keys[i];
    int st = key_state(v, k->key, &row);
    kp_draw_key(k->x, k->y, k->w, k->h, st, row, k->cap);
  }
  for (r = 0; r < 4; r++)
    for (c = 0; c < 9; c++)
    {
      int k = kp_letters[r][c], w = 16, st;
      if (!k || (c == 7 && r == 3))
        continue;
      if (c == 6 && r == 3)
        w = 35;   /* space: two keys wide */
      st = key_state(v, k, &row);
      kp_draw_key(c * 19, 123 + r * 14, w, 13, st, row, kp_letter_caps[r][c]);
    }
}

/* A line of the list: the name, its keys at the right ("NO KEY" in grey); w: where the line ends. */
static void keys_line(const struct ui_controls_view *v, int i, int y, int w)
{
  const struct ui_control_row *row = &v->rows[i];
  int focused = i == v->picked, rw, none = !row->key_text || !row->key_text[0];
  u16 fg = UI_TEXT;
  char fit[64];
  const char *text = row->key_text;

  if (focused)
  {
    ui_rect(4, y, w, RH, UI_ACCENT);
    fg = UI_FOCUS_INK;
  }
  if (focused && v->capturing)
    text = v->pad ? "Press a button" : "Press a key";
  else if (none)
  {
    /* (gpSP r19: "NO KEY", in grey; nothing when even that leaves the name no room) */
    text = v->pad ? "No button" : "No key";
    if (ui_text_width(ui_caps(row->name), &ui_font_small_strong) > w - 8 - ui_text_width(ui_caps(text), &ui_font_small) - 6)
      text = "";
  }
  rw = ui_text_width(ui_caps(text), &ui_font_small);
  ui_text(4 + w - 4 - rw, y + BASE, text, &ui_font_small, none && !focused ? UI_MUTED : fg);
  ui_text(X0, y + BASE, ui_fit(row->name, &ui_font_small_strong, w - 8 - rw - 6, fit, sizeof(fit)),
          &ui_font_small_strong, fg);
}

void ui_controls_draw(const struct ui_controls_view *v)
{
  /* the calculator's keys beside its keypad; a controller's the whole width */
  const int w = v->pad ? UI_W - 8 - 6 : KL_W;
  const int lines = v->count + (v->reset_row ? 1 : 0);
  int i, n = 0;

  ui_begin();
  ui_menu_scrolls = 0;
  ui_fill(UI_BG);
  ui_header_from("Settings", "Keys", v->note);

  for (i = v->first; i < lines && i < v->first + UI_CONTROLS_LINES; i++)
  {
    int y = TOP + (i - v->first) * RH;
    if (i == v->count)
    {
      /* RESET KEYS */
      u16 fg = UI_TEXT;
      if (i == v->picked)
      {
        ui_rect(4, y, w, RH, UI_ACCENT);
        fg = UI_FOCUS_INK;
      }
      ui_text(X0, y + BASE, "Reset keys", &ui_font_small_strong, fg);
      continue;
    }
    keys_line(v, i, y, w);
  }
  if (lines > UI_CONTROLS_LINES)
    ui_scrollbar(4 + w + 2, TOP, TOP + UI_CONTROLS_LINES * RH, v->first, UI_CONTROLS_LINES, lines);
  if (!v->pad)
    kp_draw(v);

  /* the band: what is waited for or what just happened; else the picked line's keys */
  if (v->band && v->band[0])
    ui_footer_status(v->band, UI_TEXT);
  else
  {
    while (v->keys && v->keys[2 * n])
      n++;
    ui_footer(v->keys, n);
  }
  snprintf(ui_shown, sizeof(ui_shown), v->capturing ? "keys_set:%d" : "keys:%d", v->picked);
  ui_present();
}
