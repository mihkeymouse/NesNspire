/* What is drawn over the game (nes_menu.h): the speed at the top left ("FPS: 60") and a message at the bottom
 * left ("SAVED", "SLOT 3 LOADED"), as gpSP has them (its nspire_osd.c, r16): the menus' type (IBM Plex Mono
 * Medium, 11 px, capitals), white on a black plate NES_OSD_H rows high and as wide as the words, in the screen's
 * corner. gpSP has black bands above and below its 3:2 picture for them; a NES picture fills the screen's
 * height, so the plate is over the picture, as gpSP's is over a picture that fills the screen. Nothing else of
 * the frame is touched. */

#include "nes_menu.h"
#include "menu_port.h"
#include "nspire_ui.h"

#include <stdio.h>
#include <string.h>

#define OSD_FONT_BASE 10    /* the text's baseline in the plate */
#define OSD_LINE_W 316      /* the plate's one line at its longest */
#define OSD_WHITE 0xFFFFu
#define OSD_TEXT_MAX 64
#define TICK_HZ 32768u

/* text on its plate, the plate's top-left at (0, y) of frame */
static void plate(uint16_t *frame, int y, const char *text)
{
  u16 *saved = ui_fb;
  char fit[OSD_TEXT_MAX + 8];
  int w;

  text = ui_caps(text);
  /* a text longer than the line ends in "..." rather than in a letter */
  if (ui_text_width(text, &ui_font_small_strong) > OSD_LINE_W)
    text = ui_fit(text, &ui_font_small_strong, OSD_LINE_W, fit, sizeof(fit));
  w = ui_text_width(text, &ui_font_small_strong) + 4;
  ui_fb = frame;
  ui_clip(0, UI_W);
  ui_rect(0, y, w, NES_OSD_H, 0);
  ui_text(2, y + OSD_FONT_BASE, text, &ui_font_small_strong, OSD_WHITE);
  ui_fb = saved;
}

void nes_osd_fps(uint16_t *frame, int fps)
{
  char text[16];
  if (!frame)
    return;
  /* each number after its name and a colon */
  snprintf(text, sizeof(text), "FPS: %d", fps < 0 ? 0 : fps > 999 ? 999 : fps);
  plate(frame, 0, text);
}

/* ---- The message: its words and its clock ----
 * r16: a message is up for as long as it takes to read: a second and 70 ms a character (about 14 a second, in
 * capitals), 2 s at the least. */
static char said[OSD_TEXT_MAX];
static uint32_t said_at, said_for;
static int said_on;

void nes_osd_message(const char *text)
{
  unsigned ms;
  if (!text || !text[0])
  {
    said_on = 0;
    return;
  }
  snprintf(said, sizeof(said), "%s", text);
  ms = 1000u + 70u * (unsigned)strlen(said);
  if (ms < 2000u)
    ms = 2000u;
  said_for = ms * (TICK_HZ / 8) / 125;   /* ms * 32768 / 1000 */
  said_at = menu_port_ticks();
  said_on = 1;
}

int nes_osd_active(void)
{
  if (said_on && (uint32_t)(menu_port_ticks() - said_at) >= said_for)
    said_on = 0;
  return said_on;
}

void nes_osd_toast(uint16_t *frame, const char *text)
{
  if (!frame)
    return;
  if (!text)
  {
    /* the message said with nes_osd_message, while it is up */
    if (!nes_osd_active())
      return;
    text = said;
  }
  if (text[0])
    plate(frame, UI_H - NES_OSD_H, text);
}
