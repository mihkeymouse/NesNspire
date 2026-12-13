/* What gpSP's device files (src/ndless/dev, vendored from gpSP final/r19 6ad8116: dev/README.md) expect from the
 * rest of gpSP, given by NesNspire. The files include gpSP's header names (common.h, nspire.h, nspire_link.h, ...);
 * src/ndless/dev/compat has a one-line header of each name that includes this one, so the vendored files stay
 * byte for byte gpSP's. After PocketSNES's frontend/dev/dev_compat.h (f166d34), the same names with the same
 * meanings; what r19's later files ask on top is marked "r19".
 *
 * C only (the vendored files are gnu99). Where each name is defined is said at its section. */
#ifndef DEV_COMPAT_H
#define DEV_COMPAT_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

/* ---- Types (libretro-gpsp/common.h) and the menus' drawing (gpSP's nspire_ui.h): NesNspire's menu kit is gpSP's
 * own, trimmed (src/ndless/menu/nspire_ui.h): u8..s32, UI_W, UI_MARGIN, ui_theme and its colours, ui_font_small
 * and ui_font_small_strong, ui_fb, ui_defer_present, ui_clip, ui_rect, ui_text_center, ui_label_width,
 * ui_present. The exit's message and the pad glue's notice box draw with them. ---- */
#include "menu/nspire_ui.h"
typedef uint64_t u64;
typedef int64_t s64;

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Timer (nspire/nspire.h): dev/dev_host.c over nes_platform.h's clock ---- */
#define NSPIRE_TICK_HZ 32768u
/* plat_ticks(): 32768 a second. */
u32 nspire_ticks(void);
/* 1 if a timer runs (without one the ticks move only by waiting: no driver is started then, SEAM-1). */
int nspire_timer_runs(void);
/* The timer's lines for the exit marker and the logs. */
void nspire_timer_log_text(char *text, u32 size);
int nspire_timer_clock_text(char *text, u32 size);
int nspire_timer_header_text(int line, char *text, u32 size);
/* The OS's timer settings back (its raised interrupt cleared: QUIT6): the exit's last step. Once. */
void nspire_timer_hand_back(void);
/* The timer block at a USB come-up's step (6 words, the pad log's). Read only. */
void nspire_timer_usb_probe(uint32_t w[6]);
/* gpSP's legacy CX II mode only (the block lent to the OS for a come-up's burst): NesNspire never takes a timer
 * the OS runs (nes_platform.cpp "own" / "borrowed"), so nothing. */
void nspire_timer_lend(void);
void nspire_timer_retake(void);
/* The real-time clock's seconds (0x90090000). */
u32 nspire_rtc_seconds(void);
/* plat_wait_until: sleeps in the OS while a device wants it (nspire_os_wanted). */
void nspire_wait_until(u32 tick);

/* ---- Keys (nspire_keys.h) ---- */
/* Any keypad key, the touchpad or On held, read from the hardware now (nes_platform.cpp). */
int keys_raw_down(void);
/* gpSP's key numbers of a pad's buttons: a fifth key word after the keypad's four, key 129 + the button's
 * usbpad.h bit. The glue only checks them at compile time. */
#define KEY_PAD_FIRST  129
#define KEY_PAD_B      133
#define KEY_PAD_A      134
#define KEY_PAD_Y      135
#define KEY_PAD_X      136
#define KEY_PAD_L1     137
#define KEY_PAD_R1     138
#define KEY_PAD_L2     139
#define KEY_PAD_R2     140
#define KEY_PAD_SELECT 141
#define KEY_PAD_START  142
#define KEY_PAD_HOME   143
#define KEY_PAD_L3     144
#define KEY_PAD_R3     145
#define KEY_PAD_AUX    146
#define KEY_WORDS      5
#define NUM_KEYS       (KEY_WORDS * 32)

/* ---- On-screen messages (nspire_frontend.h): dev/dev_osd.c, gpSP's rule (nspire_osd.c: a message's kind by
 * its words, INFO/WAIT 2.5 s, ACTION 5 s, a newer less important one waits) over the frontend's message line
 * (nes_devices.h devices_message) ---- */
void nspire_osd_message(const char *format, ...) __attribute__((format(printf, 1, 2)));
const char *nspire_osd_visible(void);
void nspire_osd_withdraw(const char *text);
void nspire_osd_extend(void);
/* The frame pacing restarted after a long stop (the glue's OS burst): nes_devices.h devices_timing_reset. */
void nspire_reset_timing(void);
/* gpSP's ROM loader's need (a drive's caches drop for it): no drive here; 0. */
extern u32 nspire_rom_load_need_mb;

/* ---- Frame pacing (nspire_frameskip.h): dev/devices_nspire.c over dev/dev_pace.c ---- */
struct nspire_perf
{
  u32 start, frames, drawn, render, output, idle;
  u32 os, os_sleeps;
};
extern struct nspire_perf nspire_perf_totals;   /* frames run and drawn (the sound log's seconds) */
void nspire_frameskip_os_none(void);
int nspire_frameskip_os_task(u32 force);
int nspire_frameskip_os_keys(u32 force);
/* r19 (r19-snd's bank, nspire_audio.c: a save's sound banked by running the game ahead): NesNspire has no such
 * frame loop; never defined, so the audio file's own "if (nspire_frameskip_run_ahead)" tests skip them. */
