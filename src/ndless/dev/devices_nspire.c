/* nes_devices.h on the calculator: gpSP's device layer (this folder's nspire_*.c, vendored from gpSP final/r19
 * 6ad8116; README.md) called the way gpSP calls it. Each part names gpSP's place: "g:" nspire_host_main.c, "in:"
 * nspire_input.c of that commit; the frame-loop contract is ps-port/notes/gpsp-devices.md 3.1. After PocketSNES's
 * frontend/devices_nspire.c (f166d34), without its per-player glue patches (the players' buttons are
 * read with the glue's own peek calls here) and its rule that stops
 * polling an empty port (gpSP polls its driver at every key read; that is what ran on the calculators). The USB
 * flash drive is gpSP's nspire_drive.c called at gpSP's places here; what the frontend asks of it is dev_drive.c.
 *
 * NOT called, on purpose: gpSP's mid-frame input latch of Dec 11-12 (nspire_usbpad_latch_keys,
 * nspire_bt_glue_latch, nspire_usbpad_wait_look, nspire_bt_glue_wait_look). The key read is the frame's
 * (nspire_usbpad_frame_keys, r19-lat). */
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "nspire.h"
#include "nspire_os.h"
#include "nspire_exit.h"
#include "nspire_link.h"
#include "nspire_usbport.h"
#include "nspire_arbiter.h"
#include "nspire_padlog.h"
#include "nspire_padstatus.h"
#include "nspire_usbquiet.h"
#include "nspire_audio.h"
#include "nspire_usbpad_glue.h"
#include "nspire_bt_glue.h"
#include "nspire_drive.h"
#include "usbpad.h"
#include "src/backend_os.h"
#include "ua_os.h"
#include "dev_pace.h"
#include "dev_host.h"
#include "../pacer.h"
#include "menu/nes_menu.h"

/* ---- the settings the vendored files read (gpSP's config) ---- */
unsigned int nspire_audio_enabled = 1;                  /* (r19: no switch beside the volume: 0 is off) */
unsigned int nspire_audio_volume = NSPIRE_VOLUME_DEFAULT;
unsigned int nspire_audio_mono, nspire_audio_buffer;    /* stereo words (left = right); the ring Short (60 ms) */
unsigned nspire_audio_output = NSPIRE_OUTPUT_AUTO;
unsigned nspire_bt_enabled, nspire_bt_codec;
struct nspire_perf nspire_perf_totals;

static int driver_started;   /* a timer runs: the drivers are registered with the OS (SEAM-1) */
static int audio_started;    /* nspire_audio_start succeeded */
static int in_game;          /* game frames ran since the last devices_pause */
static u32 game_polls;       /* the game's key reads (Bluetooth's frame number) */
static u32 frame_began;      /* the frame under way started here, after its wait */
static struct dev_pace_frame pace_now;

void devices_first(void)
{
  /* g:1590-1594, main's first acts: the keypad's, its controller's and the cursor's words noted, the OS's keypad
   * line off until the exit (R6), the hand-back registered first with atexit (it runs last); a CX II's power
   * controller words for the logs (R4) */
  nspire_exit_start();
  nspire_os_note_start();
}

/* The last run's exit trail, when its exit never reached the hand-back (gpSP 40b8f5f; PocketSNES's
 * trail_exit_text). */
static char last_run[200];

const char *devices_start(const struct devices_host *host)
{
  const char *trail, *log;

  dev_host_start(host);
  ui_begin();   /* (the glue's notice box and the exit's message draw over the list's or the menu's screen) */
  nspire_exit_trail_check();
  nspire_usb_quiet_start();   /* g:1612 */
  pace_now.normal = 1;
  pace_now.frame_ticks = PACER_FRAME_TICKS;
  /* SEAM-1: without a timer nothing is registered (the drivers time their steps by it) */
  driver_started = nspire_timer_runs();
  if (driver_started)
  {
    /* in:929-933 */
    nspire_bt_glue_start();    /* (registered before the pads' first come-up of the port; nothing while off) */
    nspire_usbpad_start();
    nspire_bt_glue_atexit();   /* (its exit handler runs before the pad driver's) */
    /* in:932: the drive's driver registered with the OS (no memory taken until a drive is opened; its stop is
     * devices_quit's, and an exit handler's if that never ran) */
    nspire_drive_start();
    dev_link_driver_registered();
    nspire_audio_start();
    audio_started = ua_state() != UA_OFF;
    if (!audio_started)
      nspire_link_log("sound: the driver didn't start: %s", ua_init_text());
  }
  trail = nspire_exit_trail_last_run();
  log = dev_log_last_exit();
  if (trail && trail[0])
    snprintf(last_run, sizeof(last_run), "the last run stopped while closing: %.150s", trail);
  else if (log)
    snprintf(last_run, sizeof(last_run), "%.190s", log);
  return last_run[0] ? last_run : NULL;
}

