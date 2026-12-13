/* The menus' drawing kit: see nspire_ui.h.
 *
 * Lifted from the owner's gpSP port (r19, nspire_ui.c) for NesNspire's menu. The same code, less what only the
 * looks before "plain" used (the lit ground, the big words and their four cuts, giant numbers, the icons), the
 * paused GBA frame, GBA file names and the Bluetooth signal bars. gpSP's own headers (common.h, nspire.h,
 * nspire_gui_video.h) are replaced by menu_port.h: the frame comes from menu_port_screen and is shown by
 * menu_port_present. */

#include "nspire_ui.h"
#include "menu_port.h"

#include <stdio.h>
#include <string.h>

#include "nspire_ui_font.h"

u16 *ui_fb;
char ui_shown[32];
int ui_battery = -1;
int ui_charging;

/* ---- The look's colours ----
 * Black and white, as yeezy.com is: a white ground, black type, black
 * hairlines and outlines; the picked thing a black block with white type
 * on it. No light grey anywhere: the one grey is a dark one, and only for
 * what is deliberately in the back (r16: values and facts are black): the
 * tab you are not on and where a page is opened from, a list's section
 * names, the keys on the keypad that do nothing, what isn't there (the link
 * card's absent cable), the Controller page's raw details. */
#define C UI_RGB
#define PLAIN_THEME "Plain", \
  /* ground              ground (same)        tile (outlined)      line */ \
  C(0xFF, 0xFF, 0xFF), C(0xFF, 0xFF, 0xFF), C(0xFF, 0xFF, 0xFF), C(0x00, 0x00, 0x00), \
  /* muted               text2                text                 picked */ \
  C(0x54, 0x54, 0x54), C(0x00, 0x00, 0x00), C(0x00, 0x00, 0x00), C(0x00, 0x00, 0x00), \
  /* ink                 ink2                 destroys             on it */ \
  C(0xFF, 0xFF, 0xFF), C(0xFF, 0xFF, 0xFF), C(0x00, 0x00, 0x00), C(0xFF, 0xFF, 0xFF), \
  /* detail              mark                 label                second               shadow */ \
  C(0xFF, 0xFF, 0xFF), C(0x00, 0x00, 0x00), C(0x54, 0x54, 0x54), C(0x00, 0x00, 0x00), C(0xFF, 0xFF, 0xFF)

const struct ui_theme ui_themes[UI_THEMES] = { { PLAIN_THEME } };
const char *const ui_theme_names[UI_THEMES] = { "Plain" };
struct ui_theme ui_theme = { PLAIN_THEME };
#undef C

void ui_theme_set(unsigned n)
{
  ui_theme = ui_themes[n < UI_THEMES ? n : 0];
}

void ui_begin(void)
{
  ui_fb = menu_port_screen();
}

int ui_defer_present;

static void band_battery(void);

void ui_present(void)
{
  band_battery();
  if (!ui_defer_present)
    menu_port_present();
}

/* ---- Pixels ---- */

/* fg over bg, alpha 0-16, all three channels at once: the pixels spread to
 * 0x07E0F81F leave room for the products between the fields. */
static inline u16 blend(u16 bg, u16 fg, u32 a)
{
  u32 b = (bg | ((u32)bg << 16)) & 0x07E0F81Fu;
  u32 f = (fg | ((u32)fg << 16)) & 0x07E0F81Fu;
  u32 r = ((f * a + b * (16 - a)) >> 4) & 0x07E0F81Fu;
  return (u16)(r | (r >> 16));
}

/* 4-bit coverage -> alpha 0-16 */
static const u8 alpha16[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 9, 10, 11, 12, 13, 14, 15, 16 };

static int clip(int *x, int *y, int *w, int *h)
{
  if (*x < 0) { *w += *x; *x = 0; }
  if (*y < 0) { *h += *y; *y = 0; }
  if (*x + *w > UI_W) *w = UI_W - *x;
  if (*y + *h > UI_H) *h = UI_H - *y;
  return *w > 0 && *h > 0;
}

void ui_fill(u16 color)
{
  u32 c = color | ((u32)color << 16), *p = (u32 *)ui_fb;
  int n = UI_W * UI_H / 2;
  if ((size_t)ui_fb & 3)
  {
    /* (NesNspire: a frame that isn't on a 4-byte boundary: a pixel at a time) */
    ui_rect(0, 0, UI_W, UI_H, color);
    return;
  }
  while (n-- > 0)
    *p++ = c;
}

void ui_rect(int x, int y, int w, int h, u16 color)
{
  int i, j;
  if (!clip(&x, &y, &w, &h))
    return;
  for (j = 0; j < h; j++)
  {
    u16 *row = ui_fb + (y + j) * UI_W + x;
    for (i = 0; i < w; i++)
      row[i] = color;
  }
}

void ui_rect_alpha(int x, int y, int w, int h, u16 color, int alpha)
{
  int i, j;
  if (alpha >= 16)
  {
    ui_rect(x, y, w, h, color);
    return;
  }
  if (alpha <= 0 || !clip(&x, &y, &w, &h))
    return;
  for (j = 0; j < h; j++)
  {
    u16 *row = ui_fb + (y + j) * UI_W + x;
    for (i = 0; i < w; i++)
      row[i] = blend(row[i], color, (u32)alpha);
  }
}

void ui_hline(int x, int y, int w, u16 color)
{
  ui_rect(x, y, w, 1, color);
}

