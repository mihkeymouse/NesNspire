/* The calculator under NesNspire: a clock, the keys, and frames on the LCD. After the owner's PocketSNES
 * (frontend/platform_nspire.cpp) and ndspire (src/app/platform_nspire.c) ports, cut down to what a NES needs. */
#ifndef NES_PLATFORM_H
#define NES_PLATFORM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PLAT_W 320
#define PLAT_H 240

/* 0: the screen could not be set up (nothing was changed). */
int  plat_init(void);
void plat_shutdown(void);
/* Around an OS dialog (show_msgbox): the LCD as the OS has it, and ours again. */
void plat_suspend(void);
void plat_resume(void);

/* ---- the clock: 32768 ticks a second, wrapping. Without a timer that runs the ticks only move by waiting, so
 * a game is not held back (and runs as fast as it can). plat_wait_until never waits more than a second. */
uint32_t plat_ticks(void);
void     plat_wait_until(uint32_t tick);
int      plat_timer_runs(void);
uint32_t plat_time(void);            /* seconds since 1970 */
/* For the device layer (dev/dev_host.c): the timer as the OS had it (its raised interrupt cleared), once: after it
 * the ticks move only by waiting; the timer's kind and words as a line for the logs; six words of its block
 * (read only); the real-time clock's seconds; any key, the touchpad or On down right now. */
void     plat_timer_hand_back(void);
void     plat_timer_text(char *text, unsigned size);
void     plat_timer_words(uint32_t w[6]);
uint32_t plat_rtc_seconds(void);
int      plat_keys_raw(void);
uint32_t plat_cpu_mhz(void);         /* from the clock registers; 0 if not known */

/* ---- the keys: sampled by plat_poll, numbered 1 + the bit over the four keypad words at 0x900E0010 (the CX
 * and CX II layout; PocketSNES's and gpSP's numbers). The touchpad's arrows are the arrow keys. */
#define PK_ENTER  2
#define PK_HOME   10      /* the On key */
#define PK_S      23
#define PK_P      35
#define PK_L      49
#define PK_D      67
#define PK_DEL    90
#define PK_CLICK  98
#define PK_DOC    100
#define PK_MENU   102
#define PK_ESC    104
#define PK_TAB    106
#define PK_UP     113
#define PK_RIGHT  115
#define PK_DOWN   117
#define PK_LEFT   119
#define PK_SHIFT  121
#define PK_CTRL   122
#define PK_2      101
#define PK_4      40
#define PK_6      36
#define PK_8      103
void plat_poll(void);
int  plat_key_down(int key);
int  plat_key_pressed(int key);      /* went down at the last poll */

/* ---- frames.
 * A whole 320x240 5:6:5 landscape picture (the ROM list, the menu): */
void plat_present_screen(const uint16_t *screen);

/* A game's frame is written straight into the buffer the LCD will read, a word at a time and never read back
 * (the data cache only fills on reads; the LCD reads memory). Which kind of buffer depends on the calculator: */
enum {
  PLAT_LANDSCAPE,   /* 240 lines of 320 pixels: pixel ( x, y ) at [ y * 320 + x ] (a CX before hardware W) */
  PLAT_PORTRAIT,    /* 320 lines of 240: pixel ( x, y ) at [ x * 240 + 239 - y ] (the CX II, a hardware W CX) */
};
int plat_layout(void);
/* The buffer for the next frame, once the LCD is done reading it; black all over when it last held something
 * drawn for another 'look' (a number the caller changes when what lies around the picture changes). */
uint16_t *plat_frame_begin(uint32_t look);
/* A rectangle of a 320x240 landscape picture put into that buffer (the fps readout, a message). */
void plat_frame_overlay(const uint16_t *screen, int x, int y, int w, int h);
/* Black into a rectangle of it. */
void plat_frame_black(int x, int y, int w, int h);
/* Show it. */
void plat_frame_present(void);
/* How frames reach the LCD, for the log: "flip", "turned flip" or "lcd_blit". */
const char *plat_output_name(void);

/* ---- the fast screen: a CX before hardware W with its LCD reading 8-bit pixels through the LCD's own palette
 * of 256 colours (the mode Ndless's lcd_init(SCR_320x240_8) sets). A game's frame is then 240 lines of 320
 * bytes, half of what a 16-bit frame is. */
int plat_fast_screen(void);          /* 1: this calculator has it */
/* The buffer for the next frame, as plat_frame_begin (black is 0). *buffer: which of the three buffers it is;
 * *palette_lost: 1 when the LCD's palette holds nothing the caller wrote any more (the first frame, and the first
 * after any 16-bit picture). plat_frame_overlay, _black and _present do with it what they do with a 16-bit one:
 * what is laid over is shown in the 16 greys from PLAT_GRAY_FIRST on. */
#define PLAT_GRAY_FIRST 240
uint8_t *plat_frame_begin8(uint32_t look, int *buffer, int *palette_lost);
/* count colours (5:6:5) into the LCD's palette from index first on (1 .. PLAT_GRAY_FIRST - 1: 0 stays black) */
void plat_palette8(int first, const uint16_t *colors, int count);

#ifdef __cplusplus
}
#endif

#endif