/* ---- sound ---- */
void devices_sound_volume(int volume)
{
  nspire_audio_volume = volume < 0 ? 0 : volume > (int)NSPIRE_VOLUME_MAX ? NSPIRE_VOLUME_MAX : (unsigned)volume;
}

int devices_sound_playing(void)
{
  return nspire_usbaudio_playing();
}

const char *devices_sound_status(void)
{
  if (!driver_started)
    return "No timer: no USB sound";
#ifndef NSPIRE_NO_BT
  if (nspire_bt_live && nspire_bt_glue_headphones() && nspire_bt_glue_headphones_name())
    return nspire_bt_glue_headphones_name();
#endif
  return nspire_audio_summary();
}

/* ---- the key read (in:161-201 keys_poll) ---- */
/* The driver's ring of the OS's offers: one of TI's vid 0451, or one the driver refused as TI's, latches the
 * link veto's "a TI device is on the cable" (dev_link_stub.c; PocketSNES's watch_offers). */
static u32 offers_seen;

static void watch_offers(void)
{
  const struct usbpad_os_info *f = usbpad_os_info();
  u32 n = f->match_n, i;

  if (n == offers_seen)
    return;
  i = n - offers_seen > USBPAD_OS_MATCH_RING ? n - USBPAD_OS_MATCH_RING : offers_seen;
  for (; i != n; i++)
  {
    const struct usbpad_os_match *m = &f->match[i % USBPAD_OS_MATCH_RING];
    if (m->vid == 0x0451 || m->score == -2)
      dev_link_ti_offered();
  }
  offers_seen = n;
}

/* ---- the controllers' players (after PocketSNES's assign_players): a source is a USB slot of the pad driver
 * or a Bluetooth slot; one that comes in gets the lowest player nobody has and keeps it until it leaves. The
 * buttons are read with the glue's nspire_usbpad_peek and nspire_bt_glue_peek (read only: the slot's newest
 * report as the key read just took it, by position), so the glue files stay gpSP's. ---- */
enum { SRC_USB0, SRC_USB1, SRC_BT0, SRC_BT1, SRCS };
static int src_player[SRCS] = { -1, -1, -1, -1 };
static uint32_t src_buttons[SRCS], pad_word[2];
static int pads_in;

static int src_read(int src, uint32_t *buttons)
{
  uint32_t reports;

  *buttons = 0;
  if (src < SRC_BT0)
    return nspire_usbpad_peek(src, &reports, buttons);
  return !NSPIRE_BT_IDLE() && nspire_bt_glue_peek(src - SRC_BT0, &reports, buttons);
}

static void read_pads(void)
{
  int s, o, p, in[SRCS];

  pads_in = 0;
  for (s = 0; s < SRCS; s++)
  {
    in[s] = src_read(s, &src_buttons[s]);
    if (!in[s])
      src_player[s] = -1;
  }
  for (s = 0; s < SRCS; s++)
    if (in[s])
    {
      if (src_player[s] < 0)
      {
        for (p = 0; p < SRCS; p++)
        {
          for (o = 0; o < SRCS && src_player[o] != p; o++)
            ;
          if (o == SRCS)
            break;
        }
        src_player[s] = p;
      }
      pads_in++;
    }
  pad_word[0] = pad_word[1] = 0;
  for (s = 0; s < SRCS; s++)
    if (src_player[s] == 0 || src_player[s] == 1)
      pad_word[src_player[s]] = src_buttons[s];
}