static void put(int x, int y, u16 color, int a)
{
  if (a <= 0 || x < 0 || y < 0 || x >= UI_W || y >= UI_H)
    return;
  ui_fb[y * UI_W + x] = a >= 16 ? color : blend(ui_fb[y * UI_W + x], color, (u32)a);
}

/* ---- Small corners ---- */

/* Coverage (0-16) of the pixels of a top-left corner of radius 1-3, from 4x4
 * points a pixel (worked out for a quarter circle of that radius). */
static const u8 corner1[1][1] = { { 10 } };
static const u8 corner2[2][2] = { { 3, 13 }, { 13, 16 } };
static const u8 corner3[3][3] = { { 0, 7, 14 }, { 7, 16, 16 }, { 14, 16, 16 } };

static int corner_cover(int i, int j, int r)
{
  switch (r)
  {
  case 1: return corner1[j][i];
  case 2: return corner2[j][i];
  default: return corner3[j][i];
  }
}

/* Coverage (0-16) of pixel (i, j) of a w x h rectangle with corners r. */
static int rr_cover(int i, int j, int w, int h, int r)
{
  int ci, cj;
  if (i < 0 || j < 0 || i >= w || j >= h)
    return 0;
  if (r <= 0)
    return 16;
  ci = i < r ? i : i >= w - r ? w - 1 - i : -1;
  cj = j < r ? j : j >= h - r ? h - 1 - j : -1;
  if (ci < 0 || cj < 0)
    return 16;
  return corner_cover(ci, cj, r);
}

void ui_rrect_alpha(int x, int y, int w, int h, int r, u16 color, int alpha)
{
  int j;
  if (r > 3)
    r = 3;
  if (r > w / 2)
    r = w / 2;
  if (r > h / 2)
    r = h / 2;
  if (r <= 0)
  {
    ui_rect_alpha(x, y, w, h, color, alpha);
    return;
  }
  /* the middle rows whole, the corner rows pixel by pixel */
  ui_rect_alpha(x, y + r, w, h - 2 * r, color, alpha);
  for (j = 0; j < h; j += j == r - 1 ? h - 2 * r + 1 : 1)
  {
    int i;
    ui_rect_alpha(x + r, y + j, w - 2 * r, 1, color, alpha);
    for (i = 0; i < r; i++)
    {
      put(x + i, y + j, color, rr_cover(i, j, w, h, r) * alpha / 16);
      put(x + w - 1 - i, y + j, color, rr_cover(w - 1 - i, j, w, h, r) * alpha / 16);
    }
  }
}

void ui_rrect(int x, int y, int w, int h, int r, u16 color)
{
  ui_rrect_alpha(x, y, w, h, r, color, 16);
}

void ui_rframe(int x, int y, int w, int h, int r, u16 color)
{
  int i, j;
  for (j = 0; j < h; j++)
    for (i = 0; i < w; i++)
    {
      int a;
      if (j > r && j < h - 1 - r && i > 0 && i < w - 1)
      {
        i = w - 2;   /* only the edges in the middle rows */
        continue;
      }
      a = rr_cover(i, j, w, h, r) - rr_cover(i - 1, j - 1, w - 2, h - 2, r > 1 ? r - 1 : 0);
      put(x + i, y + j, color, a);
    }
}

/* A filled circle (the controller's drawing): 4x4 points a pixel at its edge. */
void ui_disc(int cx2, int cy2, int r2, u16 color)
{
  /* centre and radius in half pixels */
  int x, y, x0 = (cx2 - r2) / 2 - 1, x1 = (cx2 + r2) / 2 + 1, y0 = (cy2 - r2) / 2 - 1, y1 = (cy2 + r2) / 2 + 1;
  for (y = y0; y <= y1; y++)
    for (x = x0; x <= x1; x++)
    {
      int n = 0, i, j;
      for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++)
        {
          int dx = (x * 8 + 2 * i + 1) - cx2 * 4, dy = (y * 8 + 2 * j + 1) - cy2 * 4;
          n += dx * dx + dy * dy <= r2 * r2 * 16;
        }
      put(x, y, color, n);
    }
}

/* ---- Text ---- */

static int clip_x0 = 0, clip_x1 = UI_W;

void ui_clip(int x0, int x1)
{
  clip_x0 = x0 < 0 ? 0 : x0;
  clip_x1 = x1 > UI_W ? UI_W : x1;
}

static int kern(const struct ui_font *f, int a, int b)
{
  u16 pair = (u16)((a << 8) | b);
  int lo = 0, hi = f->kern_count - 1;
  while (lo <= hi)
  {
    int mid = (lo + hi) / 2;
    if (f->kern[mid].pair == pair)
      return f->kern[mid].adjust;
    if (f->kern[mid].pair < pair)
      lo = mid + 1;
    else
      hi = mid - 1;
  }
  return 0;
}

static int code_of(unsigned char c)
{
  /* r19: no small letters, anywhere: every text is set in capitals, whatever it is given as (the owner:
   * "no lowercase letters"; mixed with capitals they read as two type sizes) */
  if (c >= 'a' && c <= 'z')
    return c - 'a' + 'A';
  if ((c >= 32 && c < 127) || (c >= 1 && c <= 8))
    return c;
  /* a non-breaking space (UI_NBSP) looks like a space */
  return c == '\t' || c == '\n' || c == 0xa0 ? ' ' : '?';
}

