/* USB sound and USB controllers for NesNspire: all the frontend calls of the device layer (src/ndless/dev: gpSP's, vendored; its
 * README.md). On the calculator dev/devices_nspire.c is behind these; on the PC tests/frontend/fake_devices.c, which
 * has the same sound path (nes_sound.c) and a pretend adapter.
 *
 * The rules the calls keep (gpSP's frame-loop contract, ps-port/notes/gpsp-devices.md 3.1):
 *  - devices_first() is main's first act, devices_start() follows the platform's start, devices_quit() comes after
 *    the last file is written and before the screen goes back; main then returns (the layer's exit handlers run,
 *    the hand-back of the timer and the OS's keypad last).
 *  - A game frame, at the vertical blank: devices_frame_end() (always, sound or not), devices_poll(1) with the
 *    keypad's read, devices_frame(mode), nes_sound_listening from devices_sound_wanted(), then the frame's time:
 *    devices_os_time(due, paced) and the platform's wait (it sleeps in the OS while a device wants it), then
 *    devices_os_point(DEVICES_OSP_START). Around a picture's flip DEVICES_OSP_PRESENT and DEVICES_OSP_FLIP.
 *  - A menu: devices_pause() as the game stops, devices_menu_tick() with every key read.
 *  - A file written while a game is open: devices_write_begin() ... devices_write_end() around it.
 * No call here raises the CPU clock or writes a timer's clock select. */
#ifndef NES_DEVICES_H
#define NES_DEVICES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What the layer asks of the frontend (InfoNES_System_Ndless.cpp; all optional but the folder). */
struct devices_host {
  const char *folder;                 /* where the layer's own files go: the program's folder, no slash at the end */
  const char *version;                /* for its logs */
  void (*message)(const char *text);  /* a line on the game's message line ("USB sound connected") */
  void (*timing_reset)(void);         /* the game stood still for the OS: the pacer starts again from now */
  void (*save_now)(void);             /* the game's battery save written now (the layer is about to restart) */
  void (*screen_back)(void);          /* an abort: the LCD as the OS has it, for Ndless's crash box */
};

void devices_first(void);
/* NULL, or a line about the last run for the log ("the last run stopped while closing ..."). */
const char *devices_start(const struct devices_host *host);
void devices_quit(void);

/* ---- a game's frames ---- */
/* The game's sound format: the chip's samples a frame (InfoNES_SoundOpen). */
void devices_sound_open(int samples_per_frame);
/* A frame's samples from the chip's five channels, 8 bits unsigned each (InfoNES_SoundOutput): mixed into the
 * layer's ring of stereo words. One loop, no calls, no division. */
void devices_sound_samples(int n, const uint8_t *w1, const uint8_t *w2, const uint8_t *w3, const uint8_t *w4,
                           const uint8_t *w5);
/* The sound starts clean: a reset, a state loaded, another game. */
void devices_sound_restart(void);
/* The setting: 0 (off) to 20. */
void devices_sound_volume(int volume);
/* 1 while an output takes the game's sound (an adapter streams, the volume isn't 0, the game runs): the chip's
 * samples are to be passed on (nes_sound_listening). Changes only inside devices_frame and devices_pause. */
int devices_sound_wanted(void);
/* 1 while the adapter plays the game (the pacer's "sound" rule). */
int devices_sound_playing(void);
/* What the Volume setting's help line says: "No USB sound adapter", "USB sound: 48000 Hz", ... */
const char *devices_sound_status(void);

void devices_frame_end(void);
/* The key read. game: 1 a game frame's, 0 a menu's or a list's. */
void devices_poll(int game);
/* A controller's buttons after the key read, for player 0 or 1: the bits below (the pad library's, by the
 * button's place on the controller, whatever is printed on it); 0 with no controller for that player. The first
 * controller in is player 1's, the next player 2's; one that leaves keeps its player's place free for the next. */
#define DEVICES_PAD_UP     (1u << 0)    /* the D-pad, the hat or the left stick */
#define DEVICES_PAD_DOWN   (1u << 1)
#define DEVICES_PAD_LEFT   (1u << 2)
#define DEVICES_PAD_RIGHT  (1u << 3)
#define DEVICES_PAD_SOUTH  (1u << 4)    /* the face buttons: bottom, right, left, top */
#define DEVICES_PAD_EAST   (1u << 5)
#define DEVICES_PAD_WEST   (1u << 6)
#define DEVICES_PAD_NORTH  (1u << 7)
#define DEVICES_PAD_L1     (1u << 8)
#define DEVICES_PAD_R1     (1u << 9)
#define DEVICES_PAD_SELECT (1u << 12)
#define DEVICES_PAD_START  (1u << 13)
#define DEVICES_PAD_HOME   (1u << 14)
uint32_t devices_pad(int player);
/* Bluetooth (controllers, and headphones for the sound, through a USB Bluetooth dongle). The menu's page works
 * through devices_bluetooth()'s operations (menu/nes_menu.h nes_bt_ops; NULL: no Bluetooth here, no page);
 * devices_bluetooth_set is the setting: before devices_start whether Bluetooth starts at all, after it the
 * page's switch (the same value again does nothing). Off: none of it runs. */
struct nes_bt_ops;
const struct nes_bt_ops *devices_bluetooth(void);
void devices_bluetooth_set(int on);
/* The KEYS tile's help line: "Controller 1: Xbox 360 pad", "No controller: the calculator's keys". */
const char *devices_pad_status(void);
/* mode: 0 the game is stopped, 1 it runs, 2 fast forward. */
void devices_frame(int mode);
/* Before the frame's wait: 'due' the next frame's time, paced 0 in fast forward. 1: the OS ran (the clock is to be
 * read again). */
int devices_os_time(uint32_t due, int paced);
enum { DEVICES_OSP_START, DEVICES_OSP_PRESENT, DEVICES_OSP_FLIP };
void devices_os_point(int where);

/* ---- the menus ---- */
void devices_pause(void);
void devices_menu_tick(void);
/* Around an OS dialog (show_msgbox): the OS has its keypad for it. */
void devices_os_dialog(int open);

/* ---- files ---- */
/* Before a file is written, removed or renamed while the program runs: waits (a few seconds at the most) until
 * the USB tree is quiet, and lets the sound's queue be served through the call. what: "a save state", "the
 * settings", "the game's save", "the log". */
void devices_write_begin(const char *what);
void devices_write_end(void);
/* 1: a log line may be written to its file now (nothing streams, the USB tree is quiet); 0: keep it in memory. */
int devices_write_quiet(void);

#ifdef __cplusplus
}
#endif

#endif