uint32_t devices_pad(int player)
{
  return player == 0 || player == 1 ? pad_word[player] : 0;
}

const char *devices_pad_status(void)
{
  static char text[100];
  const char *name[2] = { NULL, NULL };
  int s;

  if (!driver_started)
    return "No timer: no USB controllers";
  for (s = 0; s < SRCS; s++)
    if (src_player[s] == 0 || src_player[s] == 1)
      name[src_player[s]] = s < SRC_BT0 ? nspire_usbpad_slot_name(s) : nspire_bt_glue_slot_name(s - SRC_BT0);
  if (!pads_in)
    return "A USB controller plays too: plug one in";
  if (name[0] && name[1])
    snprintf(text, sizeof(text), "1: %.40s  2: %.40s", name[0], name[1]);
  else
    snprintf(text, sizeof(text), "Controller %d: %.60s", name[0] ? 1 : 2, name[0] ? name[0] : name[1] ? name[1] : "?");
  return text;
}

int devices_controllers(struct nes_pad_line *out, int max)
{
  int n = 0, p, s;

  /* by player: 1, 2, then the ones that play nothing */
  for (p = 0; p < SRCS && n < max; p++)
    for (s = 0; s < SRCS && n < max; s++)
      if (src_player[s] == p)
      {
        const char *name = s < SRC_BT0 ? nspire_usbpad_slot_name(s) : nspire_bt_glue_slot_name(s - SRC_BT0);
        snprintf(out[n].name, sizeof(out[n].name), "%s", name && name[0] ? name : "Controller");
        out[n].player = (uint8_t)(p < 2 ? p + 1 : 0);
        out[n].bluetooth = (uint8_t)(s >= SRC_BT0);
        n++;
      }
  return n;
}

static uint32_t hotkey_now;

void devices_hotkey(void)
{
  hotkey_now = 1;
}

void devices_poll(int game)
{
  nspire_audio_poll();                 /* in:173 */
  nspire_os_keypad_keep_off();         /* in:177 */
  if (!driver_started)
  {
    /* (no driver: the port's part only, for the logs) */
    nspire_usbport_poll();
    nspire_arb_tick();
    dev_link_frame();
    return;
  }
  /* in:197: the port observer, the arbiter's tick, the driver polled at most 80 times a second, the OS's time
   * when a device comes up; a game's read also takes the reports that came since (r19-lat) */
  if (game)
    (void)nspire_usbpad_frame_keys();
  else
    (void)nspire_usbpad_keys();
  watch_offers();
  dev_link_frame();
  /* in:200-201: Bluetooth's run loop (a menu's pass may write its key store; a game's never does) */
  if (!NSPIRE_BT_IDLE())
    (void)nspire_bt_glue_poll(game ? 1 + (int)(++game_polls & 0x3FFFFFFF) : 0);
  /* in:203: the drive came or went (a look at one word: no transfer, nothing read from it) */
  nspire_drive_poll();
  /* each player's buttons (nothing but four compares while no controller is in and none was) */
  if (pads_in || nspire_usbpad_pads() > 0 || !NSPIRE_BT_IDLE())
    read_pads();
}

/* ---- a game's frame ---- */
/* The veto held the arbiter's power cycle off for a device that was in before the driver registered: asked to
 * replug it, once (PocketSNES T4; a CX II's port stays suspended under such a device: gpSP 40b8f5f). */
static int replug_said;

static const char *replug_text(void)
{
  return nspire_os_cx2() ? "Unplug the OTG adapter and plug it in again" : ARB_REPLUG_TEXT;
}