/* 4-bit rows (two pixels a byte) at x, y */
static void draw_bits(const u8 *bits, int w, int h, int x, int y, u16 color)
{
  int i, j, bpr = (w + 1) / 2;
  for (j = 0; j < h; j++, bits += bpr)
  {
    int py = y + j;
    u16 *row;
    if (py < 0 || py >= UI_H)
      continue;
    row = ui_fb + py * UI_W;
    for (i = 0; i < w; i++)
    {
      int px = x + i, a = (bits[i >> 1] >> ((i & 1) * 4)) & 15;
      if (!a || px < clip_x0 || px >= clip_x1)
        continue;
      row[px] = a == 15 ? color : blend(row[px], color, alpha16[a]);
    }
  }
}

/* Lays s out from x (in 1/64 pixel); draws it when draw is set. Returns the
 * pen's end, in 1/64 pixel. */
static int track64;   /* extra space after each character, in 1/64 pixel (ui_tracking) */

void ui_tracking(int extra64)
{
  track64 = extra64;
}

static int layout(int x64, int y, const char *s, const struct ui_font *f, u16 color, int draw)
{
  int pen = x64, prev = 0;
  for (; *s; s++)
  {
    int c = code_of((unsigned char)*s);
    if (prev >= 32 && c >= 32)
      pen += kern(f, prev, c);
    if (draw)
    {
      /* the pen to the nearest of the font's positions between pixels */
      /* (review, r19: a negative pen, a text running out of its place at the left, floors: C's % and / don't) */
      int q = (pen * f->phases + 32) >> 6;
      int ph = ((q % f->phases) + f->phases) % f->phases;
      const struct ui_glyph *g = &f->glyphs[c * f->phases + ph];
      if (g->w)
        draw_bits(f->bits + g->bits, g->w, g->h, (q - ph) / f->phases + g->x, y + g->y, color);
    }
    pen += f->advance[c] + track64;
    prev = c;
  }
  return pen;
}

#if defined(NES_MENU_HOST)
/* A test hook of the PC build (tests/menu/menu_test.c): every text drawn, so that the tests can see the words on
 * a screen, which its pictures alone don't say. Not in the calculator's build. */
void host_ui_text(const char *s) __attribute__((weak));
#endif

int ui_text(int x, int y, const char *s, const struct ui_font *f, u16 color)
{
#if defined(NES_MENU_HOST)
  if (host_ui_text)
    host_ui_text(s);
#endif
  return (layout(x * 64, y, s, f, color, 1) + 32) >> 6;
}

int ui_text_width(const char *s, const struct ui_font *f)
{
  return (layout(0, 0, s, f, 0, 0) + 32) >> 6;
}

int ui_text_right(int right, int y, const char *s, const struct ui_font *f, u16 color)
{
  return ui_text(right - ui_text_width(s, f), y, s, f, color);
}

int ui_text_center(int center, int y, const char *s, const struct ui_font *f, u16 color)
{
  return ui_text(center - ui_text_width(s, f) / 2, y, s, f, color);
}

/* ---- The three voices: big words, the plain cut (ui_text with ui_font_body), labels ---- */

const char *ui_caps(const char *s)
{
  static char out[6][200];
  static unsigned next;
  char *o = out[next++ % 6];
  size_t i;
  for (i = 0; s[i] && i + 1 < sizeof(out[0]); i++)
    o[i] = (char)(s[i] >= 'a' && s[i] <= 'z' ? s[i] - 'a' + 'A' : s[i]);
  o[i] = 0;
  return o;
}

#define LABEL_TRACK 0    /* a label: the monospaced capitals as they are */

int ui_label_width(const char *s)
{
  int w;
  track64 = LABEL_TRACK;
  w = ui_text_width(ui_caps(s), &ui_font_small_strong);
  track64 = 0;
  return w > 0 ? w - 1 : 0;   /* the space after the last letter isn't the word's */
}

int ui_label(int x, int y, const char *s, u16 color)
{
  int end;
  track64 = LABEL_TRACK;
  end = ui_text(x, y, ui_caps(s), &ui_font_small_strong, color);
  track64 = 0;
  return end - 1;
}

int ui_label_right(int right, int y, const char *s, u16 color)
{
  return ui_label(right - ui_label_width(s), y, s, color);
}

char *ui_fit(const char *s, const struct ui_font *f, int max_w, char *out, size_t size)
{
  /* (r16) each prefix's width measured once, as layout() adds it up (ui_text_width's of out cut there and
   * ended with "..." is end[len] and the ellipsis' advance: it kerns with nothing): the same cut as measuring
   * each shorter one again, in one pass */
  static int end[256];   /* (texts longer fall back to measuring each cut) */
  size_t len, n, i;
  int pen = 0, prev = 0, ell;
  snprintf(out, size, "%s", s);
  if (ui_text_width(out, f) <= max_w)
    return out;
  len = n = strlen(out);
  if (n < sizeof(end) / sizeof(end[0]))
  {
    end[0] = 0;
    for (i = 0; i < n; i++)
    {
      int c = code_of((unsigned char)out[i]);
      if (prev >= 32 && c >= 32)
        pen += kern(f, prev, c);
      pen += f->advance[c] + track64;
      prev = c;
      end[i + 1] = pen;
    }
    ell = f->advance[(unsigned char)UI_ELLIPSIS[0]] + track64;
  }
  else
    ell = -1;
  while (len > 0)
  {
    len--;
    while (len > 0 && (out[len - 1] == ' ' || out[len - 1] == ':' || out[len - 1] == ','))
      len--;
    if (len + 2 > size)
      continue;
    if (ell >= 0 && ((end[len] + ell + 32) >> 6) > max_w)
      continue;
    out[len] = UI_ELLIPSIS[0];
    out[len + 1] = 0;
    if (ell >= 0 || ui_text_width(out, f) <= max_w)
      return out;
  }
  out[0] = 0;
  return out;
}