void nspire_frameskip_run_ahead(u32 frames) __attribute__((weak));
void nspire_frameskip_hold(u32 frames) __attribute__((weak));
u32 nspire_frameskip_behind(void) __attribute__((weak));
u32 nspire_frameskip_spare(void) __attribute__((weak));

/* ---- Paths (nspire_paths.h): dev/dev_host.c ---- */
/* 'name' beside the program (NesNspire keeps its files in its own folder), gpSP's "gpsp_" names as
 * "nesnspire_" (gpsp_pad.txt.tns is nesnspire_pad.txt.tns); a name with a folder ("bt/...") in the folder
 * "nesnspire_bt" made if missing. */
void nspire_save_file(char *out, size_t size, const char *name);
#define NSPIRE_LOG_BUFFER 16384
void nspire_log_buffered(void *f);
/* r19: tmp renamed over path, the old file kept until the new one is in place; 1 replaced. */
int nspire_file_replace(const char *tmp, const char *path);

/* ---- Link cable (nspire_link.h): dev/dev_link_stub.c (PocketSNES's, unchanged): NesNspire has no link; what
 * the device files ask the link is answered by what tells a TI device on the cable without one ---- */
enum link_state
{
  LINK_OFF,
  LINK_LOOKING,
  LINK_LINKED
};
enum link_state nspire_link_state(void);
int nspire_link_cable_present(void);
int nspire_link_quiet_for_writes(void);
int nspire_link_calc_on_cable(void);
const char *nspire_link_cycle_veto(uint32_t change_at, int look);
int link_cable_fast_up(void);
void link_cable_fast_drop(const char *why);
void dev_link_frame(void);
void dev_link_driver_registered(void);
void dev_link_ti_offered(void);
int dev_link_replug_due(void);
int dev_link_before_driver(void);
void dev_link_by_hand(int on);
void dev_link_reset(void);

/* ---- The USB log (nspire_link.h): dev/dev_log.c (PocketSNES's): a 12 KB ring written whole to
 * nesnspire_usb.txt.tns (gpSP's gpsp_link.txt.tns) ---- */
void nspire_link_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void nspire_link_log_held(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int nspire_link_log_started(void);
void nspire_link_log_flush(void);
void nspire_link_log_request_flush(void);
void nspire_link_log_toast(const char *text);
void nspire_link_log_pad_setting(int os_time);
const char *nspire_usb_role_text(uint32_t bits);
void dev_log_frame_point(void);
void dev_log_menu_point(void);
unsigned dev_log_exit_lines(const char *lines);
const char *dev_log_last_exit(void);
void dev_log_reset(void);
void dev_log_quiet(int on);
/* The log's safe replace (dev/dev_host.c): path.part written, then renamed over path. */
FILE *nspire_part_open(const char *path);
int nspire_part_commit(const char *path, int ok);
void nspire_part_recover(const char *path);
#define DEV_EXIT_MARKER "nesnspire_exit.txt.tns"
#define DEV_EXIT_AFTER  "nesnspire_exit_after.txt.tns"
/* The exit marker ("clean at clock N s, build ...", then 'lines') and the file after the hand-back
 * (dev/dev_host.c). */
void nspire_link_exit_close(const char *lines);
void nspire_link_exit_after(const char *line);

/* ---- The picture's state for the exit log (nspire_exit.h) ---- */
void nspire_picture_log_text(char *text, u32 size);

/* ---- The game's sound (libretro-gpsp/sound.h): nes_sound.c, the NES sound chip's frame kept the way gpSP's
 * mixer keeps the GBA's (stereo words of 12 bits, a ring of BUFFER_SIZE int16), so the vendored
 * nspire_audio_mix.h reads it in place ---- */
#define BUFFER_SIZE (1 << 12)
/* The frames a second the chip really makes (its samples a frame times 60.0988); bumped on a reset, a state
 * load, a game. */
extern u32 sound_frequency;
extern u32 sound_output_generation;
u32 sound_samples_ready(s16 **buffer, u32 *base);
void sound_samples_taken(u32 frames);
u32 sound_read_samples(s16 *out, u32 frames);
/* The layer wants the game's sound made (an output takes it) or not: the frontend's nes_sound_listening follows. */
void sound_set_output_enabled(int enabled);
void sound_discard_samples(void);

/* A game frame in timer ticks, 24.8, for nspire_audio.c's rate control (gpSP's FRAME_Q8 is the GBA's 59.73 Hz
 * frame; its one marked line there): the NES's 545.24 ticks, pacer.h's PACER_FRAME_TICKS_FP >> 8 (nes_sound.c
 * checks they agree). */
#define FRAME_Q8 139580u

/* ---- Settings (nspire_audio.h, nspire_bt_glue.h): dev/devices_nspire.c ---- */
extern unsigned int nspire_audio_enabled, nspire_audio_volume;
extern unsigned int nspire_audio_mono, nspire_audio_buffer;
extern unsigned nspire_audio_output;
extern unsigned nspire_bt_enabled;
extern unsigned nspire_bt_codec;

/* ---- Bluetooth's frontend side (nspire_bluetooth.h, common.h): dev/dev_bt.c ---- */
void nspire_bt_page_install(void);
void nspire_bt_toast_text(char *out, unsigned size, int kind, int player, int connected);
/* The game's battery save written now (Bluetooth's fatal hook): nes_devices.h devices_host_save. */
void update_backup_force(void);

#ifdef __cplusplus
}
#endif

#endif