void devices_frame(int mode)
{
  /* in:909-911: the drivers' messages */
  nspire_usbpad_frame(hotkey_now);
  if (!NSPIRE_BT_IDLE())
    nspire_bt_glue_frame(hotkey_now);
  hotkey_now = 0;
  /* in:912: the drive's look again, and "USB drive removed; game is in memory" once when the game's own drive
   * went (never a command to the drive) */
  nspire_drive_frame();
  if (mode)
  {
    in_game = 1;
    nspire_perf_totals.frames++;
  }
  /* g:1243: before anything can yield to USB: old samples dropped, the poll, the volume, the sound's start */
  nspire_audio_frame_begin(mode);
  /* g:1267 nspire_link_frame_begin without the link: the log, the pad log's only in-game write point, the port
   * observer, the veto's bookkeeping, the arbiter's frame (its stages: the only place a bus power cycle is made) */
  dev_log_frame_point();
  nspire_padlog_write_point();
  nspire_usbport_poll();
  dev_link_frame();
  nspire_arb_frame();
  if (driver_started && nspire_padstatus_may_ask() && dev_link_replug_due())
  {
    nspire_osd_message("%s", replug_text());
    nspire_padstatus_asked();
    replug_said = 1;
  }
  if (replug_said && nspire_usbpad_pads() > 0)
  {
    replug_said = 0;
    nspire_osd_withdraw(replug_text());
  }
}

/* ---- the USB flash drive's one line (nes_devices.h; the drive's other calls are dev_drive.c's). gpSP's words
 * (nspire_drive_summary) and two cases gpSP has no line for: no timer, so no driver at all (SEAM-1); and a device
 * that was on the port before the drivers registered, which the OS never offers them, so a drive among them is
 * not seen until it is plugged in again (usbms.h; PocketSNES's devices_drive_status_text). ---- */
const char *devices_drive_status(void)
{
  enum drive_state st = nspire_drive_state();

  if (st == DRIVE_OFF && !driver_started)
    return "No timer: no USB drive";
  if (st == DRIVE_NONE && dev_link_before_driver() && nspire_usb_plugged() > 0)
    return replug_text();
  return nspire_drive_summary();
}

/* g:1268 nspire_frameskip_begin_frame's first part: USB sound's OS time (a window or a sleep now if its queue
 * can't wait, its task's tick placed where it costs least), then Bluetooth's; the caller's wait follows. */
int devices_os_time(uint32_t due, int paced)
{
  int slept;

  pace_now.synced = paced;
  pace_now.next_frame = due;
  slept = nspire_audio_os_time(due, frame_began, paced);
  if (!NSPIRE_BT_IDLE())
    slept |= nspire_bt_os_time(due, frame_began, paced);
  return slept;
}

void devices_os_point(int where)
{
  if (where == DEVICES_OSP_START)
    frame_began = nspire_ticks();
  else if (where == DEVICES_OSP_FLIP)
    nspire_perf_totals.drawn++;
  dev_pace_point(where == DEVICES_OSP_START ? DEV_PACE_START : where == DEVICES_OSP_PRESENT ? DEV_PACE_PRESENT :
                 DEV_PACE_FLIP, &pace_now);
}

/* The vendored files' calls into gpSP's frame loop (dev_compat.h; dev_pace.c is PocketSNES's port of gpSP's
 * rules for them). */
void nspire_frameskip_os_none(void)
{
  dev_pace_os_none();
}

int nspire_frameskip_os_task(u32 force)
{
  return dev_pace_os_task(force, &pace_now);
}

int nspire_frameskip_os_keys(u32 force)
{
  return dev_pace_os_keys(force, &pace_now);
}

/* g:1318: every frame, sound or not: the frame's samples from the mixer's ring (nes_sound.c) resampled into the
 * USB ring, the rate control; Bluetooth headphones' part */
void devices_frame_end(void)
{
  nspire_audio_frame_end();
}

/* ---- the menus ---- */
void devices_pause(void)
{
  in_game = 0;
  nspire_audio_pause();   /* g:278: a hard discard; the stream stays open and plays silence */
}

/* in:1040 get_gui_input's nspire_usbpad_menu_flush: the come-up's and the hub's points (they may give the OS its
 * time in one go, a notice box drawn), the pad log's write point; then the USB log's */
void devices_menu_tick(void)
{
  nspire_usbpad_menu_flush();
  dev_log_menu_point();
}

void devices_os_dialog(int open)
{
  if (open)
    (void)nspire_os_keypad_irq(1);
  else
  {
    (void)nspire_os_keypad_irq(0);
    nspire_os_after_os_time();
  }
}