/* A line of a wrapped text: from x, or centered on it; or nothing, when
 * center is -1 (ui_wrap_lines only counts the lines). */
static void wrap_line(int x, int y, const char *s, const struct ui_font *f, u16 color, int center)
{
  if (center < 0)
    return;
  if (center)
    ui_text_center(x, y, s, f, color);
  else
    ui_text(x, y, s, f, color);
}

static int wrap(int x, int y, int line_h, int max_w, int max_lines, const char *s, const struct ui_font *f,
                u16 color, int center)
{
  char line[330], word[80], trial[330];
  int lines = 0;

  line[0] = 0;
  while (lines < max_lines)
  {
    size_t n = 0;
    while (*s == ' ' || *s == '\n')
      s++;
    while (*s && *s != ' ' && *s != '\n' && n + 1 < sizeof(word))
      word[n++] = *s++;
    word[n] = 0;
    if (!n)
      break;
    snprintf(trial, sizeof(trial), "%s%s%s", line, line[0] ? " " : "", word);
    if (!line[0] || ui_text_width(trial, f) <= max_w)
    {
      snprintf(line, sizeof(line), "%s", trial);
      continue;
    }
    if (lines == max_lines - 1)
    {
      /* the last line that fits: what's left, cut short */
      char fitted[330];
      snprintf(trial, sizeof(trial), "%s %s%s", line, word, s);
#if defined(NES_MENU_HOST)
      /* For the PC tests: texts must fit their place. */
      if (center >= 0)
        fprintf(stderr, "nes-menu: text cut short: %s\n", trial);
#endif
      wrap_line(x, y + lines * line_h, ui_fit(trial, f, max_w, fitted, sizeof(fitted)), f, color, center);
      return lines + 1;
    }
    wrap_line(x, y + lines * line_h, line, f, color, center);
    lines++;
    snprintf(line, sizeof(line), "%s", word);
  }
  if (line[0] && lines < max_lines)
    wrap_line(x, y + lines++ * line_h, line, f, color, center);
  return lines;
}

int ui_wrap(int x, int y, int line_h, int max_w, int max_lines, const char *s, const struct ui_font *f,
            u16 color)
{
  return wrap(x, y, line_h, max_w, max_lines, s, f, color, 0);
}

int ui_wrap_center(int center, int y, int line_h, int max_w, int max_lines, const char *s,
                   const struct ui_font *f, u16 color)
{
  return wrap(center, y, line_h, max_w, max_lines, s, f, color, 1);
}

int ui_wrap_lines(int max_w, int max_lines, const char *s, const struct ui_font *f)
{
  return wrap(0, 0, 0, max_w, max_lines, s, f, 0, -1);
}

/* ---- Components ---- */

void ui_led(int x, int y, u16 color)
{
  ui_rect(x, y, 4, 4, color);
}

/* The battery, its right edge at right: the charge in figures ("82%", or
 * "64%+" while charging), red at 15% and below. Returns its left edge. */
static const char *battery_text(void)
{
  static char text[12];
  int level = ui_battery > 100 ? 100 : ui_battery;
  snprintf(text, sizeof(text), ui_charging ? "%d%%+" : "%d%%", level);
  return text;
}

/* r19: the battery is the band's right end on every screen (the top row is the tabs', the whole width): drawn
 * as the screen is shown (ui_present), over whatever reached that far. */
static void band_battery(void)
{
  int w;
  if (ui_battery < 0)
    return;
  w = ui_text_width(battery_text(), &ui_font_small);
  ui_rect(UI_W - UI_MARGIN - w - 6, UI_FOOT_Y, w + 6 + UI_MARGIN, UI_H - UI_FOOT_Y, UI_BG);
  ui_text(UI_W - UI_MARGIN - w, UI_FOOT_BASE, battery_text(), &ui_font_small, UI_TEXT);
}

/* Where the band's words end: the right margin, or before the battery. */
static int band_right(void)
{
  if (ui_battery < 0)
    return UI_W - UI_MARGIN;
  return UI_W - UI_MARGIN - ui_text_width(battery_text(), &ui_font_small) - 12;
}

int ui_header_battery(int right)
{
  return right;   /* (r19: the battery is in the band) */
}

/* r19: the top row of a page: where it is, as a path. The steps before the last in grey with the slashes, the
 * last one black; a step too long is cut ("..."): one before the last to 100 px, the last to what is left. A
 * note at the right, in the regular weight. */
void ui_path(const char *path, const char *note)
{
  char step[96], fit[96];
  int right = UI_W - UI_MARGIN, x = UI_MARGIN;
  const char *p = path ? path : "";

  if (note && note[0])
  {
    const char *n = ui_fit(note, &ui_font_small, 150, fit, sizeof(fit));
    right -= ui_text_width(n, &ui_font_small);
    ui_text(right, UI_HEAD_BASE, n, &ui_font_small, UI_TEXT);
    right -= 12;
  }
  while (*p)
  {
    const char *slash = strchr(p, '/');
    size_t n = slash ? (size_t)(slash - p) : strlen(p);
    snprintf(step, sizeof(step), "%.*s", (int)n, p);
    if (slash)
    {
      /* (review, r19: a step before the last in what the note leaves, 100 px at most, room kept for the slash
       * and a few letters of the last step: the path ran over the note) */
      int room = right - x - ui_text_width(" / ", &ui_font_small) - 40;
      if (room > 100)
        room = 100;
      if (room < 14)
        break;
      x = ui_text(x, UI_HEAD_BASE, ui_fit(step, &ui_font_small_strong, room, fit, sizeof(fit)), &ui_font_small_strong,
                  UI_MUTED);
      x = ui_text(x, UI_HEAD_BASE, " / ", &ui_font_small, UI_MUTED);
      p = slash + 1;
    }
    else
    {
      ui_text(x, UI_HEAD_BASE, ui_fit(step, &ui_font_small_strong, right - x, fit, sizeof(fit)), &ui_font_small_strong,
              UI_TEXT);
      break;
    }
  }
}