/* ---- files ---- */
/* r19-quiet: no storage write while the OS's USB stack sets a device up: the player's act waits (10 s at the
 * most), the OS given its time. Then gpSP's bracket for a file call with the sound on (g:323, 377: the queue
 * served 25 ms ahead, the interrupts on through the call so the queue's completions go on; a call longer than the
 * ring and the queue goes silent, faded out and in). */
#define WRITE_AHEAD_MS 25
static int write_depth, write_began;
static uint32_t write_cpsr;

void devices_write_begin(const char *what)
{
  if (write_depth++ || !driver_started)
    return;
  (void)nspire_usb_quiet_wait(what, 0);
  if (!audio_started)
    return;
  if (in_game)
    nspire_audio_serve_ahead(WRITE_AHEAD_MS);
  write_began = nspire_audio_os_call_begin(&write_cpsr);
}

void devices_write_end(void)
{
  if (!write_depth || --write_depth)
    return;
  if (write_began)
    nspire_audio_os_call_end(write_began, write_cpsr);
  write_began = 0;
}

int devices_write_quiet(void)
{
  return !driver_started || (nspire_usb_quiet_for_writes() && !nspire_usbaudio_streaming());
}

/* ---- the way out (g:901-1020 quit(), between its files and its screen) ---- */
static void show_closing(void)
{
  ui_clip(0, UI_W);
  ui_rect(20, 84, UI_W - 40, 72, UI_RAISED);
  ui_text_center(UI_W / 2, 110, "Closing NesNspire...", &ui_font_small_strong, UI_TEXT);
  ui_text_center(UI_W / 2, 134, "Saving and stopping USB", &ui_font_small_strong, UI_TEXT);
  ui_present();
}

void devices_quit(void)
{
  int untouched;

  nspire_usb_quiet_exit_wait();   /* g:1025 (2026-12-02): a device just pulled out: its 5 s first */
  nspire_exit_begin();
  nspire_exit_step("quit");
  nspire_exit_trail("quit: the sound paused");
  nspire_audio_pause();
  /* the pad log written before any USB shutdown (R11w), Bluetooth's key store (its stop writes no file) */
  nspire_exit_trail("the pad log");
  nspire_usbpad_exit_log();
  nspire_padlog_exit();
  nspire_exit_step("pad log written");
  nspire_exit_trail("Bluetooth's key store");
  nspire_bt_glue_flush();
  nspire_exit_trail("the quitting screen, the USB shutdowns' clock and backstop");
  if (nspire_usbpad_pads() > 0 || nspire_usb_plugged() > 0 || nspire_bt_usb_active())
    show_closing();
  dev_log_quiet(1);
  nspire_exit_usb_begin();   /* the budget's clock (4 s for all), the watchdog as the backstop (12 s) */
  dev_log_quiet(0);
  /* the OS's USB had stopped before the exit: the calculator restarts instead of being handed back frozen */
  if (nspire_usbpad_os_dead())
    nspire_exit_usb_timed_out("the OS's USB (it had stopped before the exit)");
  /* (r19-usb-exit) nothing ever offered and the port quiet: the sound's stop without its wait for callbacks */
  untouched = nspire_usbpad_exit_untouched();
  if (audio_started)
  {
    nspire_exit_trail(untouched ? "USB sound's stop (nothing was ever offered: no wait)" : "USB sound's stop");
    if (untouched && nspire_audio_stop_quiet() == 0 && !nspire_usbaudio_owns_usb())
      nspire_exit_step("USB audio shut down (no wait)");
    else
    {
      if (nspire_audio_stop_within(nspire_exit_usb_left_ms()) != 0 || nspire_usbaudio_owns_usb())
        nspire_exit_usb_timed_out("USB sound");
      nspire_exit_step("USB audio shut down");
    }
  }
  /* Bluetooth: its links dropped, BTstack off, the dongle's pipes closed and its driver retired within half of
   * what is left (1.5 s at the most) */
  nspire_exit_trail("Bluetooth's stop (its links, BTstack, the dongle's pipes, its driver)");
  {
    unsigned left = nspire_exit_usb_left_ms() / 2;
    if (nspire_bt_glue_stop_within(left < 1500 ? left : 1500) != 0)
      nspire_exit_usb_timed_out("Bluetooth");
  }
  nspire_exit_step("Bluetooth shut down");
  nspire_exit_trail("the pad driver's stop");
  if (nspire_usbpad_stop_within(nspire_exit_usb_left_ms()) != 0)
    nspire_exit_usb_timed_out("pad driver");
  nspire_exit_step("pad driver shut down");
  nspire_os_keypad_keep_off();
  nspire_os_after_os_time();
  /* g:984-997: the drive's driver stopped within what is left (a drive in: unmounted, its pipes aborted and
   * closed, a callback still inside the program waited for); with nothing ever offered, without those waits */
  nspire_exit_trail(nspire_drive_state() >= DRIVE_ATTACHED ? "the USB drive's stop (a drive in: unmounted, its pipes closed)" :
                                                            "the USB drive's stop (no drive in)");
  if (untouched && nspire_drive_stop_quiet() == 0)
    nspire_exit_step("USB drive shut down (no wait)");
  else
  {
    if (nspire_drive_stop_within(nspire_exit_usb_left_ms()) != 0)
      nspire_exit_usb_timed_out("USB drive");
    nspire_os_keypad_keep_off();
    nspire_os_after_os_time();
    nspire_exit_step("USB drive shut down");
  }
  nspire_exit_trail("the USB shutdowns' end (the backstop off)");
  dev_log_quiet(1);
  nspire_exit_usb_end();
  dev_log_quiet(0);
  nspire_exit_step("USB shutdowns");
  nspire_exit_trail("Bluetooth's log");
  nspire_bt_glue_write_log();
  /* the sound's seconds (kept in memory while the adapter played), once it is shut: gpSP's perf log's sound lines */
  if (nspire_audio_log_pending())
  {
    char path[400];
    FILE *f;
    nspire_exit_trail("the sound log");
    nspire_save_file(path, sizeof(path), "gpsp_sound.txt.tns");
    f = path[0] ? fopen(path, "w") : NULL;
    if (f)
    {
      nspire_audio_log_write(f);
      fclose(f);
    }
    nspire_exit_step("sound log written");
  }
  nspire_exit_trail("the screen back, then main's return: the exit handlers, the hand-back last");
}

/* abort()'s way out (dev_exit_wraps.c): no exit handler runs after it, and Ndless unloads the program: every
 * driver registered with the OS is stopped first, bounded as at a quit, without the files. */
void devices_abort(void)
{
  nspire_exit_trail("abort: the USB shutdowns' clock and backstop");
  dev_log_quiet(1);
  nspire_exit_usb_begin();
  dev_log_quiet(0);
  if (audio_started)
  {
    nspire_exit_trail("abort: USB sound's stop");
    if (nspire_audio_stop_within(nspire_exit_usb_left_ms()) != 0 || nspire_usbaudio_owns_usb())
      nspire_exit_usb_timed_out("USB sound (after an abort)");
  }
  nspire_exit_trail("abort: Bluetooth's stop");
  {
    unsigned left = nspire_exit_usb_left_ms() / 2;
    if (nspire_bt_glue_stop_within(left < 1500 ? left : 1500) != 0)
      nspire_exit_usb_timed_out("Bluetooth (after an abort)");
  }
  nspire_exit_trail("abort: the pad driver's stop");
  if (nspire_usbpad_stop_within(nspire_exit_usb_left_ms()) != 0)
    nspire_exit_usb_timed_out("pad driver (after an abort)");
  /* (abort() runs no exit handler, so nspire_drive.c's own never would: PocketSNES's third drive review, R1) */
  nspire_exit_trail("abort: the USB drive's stop");
  if (nspire_drive_stop_within(nspire_exit_usb_left_ms()) != 0)
    nspire_exit_usb_timed_out("USB drive (after an abort)");
  nspire_os_keypad_keep_off();
  nspire_os_after_os_time();
  nspire_exit_trail("abort: the USB shutdowns' end, then the screen and Ndless's crash box");
  dev_log_quiet(1);
  nspire_exit_usb_end();
  dev_log_quiet(0);
}