void ui_header_from(const char *from, const char *title, const char *note)
{
  char path[200];
  snprintf(path, sizeof(path), "%s%s%s", from && from[0] ? from : "", from && from[0] ? "/" : "", title ? title : "");
  ui_path(path, note);
}

void ui_header(const char *title, const char *note)
{
  ui_path(title, note);
}

/* r19: the top row of every top-level screen, as the site's: a word in each corner (the first name at the left
 * margin, the last at the right one) and the selector between them, centred (the names between: "SAVES GAMES",
 * or "GAMES" alone). */
void ui_nav(const char *const *names, int count, int on, int focus)
{
  const struct ui_font *f = &ui_font_small_strong;
  int widths[12], xs[12], total = 0, i, x;
  const int gap = 14;
  if (count > 12)
    count = 12;
  for (i = 0; i < count; i++)
    widths[i] = ui_text_width(names[i], f);
  for (i = 1; i < count - 1; i++)
    total += widths[i] + (i > 1 ? gap : 0);
  if (count == 1)
    xs[0] = (UI_W - widths[0]) / 2;
  else if (count > 1)
  {
    xs[0] = UI_MARGIN;
    xs[count - 1] = UI_W - UI_MARGIN - widths[count - 1];
    for (i = 1, x = (UI_W - total) / 2; i < count - 1; i++)
    {
      xs[i] = x;
      x += widths[i] + gap;
    }
  }
  for (i = 0; i < count; i++)
  {
    u16 ink = focus ? UI_TEXT : i == on ? UI_TEXT : UI_MUTED;
    if (focus && i == on)
    {
      ui_rect(xs[i] - 4, UI_HEAD_Y, widths[i] + 7, UI_LINE_H, UI_ACCENT);
      ink = UI_FOCUS_INK;
    }
    ui_text(xs[i], UI_HEAD_BASE, names[i], f, ink);
  }
}

/* A red tile, as a seed or a score is shown: full red at its top, a third
 * darker at its bottom. */
u16 ui_focus(int x, int y, int w, int h)
{
  int j;
  (void)j;
  ui_rect(x, y, w, h, UI_FOCUS);
  return UI_FOCUS_INK;
}

int ui_key_hint(int x, int baseline, const char *key)
{
  return ui_text(x, baseline, key, &ui_font_small_strong, UI_TEXT);
}

/* enter and esc do the same on every screen (enter does, esc goes back):
 * they aren't said, unless the screen asks with a '!' before the key
 * ("!enter", "Mark": here enter does something else). */
static int key_said(const char *key)
{
  return strcmp(key, "enter") && strcmp(key, "esc");
}

static const char *key_name_of(const char *key)
{
  return key[0] == '!' ? key + 1 : key;
}

static int legend_width(const char *key, const char *what)
{
  /* A key that says what it does can stand alone. */
  return ui_text_width(key_name_of(key), &ui_font_small_strong) + (what[0] ? 5 + ui_text_width(what, &ui_font_small) : 0);
}

static int legend_at(int x, int base, const char *key, const char *what);
#define legend(x, key, what) legend_at(x, UI_FOOT_BASE, key, what)

/* The band's key hints: the key, a 5 px gap, its action in capitals; the pairs 12 apart, from the left
 * margin, while they fit. The same on every screen (the managers' column of actions too). */
#define LEGEND_GAP 12

static int legend_at(int x, int base, const char *key, const char *what)
{
  int end = ui_key_hint(x, base, key_name_of(key));
  return what[0] ? ui_text(end + 5, base, what, &ui_font_small, UI_TEXT) : end;
}

void ui_footer(const char *const *pairs, int count)
{
  int k, x = UI_MARGIN;
  ui_rect(0, UI_FOOT_Y, UI_W, UI_H - UI_FOOT_Y, UI_BG);
  for (k = 0; k < count; k++)
    if (key_said(pairs[2 * k]) && x + legend_width(pairs[2 * k], pairs[2 * k + 1]) <= band_right())
      x = legend(x, pairs[2 * k], pairs[2 * k + 1]) + LEGEND_GAP;
}

int ui_keys_column(int x, int y, const char *const *pairs)
{
  int r;
  for (r = 0; pairs && pairs[r] && y <= UI_FOOT_Y - 6; r += 2, y += UI_LINE_H)
    legend_at(x, y, pairs[r], pairs[r + 1]);
  return y;
}

void ui_footer_status(const char *text, u16 color)
{
  char fit[96];
  /* over the keys: what just happened matters more. In capitals, as every word of the band; cut ("...") when
   * even that is too long (the PC build says so: a text must fit its place). */
  ui_rect(0, UI_FOOT_Y, UI_W, UI_H - UI_FOOT_Y, UI_BG);
  if (ui_text_width(text, &ui_font_small) > band_right() - UI_MARGIN)
  {
#if defined(NES_MENU_HOST)
    fprintf(stderr, "nes-menu: text cut short: %s\n", text);
#endif
    text = ui_fit(text, &ui_font_small, band_right() - UI_MARGIN, fit, sizeof(fit));
  }
  ui_text(UI_MARGIN, UI_FOOT_BASE, text, &ui_font_small, color);
}

void ui_footer_help(const char *text)
{
  /* one sentence, as it is written, black: the band's one line (r16: "only when the label and value still
   * can't say what it does"; never two lines, never grey) */
  ui_rect(0, UI_FOOT_Y, UI_W, UI_H - UI_FOOT_Y, UI_BG);
  ui_wrap(UI_MARGIN, UI_FOOT_BASE, UI_LINE_H, band_right() - UI_MARGIN, 1, text, &ui_font_small, UI_TEXT);
}

/* r19: the band of a screen of items: at its left what the picked one is (its facts, in the regular weight), at
 * its right, before the battery, the keys that aren't obvious: as many of the pairs as fit beside the facts, the
 * first ones first. */
void ui_band(const char *left, const char *const *pairs, int count)
{
  int x = UI_MARGIN, right = band_right(), k, n = 0, w = 0, room;
  char fit[96];
  ui_rect(0, UI_FOOT_Y, UI_W, UI_H - UI_FOOT_Y, UI_BG);
  if (left && left[0])
  {
    const char *t = ui_fit(left, &ui_font_small, right - UI_MARGIN, fit, sizeof(fit));
    x = ui_text(UI_MARGIN, UI_FOOT_BASE, t, &ui_font_small, UI_TEXT) + 16;
  }
  room = right - x;
  for (k = 0; k < count; k++)
  {
    int lw = legend_width(pairs[2 * k], pairs[2 * k + 1]) + (n ? LEGEND_GAP : 0);
    if (w + lw > room)
      break;
    w += lw;
    n++;
  }
  for (k = 0, x = right - w; k < n; k++)
    x = legend(x, pairs[2 * k], pairs[2 * k + 1]) + LEGEND_GAP;
}

void ui_footer_note(const char *text)
{
  int right = band_right(), w = ui_text_width(text, &ui_font_small);
  ui_rect(right - w - 6, UI_FOOT_Y, w + 6, UI_H - UI_FOOT_Y, UI_BG);
  ui_text(right - w, UI_FOOT_BASE, text, &ui_font_small, UI_TEXT);
}

static const u8 chevron[9][5] = {
  { 0, 0, 0, 1, 0 }, { 0, 0, 3, 16, 4 }, { 0, 1, 14, 11, 0 }, { 0, 10, 15, 1, 0 }, { 3, 16, 5, 0, 0 },
  { 0, 13, 13, 0, 0 }, { 0, 2, 15, 8, 0 }, { 0, 0, 6, 16, 4 }, { 0, 0, 0, 5, 0 },
};

void ui_chevrons(int left, int right, int y, u16 color)
{
  int i, j;
  for (j = 0; j < 9; j++)
    for (i = 0; i < 5; i++)
    {
      put(left + i, y + j, color, chevron[j][i]);
      put(right - 1 - i, y + j, color, chevron[j][i]);
    }
}

void ui_progress(int x, int y, int w, u32 done, u32 total)
{
  int d = total ? (int)((unsigned long long)w * (done > total ? total : done) / total) : 0;
  ui_rect(x, y, d, 6, UI_MARK);
}

void ui_scrollbar(int x, int y0, int y1, int first, int shown, int count)
{
  int track = y1 - y0, bar, top;
  if (count <= shown)
    return;
  bar = track * shown / count;
  if (bar < 12)
    bar = 12;
  top = (track - bar) * first / (count - shown);
  ui_rect(x - 1, y0 + top, 3, bar, UI_TEXT);   /* where these are: a black bar, no track (r16: no rules) */
}

/* ---- Pictures ---- */

void ui_blit(int x, int y, const u16 *src, int w, int h, int pitch)
{
  int j, x0 = x, y0 = y, cw = w, ch = h;
  if (!clip(&x0, &y0, &cw, &ch))
    return;
  src += (y0 - y) * pitch + (x0 - x);
  for (j = 0; j < ch; j++)
    memcpy(ui_fb + (y0 + j) * UI_W + x0, src + j * pitch, (size_t)cw * 2);
}

/* A picture stands by itself: no edge round it. */
void ui_picture(int x, int y, const u16 *src, int w, int h, int pitch)
{
  ui_blit(x, y, src, w, h, pitch);
}

/* A 5:6:5 pixel spread over 32 bits (green on top), so the three fields
 * have room to be multiplied by up to 32 and summed at once. */
#define SPREAD_MASK 0x07E0F81Fu
#define SPREAD(p) (((u32)(p) | (u32)(p) << 16) & SPREAD_MASK)

/* The source pixels under output pixel i of n (out of m), and how much of
 * each (in 1/256 of the output pixel): at most 8. */
static int spans(int i, int n, int m, int *first, int *weight)
{
  int a = i * m * 256 / n, b = (i + 1) * m * 256 / n;   /* in 1/256 source pixel */
  int k = 0, s = a >> 8, total = b - a;
  *first = s;
  while (s * 256 < b && k < 8)
  {
    int lo = s * 256 > a ? s * 256 : a, hi = (s + 1) * 256 < b ? (s + 1) * 256 : b;
    weight[k++] = (hi - lo) * 256 / total;
    s++;
  }
  return k;
}

/* The same in 1/32, summing to 32, for spread pixels (SPREAD). */
static int spans32(int i, int n, int m, int *first, int *weight)
{
  int k = spans(i, n, m, first, weight), j, sum = 0, big = 0;
  for (j = 0; j < k; j++)
  {
    weight[j] = (weight[j] + 4) >> 3;
    sum += weight[j];
    if (weight[j] > weight[big])
      big = j;
  }
  weight[big] += 32 - sum;
  return k;
}

/* Across, then down: each source line's pixels across once (kept for the
 * output lines that share it), on spread pixels, a field's sum at most 31
 * times 32. The CPU has no divide: the spans are worked out once. Each
 * source line is spread once (not once for each output pixel over it), the
 * weights are bytes (they fit the 8 KB data cache with the lines), and the
 * usual counts (one to three pixels across or lines down) have their own
 * code: the same sums, 1.3-2.4x faster (the menu's opening, the list's
 * pictures, a save's picture). Sources up to SCALE_SRC_MAX pixels wide (the
 * widest is the screen's 320). */
#define SCALE_SRC_MAX 512
/* (one copy: the compiler would make one for each set of sizes it sees) */
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noclone, noinline))
#endif
void ui_scale(u16 *dst, int dw, int dh, const u16 *src, int sw, int sh, int pitch)
{
  static u16 xfirst[UI_W];
  static u8 xcount[UI_W], xweight[UI_W][8];
  static u32 across[8][UI_W], spread[SCALE_SRC_MAX];
  int across_of[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
  int x, y, i, j, w[8], last = 0;
  /* the lines across kept: 4 (5 KB: they stay in the data cache) while an
   * output line takes at most 4 source lines, which it does up to 2:1 */
  int ring = sh <= 2 * dh ? 3 : 7;

  if (dw <= 0 || dw > UI_W || sw > SCALE_SRC_MAX)
    return;
  for (x = 0; x < dw; x++)
  {
    int first, n = spans32(x, dw, sw, &first, w);
    xfirst[x] = (u16)first;
    xcount[x] = (u8)n;
    for (i = 0; i < n; i++)
      xweight[x][i] = (u8)w[i];
    if (first + n > last)
      last = first + n;
  }
  for (y = 0; y < dh; y++)
  {
    int fy, wy[8], ny = spans32(y, dh, sh, &fy, wy);
    u16 *out = dst + y * dw;
    for (j = 0; j < ny; j++)
    {
      int line = fy + j;
      u32 *a = across[line & ring];
      const u16 *in = src + line * pitch;
      if (across_of[line & ring] == line)
        continue;
      across_of[line & ring] = line;
      for (i = xfirst[0]; i < last; i++)
        spread[i] = SPREAD(in[i]);
      for (x = 0; x < dw; x++)
      {
        const u32 *p = spread + xfirst[x];
        const u8 *wx = xweight[x];
        u32 sum;
        switch (xcount[x])
        {
          case 1:
            a[x] = p[0];   /* its weight is 32: the sum shifted back is the pixel */
            continue;
          case 2:
            sum = p[0] * wx[0] + p[1] * wx[1];
            break;
          case 3:
            sum = p[0] * wx[0] + p[1] * wx[1] + p[2] * wx[2];
            break;
          default:
            sum = 0;
            for (i = 0; i < xcount[x]; i++)
              sum += p[i] * wx[i];
            break;
        }
        a[x] = (sum >> 5) & SPREAD_MASK;
      }
    }
    if (ny == 1)
    {
      const u32 *a0 = across[fy & ring];
      for (x = 0; x < dw; x++)
        out[x] = (u16)(a0[x] | a0[x] >> 16);
    }
    else if (ny == 2)
    {
      const u32 *a0 = across[fy & ring], *a1 = across[(fy + 1) & ring];
      u32 w0 = (u32)wy[0], w1 = (u32)wy[1];
      for (x = 0; x < dw; x++)
      {
        u32 v = ((a0[x] * w0 + a1[x] * w1) >> 5) & SPREAD_MASK;
        out[x] = (u16)(v | v >> 16);
      }
    }
    else if (ny == 3)
    {
      const u32 *a0 = across[fy & ring], *a1 = across[(fy + 1) & ring], *a2 = across[(fy + 2) & ring];
      u32 w0 = (u32)wy[0], w1 = (u32)wy[1], w2 = (u32)wy[2];
      for (x = 0; x < dw; x++)
      {
        u32 v = ((a0[x] * w0 + a1[x] * w1 + a2[x] * w2) >> 5) & SPREAD_MASK;
        out[x] = (u16)(v | v >> 16);
      }
    }
    else
      for (x = 0; x < dw; x++)
      {
        u32 sum = 0, v;
        for (j = 0; j < ny; j++)
          sum += across[(fy + j) & ring][x] * (u32)wy[j];
        v = (sum >> 5) & SPREAD_MASK;
        out[x] = (u16)(v | v >> 16);
      }
  }
}


void ui_picture_fit(int x, int y, int dw, int dh, const u16 *src, int sw, int sh, int pitch, int grey)
{
  /* (NesNspire: UI_FIT_MAX pixels, a tile's, where gpSP keeps a whole screen's 150 KB: nothing larger is drawn
   * here) */
  static u16 buf[UI_FIT_MAX];
  int i, n = dw * dh;
  if (dw <= 0 || dh <= 0 || n > UI_FIT_MAX)
    return;
  if (dw == sw && dh == sh && !grey)
  {
    ui_blit(x, y, src, dw, dh, pitch);   /* its own size: as it is */
    return;
  }
  if (dw == sw && dh == sh)
  {
    for (i = 0; i < dh; i++)
      memcpy(buf + i * dw, src + i * pitch, (size_t)dw * 2);
  }
  else
    ui_scale(buf, dw, dh, src, sw, sh, pitch);
  if (grey)
    for (i = 0; i < n; i++)
    {
      /* its light (green counted most, as the eye does): a black and white print, not washed out */
      u16 c = buf[i];
      int l = (((c >> 11) << 3) * 77 + (((c >> 5) & 63) << 2) * 150 + ((c & 31) << 3) * 29) >> 8;
      buf[i] = UI_RGB(l, l, l);
    }
  ui_blit(x, y, buf, dw, dh, dw);
}

/* ---- When ---- */

/* Month and day of a day number (days since 1970-01-01), civil calendar. */
static void civil(long days, int *month, int *day)
{
  long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
  long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy;
  long mp, d;
  doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  *day = (int)d;
  *month = (int)(mp < 10 ? mp + 3 : mp - 9);
}

void ui_when(long then, long now, int style, char *out, size_t size)
{
  static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  static const char weekdays[] = "SunMonTueWedThuFriSat";
  long diff = now - then, d_now = now / 86400, d_then = then / 86400, gone = d_now - d_then;
  int month, day;

  out[0] = 0;
  if (then < 1577836800L || diff < -120)   /* not known: before 2020, or from the future */
    return;
  if (diff < 0)
    diff = 0;
  if (diff < 60)
    snprintf(out, size, "Now");   /* one word for it, in the list, the card and the strip */
  else if (diff < 3600)
    snprintf(out, size, style ? "%ld min" : "%ld min ago", diff / 60);
  else if (diff < 86400)
    snprintf(out, size, style ? "%ld h" : (diff < 7200 ? "%ld hour ago" : "%ld hours ago"), diff / 3600);
  else if (gone == 1 && !style)
    snprintf(out, size, "Yesterday");
  else if (gone < 7 && style)
    snprintf(out, size, "%.3s", weekdays + ((d_then + 4) % 7) * 3);
  else if (gone < 7)
    snprintf(out, size, "%ld days ago", gone);
  else if (gone < 14 && !style)
    snprintf(out, size, "Last week");
  else
  {
    civil(d_then, &month, &day);
    snprintf(out, size, "%.3s %d", months + (month - 1) * 3, day);
  }
}

/* ---- Widgets of the grid (r16) ---- */

int ui_tabs(int x, int y, const char *const *names, int count, int on)
{
  int i, end = x;
  for (i = 0; i < count; i++)
  {
    if (i)
      x = end + 12;
    end = ui_label(x, y, names[i], i == on ? UI_TEXT : UI_MUTED);   /* (no rule: black is "here") */
  }
  return end;
}

/* r19: a text too long for its place, picked: it waits a second, then runs to the left a pixel at a time,
 * 30 px a second, and comes round again from the right after a gap of UI_MARQUEE_GAP (the owner: "smooth and
 * wrap around"; until r19 it jumped a whole character at a time, stopped at its end and started over). How far
 * it has run after ms, 0 to period - 1 (period: the text's width and the gap); each time round it waits its
 * second again at the start. */
#define UI_MARQUEE_GAP 24
int ui_scroll_after(unsigned ms, int period)
{
  unsigned loop, t;
  if (period <= 0)
    return 0;
  loop = 1000 + (unsigned)period * 1000 / 30;
  t = ms % loop;
  if (t <= 1000)
    return 0;
  t = (t - 1000) * 30 / 1000;
  return t >= (unsigned)period ? 0 : (int)t;
}

int ui_line_text(int x, int y, int w, const char *s, const struct ui_font *f, u16 color, int picked,
                 unsigned ms)
{
  char fit[200];
  int tw = ui_text_width(s, f), moved, c0 = clip_x0, c1 = clip_x1;
  if (tw <= w)
  {
    ui_text(x, y, s, f, color);
    return 0;
  }
  if (!picked)
  {
    ui_text(x, y, ui_fit(s, f, w, fit, sizeof(fit)), f, color);
    return 0;
  }
  /* the whole text, drawn only inside its place, and once more a gap behind it: the one that leaves at the
   * left is the one that comes in at the right */
  moved = ui_scroll_after(ms, tw + UI_MARQUEE_GAP);
  ui_clip(x > c0 ? x : c0, x + w < c1 ? x + w : c1);
  ui_text(x - moved, y, s, f, color);
  if (moved && x - moved + tw + UI_MARQUEE_GAP < x + w)
    ui_text(x - moved + tw + UI_MARQUEE_GAP, y, s, f, color);
  clip_x0 = c0;
  clip_x1 = c1;
  return 1;
}

int ui_list_line(int y, const char *name, const char *value, int picked, int heading, unsigned ms)
{
  const int x1 = UI_W - UI_MARGIN;
  u16 ink = UI_TEXT, ink2 = UI_TEXT;
  int room = x1 - UI_MARGIN, w;
  if (heading)
  {
    /* a section's name: grey capitals on the line's baseline */
    ui_label(UI_MARGIN, y + UI_LINE_BASE, name, UI_MUTED);
    return 0;
  }
  if (picked)
  {
    ui_rect(4, y, UI_W - 8, UI_LINE_H, UI_FOCUS);
    ink = ink2 = UI_FOCUS_INK;
  }
  if (value && value[0])
  {
    w = ui_text_width(value, &ui_font_small);
    ui_text(x1 - w, y + UI_LINE_BASE, value, &ui_font_small, ink2);
    room -= w + 12;
  }
  return ui_line_text(UI_MARGIN, y + UI_LINE_BASE, room, name, &ui_font_small, ink, picked, ms);
}
