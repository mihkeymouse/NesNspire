/* Bluetooth in gpSP: the glue between nspire-bt (nspire_bt.h, bt_port.h)
 * and the frontend. See nspire_bt_glue.h for where each part runs. */
#include "nspire_bt_glue.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* (the settings themselves are nspire_config.c's, word 22) */
static const volatile uint32_t zero_word;
const volatile uint32_t *nspire_bt_wake = &zero_word;
unsigned nspire_bt_live;

/* (2026-12-12) the owner: the "Home / PS" words are for every controller ("more inclusive to all controllers"):
 * each one's own wake button, by its name */
const char *nspire_bt_center_button(const char *name)
{
  if (!name)
    name = "";
  if (strstr(name, "DualSense") || strstr(name, "DUALSHOCK") || strstr(name, "PLAYSTATION") ||
      strstr(name, "PlayStation") || !strcmp(name, "Wireless Controller"))
    return "PS button";
  if (strstr(name, "Xbox"))
    return "Xbox button";
  if (strstr(name, "Pro Controller") || strstr(name, "Joy-Con") || strstr(name, "8BitDo") || strstr(name, "Switch"))
    return "Home button";
  return "center button (logo or Home)";
}

#ifdef NSPIRE_NO_BT

int nspire_bt_built(void) { return 0; }
void nspire_bt_glue_start(void) {}
void nspire_bt_glue_apply(void) {}
uint32_t nspire_bt_glue_poll(int in_game) { (void)in_game; return 0; }
uint32_t nspire_bt_glue_latch(void) { return 0; }
void nspire_bt_glue_wait_look(void) {}
int nspire_bt_glue_peek(int slot, uint32_t *reports, uint32_t *buttons) { (void)slot; (void)reports; (void)buttons; return 0; }
void nspire_bt_glue_frame(uint32_t hotkeys) { (void)hotkeys; }
int nspire_bt_os_time(uint32_t due, uint32_t began, int paced) { (void)due; (void)began; (void)paced; return 0; }
int nspire_bt_glue_audio_frame(int mode, int usb_streaming) { (void)mode; (void)usb_streaming; return 0; }
void nspire_bt_glue_audio_write(const int16_t *lr, unsigned frames) { (void)lr; (void)frames; }
void nspire_bt_glue_audio_write_mix(uint32_t *w1, unsigned n1, uint32_t *w2, unsigned n2, unsigned flags)
{
  (void)w1; (void)n1; (void)w2; (void)n2; (void)flags;
}
unsigned nspire_bt_glue_audio_delay_ms(void) { return 0; }
int nspire_bt_glue_headphones(void) { return 0; }
const char *nspire_bt_glue_audio_summary(void) { return NULL; }
const char *nspire_bt_glue_headphones_name(void) { return NULL; }
const char *nspire_bt_glue_pad_name(void) { return NULL; }
int nspire_bt_glue_pad_kind(void) { return 0; }
int nspire_bt_glue_pad_count(void) { return 0; }
const char *nspire_bt_glue_slot_name(int slot) { (void)slot; return NULL; }
int nspire_bt_glue_slot_number(int slot) { (void)slot; return 0; }
void nspire_bt_glue_codec(void) {}
void nspire_bt_glue_atexit(void) {}
void nspire_bt_glue_flush(void) {}
int nspire_bt_glue_hub_held(void) { return 0; }
void nspire_bt_glue_hub_release(void) {}
int nspire_bt_glue_power_quiet(void) { return 0; }
const char *nspire_bt_glue_status(void) { return NULL; }
int nspire_bt_usb_active(void) { return 0; }
uint32_t nspire_bt_usb_traffic(void) { return 0; }
int nspire_bt_glue_log_text(char *out, unsigned size) { if (size) out[0] = 0; return 0; }
int nspire_bt_glue_stop_within(unsigned ms) { (void)ms; return 0; }
void nspire_bt_glue_write_log(void) {}
const char *nspire_bt_glue_note(unsigned *seq) { if (seq) *seq = 0; return ""; }
int nspire_bt_glue_note_event(int *type, int *player, int *kind, int *err, char *name, unsigned size)
{
  (void)type; (void)player; (void)kind; (void)err; (void)name; (void)size;
  return 0;
}
int nspire_bt_glue_toast_text(int type, int player, int kind, int err, const char *name, char *out, unsigned size)
{
  (void)type; (void)player; (void)kind; (void)err; (void)name;
  if (size)
    out[0] = 0;
  return 0;
}

#else

#include <os.h>
#include "common.h"
#include "nspire.h"
#include "nspire_os.h"
#include "nspire_frontend.h"
#include "nspire_paths.h"
#if __has_include("nspire_build_id.h")
#include "nspire_build_id.h"
#else
#define NSPIRE_BUILD_GIT "unknown"
#endif
#include "nspire_padlog.h"
#include "nspire_link.h"
#include "nspire_audio.h"
#include "nspire_usbpad_glue.h"
#include "nspire_exit.h"
#include "nspire_usbquiet.h"
#include "nspire_bluetooth.h"
#include "nspire_bt.h"
#include "bt_port.h"

void nspire_bt_glue_flush(void);
void nspire_bt_glue_write_log(void);

#define TOAST_GAP_MS    1000    /* toasts a second apart at the most */
#define HOLD_MS         2000    /* gpSP's own message after a hotkey, a menu: its time first */
#define QUIET_START_MS  10000   /* "Bluetooth on" not said this soon after gpSP's start (the dongle was in) */
#define TASK_FORCE_MS   250     /* the OS's task time while the dongle comes or goes, forced (the pad glue's PAD_TASK_MS) */
#define MENU_TASK_MS    40      /* menus: a sleep this often while the dongle comes or goes */
#define TOASTS          8
#define FAILED_SAME_MS  10000   /* the same "failed" words not toasted twice this close */
/* The live log (gpsp_bt_live.txt.tns): the port's latest lines and the
 * counters, rewritten as things happen, so a run that freezes (the BT log
 * is otherwise written at the exit) leaves its last Bluetooth moments; the
 * exit removes it, and the next start keeps one it finds as
 * gpsp_bt_froze.txt.tns. A write is ~7 KB (~4 ms on a CX II) but stalls the
 * USB callbacks 100-290 ms (R11t): written at once (LIVE_URGENT_MS apart)
 * when the port's state, the watchdog, the pads or the headphones change
 * (the moments a freeze would follow); other new lines (the heartbeat line
 * the glue puts in the port's log every LIVE_BEAT_MS while a dongle is in)
 * only while nothing streams (no sound adapter, no headphones, no
 * controller on Bluetooth), LIVE_GAP_MS apart. Never while the link runs
 * (nspire_link_quiet_for_writes); LIVE_MAX writes a run. */
#define LIVE_URGENT_MS  500
#define LIVE_GAP_MS     2000
#define LIVE_BEAT_MS    60000
#define LIVE_BEAT_MENU_MS 10000  /* (2026-12-12) out of a game: both freezes (Dec 5, Dec 12) came in the menus with
                                   * the log's last line seconds before: the next one within 10 s, and what was on */
#define LIVE_LINES      64
#define LIVE_LINES_MAX  600     /* (r19-quiet) after a wait, and the run's first write: up to the port's ring (nspire-bt
                                 * bt_port_log.c BTL_RING, 600 since 2026-12-04) */
#define LIVE_MAX        600

static int started, stopped, exit_set;
static unsigned flags;                  /* the last nspire_bt_poll's */
static uint32_t keys;
static uint32_t start_ms;
static int bt_mode = -1;                /* the headphones' last frame_begin mode */
static unsigned bt_buffer;
static int on_seen;                     /* Bluetooth was on once (a later "on" is news) */

/* the clock: ms from the timer's ticks, wrapping at 2^32 */
static uint32_t clock_ms(void)
{
  static u32 last, ms, rem;
  u32 t = nspire_ticks();
  u64 x = (u64)(t - last) * 1000u + rem;
  last = t;
  ms += (u32)(x / NSPIRE_TICK_HZ);
  rem = (u32)(x % NSPIRE_TICK_HZ);
  return ms;
}

static void sleep_tick(void)
{
  (void)nspire_os_sleep();
}

/* ---- counters for the logs and the tests ---- */
static uint32_t n_windows, n_sleeps, n_polls, n_polls_frame, n_flushes, n_toasts, n_events, n_audio_frames;

int nspire_bt_built(void) { return 1; }

/* ---- the toasts and the page's note ---- */
static char toast_q[TOASTS][64];
static unsigned toast_rd, toast_wr;
static uint32_t toast_at, hold_until;
static int toast_any, holding, menu_seen;
static char note[96];
static unsigned note_seq;
static struct { int type, player, kind, err; char name[40]; } note_ev;   /* (the page fits its own words) */

static void toast(const char *text)
{
  if (toast_wr - toast_rd >= TOASTS)
    toast_rd++;
  snprintf(toast_q[toast_wr++ % TOASTS], sizeof(toast_q[0]), "%s", text);
}

const char *nspire_bt_glue_note(unsigned *seq)
{
  if (seq)
    *seq = note_seq;
  return note;
}

int nspire_bt_glue_note_event(int *type, int *player, int *kind, int *err, char *name, unsigned size)
{
  if (!note_seq)
    return 0;
  *type = note_ev.type;
  *player = note_ev.player;
  *kind = note_ev.kind;
  *err = note_ev.err;
  snprintf(name, size, "%s", note_ev.name);
  return 1;
}

/* (2026-12-04) a paired Classic pad of that name (the event's name, maybe cut): it comes back by calling us */
static int paired_classic(const char *name)
{
  int i;
  size_t k = name ? strlen(name) : 0;
  for (i = 0; k && i < nspire_bt_paired_count(); i++)
  {
    const struct nspire_bt_device *d = nspire_bt_paired(i);
    if (d && !d->le && d->type == NSPIRE_BT_DEV_PAD && !strncmp(d->name, name, k))
      return 1;
  }
  return 0;
}

/* A toast's words, OSD_TEXT_MAX (63) characters at the most whatever the
 * name: the controllers' and the headphones' in ui7's one form
 * (nspire_bt_toast_text: "Controller 2 connected (Bluetooth)"), the rest
 * short, a name cut to fit. */
int nspire_bt_glue_toast_text(int type, int player, int kind, int err, const char *name, char *out, unsigned size)
{
  int n;
  (void)kind;
  switch (type)
  {
  case NSPIRE_BT_EV_PAD_CONNECTED:
  case NSPIRE_BT_EV_PAD_DISCONNECTED:
    nspire_bt_toast_text(out, size, BT_CONTROLLER, player, type == NSPIRE_BT_EV_PAD_CONNECTED);
    return (int)strlen(out);
  case NSPIRE_BT_EV_AUDIO_CONNECTED:
  case NSPIRE_BT_EV_AUDIO_DISCONNECTED:
    nspire_bt_toast_text(out, size, BT_HEADPHONES, 0, type == NSPIRE_BT_EV_AUDIO_CONNECTED);
    return (int)strlen(out);
  case NSPIRE_BT_EV_ON:
    n = snprintf(out, size, "Bluetooth on");
    break;
  case NSPIRE_BT_EV_OFF:
    n = snprintf(out, size, "Bluetooth off");
    break;
  case NSPIRE_BT_EV_FAILED:
  {
    bt_port_info_t in;
    bt_port_info(&in);
    /* (the port's watchdog: a dongle that stopped answering, no detach:
     * restarted once, else given up; nspire-bt bt_port_expect_in) */
    if (in.mem_fail_what && err != NSPIRE_BT_ENODONGLE && strstr(bt_port_problem(), "not enough memory"))
    {
      /* (the start refused, or the dongle given up: an allocation failed) */
      n = snprintf(out, size, "Bluetooth off: not enough memory (%lu KB)",
                   (unsigned long)(in.mem_fail_bytes + 1023) / 1024);
      break;
    }
    n = snprintf(out, size, "%s", err == NSPIRE_BT_ENODONGLE ? "Bluetooth: dongle unplugged" :
                 in.hung == 1 ? "Bluetooth dongle stopped answering: restarting it" :
                 in.hung == 2 ? "Bluetooth dongle stopped answering: replug it" :
                 in.firmware == 3 ? "Bluetooth: the dongle's firmware file is missing" :
                 /* (offered again after a hub's brown-out, no detach for the old one: a new start) */
                 bt_port_state() == BT_PORT_STARTING ? "Bluetooth: restarting the dongle" :
                 "Bluetooth stopped: see Settings > Bluetooth");
    break;
  }
  case NSPIRE_BT_EV_PAD_REFUSED:
    n = snprintf(out, size, "Two controllers in already: %.24s not used", name);
    break;
  case NSPIRE_BT_EV_PAIRED:
    n = snprintf(out, size, "Paired: %.40s", name);
    break;
  case NSPIRE_BT_EV_CONNECT_FAILED:
#if NSPIRE_BT_API_LEVEL >= 3
    if (err == NSPIRE_BT_ERESTART)
    {
      /* (the dongle was restarted under the connect: it is as it was, enter tries again) */
      n = snprintf(out, size, "Bluetooth restarted: %.24s stopped", name);
      break;
    }
#endif
    /* (r19-le) the reason in one plain line (the library's code: an HCI or BTstack status) */
    switch (err)
    {
    case 0x04:   /* page timeout, an LE connect unanswered */
      /* (2026-12-04) a paired Classic pad neither called (the library listened first) nor answered our page: it
       * sleeps, and its center button (PS, Xbox, Home) brings it back; "in pairing mode?" sent the owner to forget it and pair
       * it again ("i gotta forget and pair again") */
      if (paired_classic(name))
        n = snprintf(out, size, "%.24s asleep? Press its %s", name, nspire_bt_center_button(name));
      else
        n = snprintf(out, size, "%.28s didn't answer: in pairing mode?", name);
      break;
    case 0x05: case 0x06: case 0x18: case 0x29:   /* authentication failure, key missing, pairing refused */
      n = snprintf(out, size, "%.28s refused the pairing", name);
      break;
    case 0x0C:   /* command disallowed: the dongle refused it even after its restart (2026-12-05: the library
                  * cancels the dongle's own connect and retries, then restarts the dongle and resumes by itself;
                  * "radio busy, try again" told the owner no) */
      n = snprintf(out, size, "%.22s: replug the Bluetooth dongle", name);
      break;
    case 0x10: case 0x22:   /* connected, its set-up never finished */
      n = snprintf(out, size, "%.24s didn't finish connecting", name);
      break;
    case 0x08: case 0x13: case 0x16: case 0x3E: case 0x6A:   /* the link lost or ended */
      n = snprintf(out, size, "%.28s dropped the link", name);
      break;
    default:
      n = snprintf(out, size, "Couldn't connect to %.28s (%02X)", name, (unsigned)err & 0xFF);
      break;
    }
    break;
  case NSPIRE_BT_EV_NOT_SUPPORTED:
    n = snprintf(out, size, "%.28s: not a controller or headphones", name);
    break;
  default:
    n = snprintf(out, size, "Bluetooth");
    break;
  }
  return n < 0 ? 0 : n >= (int)size ? (int)size - 1 : n;
}

/* ---- pads ---- */

/* the number a pad is shown by: after the highest USB slot in use (the USB
 * pads keep their slots: Controller 1 and 2 are slots 0 and 1), then the
 * Bluetooth ones in their slots' order (all drive the GBA's one player) */
static int pad_number(int slot)
{
  unsigned m = nspire_usbpad_slots();
  int n = 0, i;

  while (m)
  {
    n++;
    m >>= 1;
  }
  for (i = 0; i < slot && i < NSPIRE_BT_PADS; i++)
    if (nspire_bt_pad(i)->connected)
      n++;
  return n + 1;
}

/* What the menus and the picture's corner ask every draw, kept as the pads
 * come and go (no library call on a draw): the first pad's name and kind,
 * each slot's kind name and number (its lights say it). */
static char cached_name[48];
static int cached_kind, slot_numbers[NSPIRE_BT_PADS];
static const char *slot_names[NSPIRE_BT_PADS];

static void pads_changed(void)
{
  int i, first = -1;

  for (i = 0; i < NSPIRE_BT_PADS; i++)
  {
    const struct usbpad_state *s = nspire_bt_pad(i);
    if (!s->connected)
    {
      slot_names[i] = NULL;
      slot_numbers[i] = 0;
      continue;
    }
    if (first < 0)
      first = i;
    slot_names[i] = nspire_bt_kind_name(s->kind);
    if (slot_numbers[i] != pad_number(i))
    {
      slot_numbers[i] = pad_number(i);
      nspire_bt_pad_set_player(i, slot_numbers[i]);   /* its lights say the same number */
    }
  }
  cached_kind = first >= 0 ? nspire_bt_pad(first)->kind : 0;
  if (first >= 0)
    snprintf(cached_name, sizeof(cached_name), "%s (Bluetooth)", nspire_bt_kind_name(cached_kind));
  else
    cached_name[0] = 0;
}

static uint32_t pad_keys_now(int ahead)
{
  uint32_t k = 0;
  int i;

  for (i = 0; i < NSPIRE_BT_PADS; i++)
  {
#if NSPIRE_BT_API_LEVEL >= 4
    const struct usbpad_state *s = ahead ? nspire_bt_pad_ahead(i) : nspire_bt_pad(i);   /* (r19-lat) */
#else
    const struct usbpad_state *s = nspire_bt_pad(i);
#endif
    uint32_t b = s->buttons;

    if (!s->connected)
      continue;
    /* "labels" swaps bottom and right, left and top (as the USB pads') */
    if (nspire_usbpad_layout_labels(s->vid, s->pid))
      b = (b & ~0xF0u) | (b & (USBPAD_SOUTH | USBPAD_WEST)) << 1 | (b & (USBPAD_EAST | USBPAD_NORTH)) >> 1;
    k |= b;
  }
  return k;
}

const char *nspire_bt_glue_pad_name(void)
{
  return started && cached_name[0] ? cached_name : NULL;
}

int nspire_bt_glue_pad_kind(void)
{
  return started ? cached_kind : 0;
}

int nspire_bt_glue_pad_count(void)
{
  return started ? nspire_bt_pad_count() : 0;
}

const char *nspire_bt_glue_slot_name(int slot)
{
  return started && slot >= 0 && slot < NSPIRE_BT_PADS ? slot_names[slot] : NULL;
}

int nspire_bt_glue_slot_number(int slot)
{
  return started && slot >= 0 && slot < NSPIRE_BT_PADS ? slot_numbers[slot] : 0;
}

/* ---- events ---- */

static char failed_pair[64];        /* a "failed" of BTstack going off, waiting for the port's verdict */

/* hub17's (nspire_usbpad_glue.c): 1 from a power fall or a dead hub seen under
 * watch, through the hub's restart, until 5 s after its devices are offered
 * again (or the recovery gives up). The dongle's "unplugged" and "replug it"
 * are then that restart's, and the hub's own toast says it: log only. Weak:
 * 0 in a build without it; host_bt_hub_recovering is the PC tests' stand-in. */
int nspire_hub_recovering(void) __attribute__((weak));
int host_bt_hub_recovering(void) __attribute__((weak));

static int hub_recovering(void)
{
  if (host_bt_hub_recovering && host_bt_hub_recovering())
    return 1;
  return nspire_hub_recovering ? nspire_hub_recovering() : 0;
}
static uint32_t failed_pair_at;

static void take_events(int in_game)
{
  struct nspire_bt_event ev;
  char text[64], who[40];

  while (nspire_bt_next_event(&ev))
  {
    int say = 1;

    n_events++;
    if (ev.type == NSPIRE_BT_EV_PAD_CONNECTED || ev.type == NSPIRE_BT_EV_PAD_DISCONNECTED)
    {
      int slot = ev.player;

      if (slot >= 0)
        ev.player = (int8_t)(pad_number(slot) - 1);   /* (pads_changed sets its lights to it) */
      nspire_padlog_add(PL_BT, PL_BT_PAD, ev.type == NSPIRE_BT_EV_PAD_CONNECTED, (u32)(slot & 0xFF), ev.kind,
                        (u32)ev.addr[3] << 16 | (u32)ev.addr[4] << 8 | ev.addr[5], 0);
      nspire_padlog_milestone(PL_BT, PL_BT_PAD, ev.type == NSPIRE_BT_EV_PAD_CONNECTED, (u32)(slot & 0xFF),
                              ev.kind, (u32)ev.addr[3] << 16 | (u32)ev.addr[4] << 8 | ev.addr[5], 0);
    }
    else if (ev.type == NSPIRE_BT_EV_AUDIO_CONNECTED || ev.type == NSPIRE_BT_EV_AUDIO_DISCONNECTED)
    {
      nspire_padlog_add(PL_BT, PL_BT_AUDIO, ev.type == NSPIRE_BT_EV_AUDIO_CONNECTED, 0, 0,
                        (u32)ev.addr[3] << 16 | (u32)ev.addr[4] << 8 | ev.addr[5], 0);
      nspire_padlog_milestone(PL_BT, PL_BT_AUDIO, ev.type == NSPIRE_BT_EV_AUDIO_CONNECTED, 0, 0,
                              (u32)ev.addr[3] << 16 | (u32)ev.addr[4] << 8 | ev.addr[5], 0);
    }
    else if (ev.type == NSPIRE_BT_EV_ON || ev.type == NSPIRE_BT_EV_FAILED || ev.type == NSPIRE_BT_EV_OFF)
    {
      nspire_padlog_add(PL_BT, PL_BT_STATE, ev.type, (u32)(ev.err & 0xFFFF), (u32)nspire_bt_state(), 0, 0);
      nspire_padlog_milestone(PL_BT, PL_BT_STATE, ev.type, (u32)(ev.err & 0xFFFF), (u32)nspire_bt_state(), 0, 0);
      /* the dongle coming in at the start (it was in) needs no word; a
       * dongle plugged in later, or back, does */
      if (ev.type == NSPIRE_BT_EV_ON)
        say = on_seen || clock_ms() - start_ms >= QUIET_START_MS;
      if (ev.type == NSPIRE_BT_EV_ON)
        on_seen = 1;
      if (ev.type == NSPIRE_BT_EV_OFF)
        say = 0;   /* (the user turned it off: the page says so) */
    }
    else if (ev.type == NSPIRE_BT_EV_SCAN_DONE)
      continue;   /* (the page's list says it) */
    else if (!in_game)
      say = 0;    /* (pairing, a failure, "not a controller": the page's band says it, not a later toast) */
    if (ev.name[0])
      snprintf(who, sizeof(who), "%s", ev.name);
    else
      snprintf(who, sizeof(who), "%02X:%02X:%02X:%02X:%02X:%02X", ev.addr[0], ev.addr[1], ev.addr[2], ev.addr[3],
               ev.addr[4], ev.addr[5]);
    nspire_bt_glue_toast_text(ev.type, ev.player + 1, ev.kind, ev.err, who, text, sizeof(text));
    if (ev.type == NSPIRE_BT_EV_ON)
      failed_pair[0] = 0;
    if (ev.type == NSPIRE_BT_EV_FAILED)
    {
      /* (BTstack off, then the port's verdict on the same dongle: two
       * "failed" events with the same words, nothing on between: said once.
       * Any other repeat, a second unplug after an "on", is said again) */
      if (say && ev.err == NSPIRE_BT_EPORT && failed_pair[0] && !strcmp(text, failed_pair) &&
          clock_ms() - failed_pair_at < FAILED_SAME_MS)
        say = 0;
      failed_pair[0] = 0;
      if (ev.err != NSPIRE_BT_EPORT)
      {
        snprintf(failed_pair, sizeof(failed_pair), "%s", text);
        failed_pair_at = clock_ms();
      }
      /* (a hub being restarted: its dongle gone or given up is the restart's
       * doing, not something to replug; the page and the logs keep it) */
      if (say && (ev.err == NSPIRE_BT_ENODONGLE || strstr(text, ": replug it")) && hub_recovering())
      {
        say = 0;
        bt_port_log("glue: \"%s\" not shown: the hub is being restarted", text);
      }
    }
    snprintf(note, sizeof(note), "%s", text);
    note_ev.type = ev.type;
    note_ev.player = ev.player + 1;
    note_ev.kind = ev.kind;
    note_ev.err = ev.err;
    snprintf(note_ev.name, sizeof(note_ev.name), "%s", who);
    note_seq++;
    if (say)
      toast(text);
  }
}

/* ---- the OS's time ---- */

static void window(void)
{
  u32 old;
  volatile unsigned spin;

  nspire_os_keypad_keep_off();
  old = nspire_irqs_unmask();
  for (spin = 0; spin < 4; spin++)
    ;   /* (a pending interrupt is taken at the first instruction with them on) */
  nspire_irqs_restore(old);
  nspire_os_after_os_time();
  n_windows++;
}

static void poll_now(int in_game);
static void audio_second(u32 t0, u32 t1, u32 t2);
static void hp_delay_update(void);

int nspire_bt_os_time(uint32_t due, uint32_t began, int paced)
{
  u32 since;

  (void)began;
  if (!started)
    return 0;
  {
    u32 t0 = nspire_ticks(), t1;
    /* the dongle's transfers complete where the CPU takes the USB interrupt:
     * a moment of it (as the pad glue's windows; the sound's take it too) */
    if (flags & NSPIRE_BT_WANT_IRQ)
      window();
    /* then the run loop: what the window brought, and what blocks (an HCI
     * command is a control request of a few ms, one a poll at most; a file
     * read of the firmware a chunk a poll) out of the frame's spare time, in
     * front of its wait, not in its keys (keys_poll ORs the pads' buttons kept
     * here) */
    t1 = nspire_ticks();
    poll_now(1);
    audio_second(t0, t1, nspire_ticks());   /* (bt10: the headphones' seconds, gpsp_bt.txt.tns) */
  }
  if (!(flags & NSPIRE_BT_WANT_TASK))
    return 0;
  /* the dongle comes or goes: the OS's USB task. The frames' waits sleep in
   * it (OS_WANT_BT: nspire_wait_until, free); a sound adapter streaming
   * gives it its sleeps anyway; else (fast forward has no waits) one every
   * TASK_FORCE_MS, the pad glue's rate */
  (void)due;
  (void)paced;
  if (nspire_audio_serves_os())
    return 0;
  since = nspire_os_since_sleep();
  if (since < (u32)TASK_FORCE_MS * (NSPIRE_TICK_HZ / 1000) || !nspire_os_sleep())
    return 0;
  n_sleeps++;
  return 1;
}

/* ---- the live log ---- */

static uint32_t live_at, live_beat_at, live_count_seen, n_live;
static int live_any;
static int keep_previous_live;
static uint32_t live_critical, live_other;   /* what the last write saw: the watchdog, the port; pads, headphones */
static char beat_line[320];
static uint32_t beat_seq, beat_seq_seen;

static void live_path(char *out, unsigned size, const char *name)
{
  nspire_save_file(out, size, name);
}

/* At the start: a live log left by the last run (it did not end cleanly)
 * kept as gpsp_bt_froze.txt.tns, said in this run's log. */
static void live_keep_last(void)
{
  char from[600], to[600];
  FILE *f;

  live_path(from, sizeof(from), "gpsp_bt_live.txt.tns");
  f = fopen(from, "rb");
  if (!f)
    return;
  {
    /* (r19-bt) its last write's clock against this start's: a run that reset by itself (or lost power and got
     * it back) starts again within about a minute of its last write; one that froze waited for the player's
     * reset (the gap only bounds it: a freeze right after the last write and a quick reset look alike) */
    /* (2026-12-04, later: appended, its last write's clock is the last "clock " in it: its tail read) */
    static char tail[4097];
    const char *c, *last = NULL;
    char *end;
    unsigned long then;
    long size;
    size_t n;
    if (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) > 0)
      (void)fseek(f, size > 4096 ? size - 4096 : 0, SEEK_SET);
    else
      (void)fseek(f, 0, SEEK_SET);
    n = fread(tail, 1, sizeof(tail) - 1, f);
    tail[n] = 0;
    for (c = tail; (c = strstr(c, "clock ")) != NULL; c += 6)
      last = c;
    /* (strtoul, as sscanf's "%lu" reads it: sscanf would link newlib's whole scanf, about 30 KB of code) */
    if (last && (then = strtoul(last + 6, &end, 10), end != last + 6))
      bt_port_log("glue: the last run's live log was last written %lu s before this start",
                  (unsigned long)(nspire_rtc_seconds() - (u32)then));
  }
  fclose(f);
  live_path(to, sizeof(to), "gpsp_bt_froze.txt.tns");
  if (!nspire_file_replace(from, to))
  {
    keep_previous_live = 1;
    nspire_link_log("bluetooth: previous live log could not be archived; kept at gpsp_bt_live.txt.tns");
    return;
  }
  bt_port_log("glue: the last run did not end cleanly: its live Bluetooth log kept as gpsp_bt_froze.txt.tns");
  nspire_link_log("bluetooth: the last run did not end cleanly: its live Bluetooth log is gpsp_bt_froze.txt.tns");
}

/* (no heap taken: the counters from a buffer on the stack, the port's lines
 * as they are kept) */
static uint32_t live_count_written;   /* (r19-quiet) the port's line count at the last live write */
static int live_waited;               /* ...and a write or a marker waited since (nspire_usbquiet.h) */

#define LIVE_ATTEMPTS 12   /* the player's attempts in each live write (the library keeps 40) */

static void write_attempts(FILE *f, char *buf, unsigned size, int latest)
{
#if NSPIRE_BT_API_LEVEL >= 4
  int count = nspire_bt_attempt_count();
  int i = latest && count > latest ? count - latest : 0;
  if (latest && !count)
    return;
  fprintf(f, "\n-- the player's attempts (%d, the oldest first) --\n", count - i);
  for (; i < count; i++)
    if (nspire_bt_attempt_text(i, buf, size))
      fprintf(f, "%s\n", buf);
#endif
}

/* (2026-12-04, later) Appended, not rewritten: each write after the run's first adds the port's lines since the
 * last one (every one the port still holds: its ring keeps 600), its heartbeat when new, and the attempts when
 * they changed. A rewrite kept only the latest 64 lines: on Dec 4 the page's searches (ten lines every 10 s)
 * pushed the DualSense's failed connect out of it before the run froze, and the cause was lost. Past
 * LIVE_FILE_MAX the file starts over (the header, the latest lines). Each write is still one small file write. */
#define LIVE_FILE_MAX   (256u * 1024u)
static uint32_t live_bytes;           /* the live log's size after the last write (0: not written in this run) */
/* (2026-12-04, later) The pad log's entries go into the live log too (nspire_padlog_pushed / _line_back): what
 * the dock's hub and the wired controllers did is then in the one file a run that stops leaves behind. The owner's
 * stop of Dec 4: the pad log's last write was 226 s old, the wired Switch Pro and DualSense plugged in after it
 * (the brightness going up and down with them) are in no file. LIVE_PAD_LINES a write at the most (the newest). */
#define LIVE_PAD_LINES 64
static uint32_t live_pad_written, live_pad_seen;

static void live_pad_lines(FILE *f)
{
  static char line[800];
  uint32_t fresh = nspire_padlog_pushed() - live_pad_written;
  unsigned n = fresh > LIVE_PAD_LINES ? LIVE_PAD_LINES : (unsigned)fresh;
  int k;

  if (fresh > n)
    fprintf(f, "pad: (%lu older entries of the pad log since the last write are not here)\n",
            (unsigned long)(fresh - n));
  for (k = (int)n - 1; k >= 0; k--)
    if (nspire_padlog_line_back((unsigned)k, line, sizeof(line)))
      fprintf(f, "pad: %s\n", line);
  live_pad_written = nspire_padlog_pushed();
}
static uint32_t live_att_sig = 1;     /* the attempts' words at the last write, summed */
static uint32_t live_beat_written;    /* the heartbeat's number in the last write */

static uint32_t attempts_sig(char *buf, unsigned size)
{
  uint32_t sig = 0;
#if NSPIRE_BT_API_LEVEL >= 4
  int i, count = nspire_bt_attempt_count();
  for (i = 0; i < count; i++)
    if (nspire_bt_attempt_text(i, buf, size))
    {
      const unsigned char *c;
      for (c = (const unsigned char *)buf; *c; c++)
        sig = sig * 31u + *c;
    }
  sig += (uint32_t)count;
#else
  (void)buf;
  (void)size;
#endif
  return sig;
}

static void live_write(uint32_t now)
{
  char path[600], text[1200];
  FILE *f;
  int k, lines;

  if (keep_previous_live)
    return;
  live_path(path, sizeof(path), "gpsp_bt_live.txt.tns");
  if (live_bytes && live_bytes < LIVE_FILE_MAX)
  {
    uint32_t fresh = bt_port_log_count() - live_count_written, lost = 0, sig;
    long end;

    f = fopen(path, "ab");
    if (!f)
      return;
    fprintf(f, "-- live write %lu at %lu ms, clock %lu s --\n", (unsigned long)n_live + 1,
            (unsigned long)(now - start_ms), (unsigned long)nspire_rtc_seconds());
    for (k = (int)(fresh > 100000u ? 100000u : fresh) - 1; k >= 0; k--)
    {
      const char *l = bt_port_log_recent((unsigned)k);
      if (l && l[0])
        fprintf(f, "%s\n", l);
      else
        lost++;
    }
    if (lost)
      fprintf(f, "(%lu lines since the last write were no longer held by the port's log)\n", (unsigned long)lost);
    live_count_written = bt_port_log_count();
    live_waited = 0;
    live_pad_lines(f);
    if (beat_line[0] && beat_seq != live_beat_written)
      fprintf(f, "%s (the glue's heartbeat)\n", beat_line);
    live_beat_written = beat_seq;
    sig = attempts_sig(text, sizeof(text));
    if (sig != live_att_sig)
    {
      live_att_sig = sig;
      write_attempts(f, text, sizeof(text), LIVE_ATTEMPTS);
    }
    end = ftell(f);
    fclose(f);
    live_bytes = end > 0 ? (uint32_t)end : live_bytes + 1;
    n_live++;
    live_any = 1;
    return;
  }
  f = fopen(path, "wb");
  if (!f)
    return;
  nspire_bt_glue_log_text(text, sizeof(text));
  fprintf(f, "gpSP Bluetooth log, live at %lu ms (write %lu; the exit removes this file: here, the run did not end "
          "cleanly; clock %lu s)\nbuild " NSPIRE_BUILD_GIT "\n%s\n\n", (unsigned long)(now - start_ms), (unsigned long)n_live + 1,
          (unsigned long)nspire_rtc_seconds(), text);
  /* (r19-quiet) every line since the last write, when a wait made them more than LIVE_LINES (as many as the
   * port's ring holds: LIVE_LINES_MAX); (2026-12-04, later) the run's first write: every line so far */
  {
    uint32_t fresh = bt_port_log_count() - live_count_written;
    lines = (live_waited || !live_bytes) && fresh > LIVE_LINES ? (fresh < LIVE_LINES_MAX ? (int)fresh : LIVE_LINES_MAX)
                                                               : LIVE_LINES;
    live_count_written = bt_port_log_count();
    live_waited = 0;
  }
  for (k = lines - 1; k >= 0; k--)
  {
    const char *l = bt_port_log_recent((unsigned)k);
    if (l && l[0])
      fprintf(f, "%s\n", l);
  }
  live_pad_lines(f);
  if (beat_line[0])
    fprintf(f, "%s (the glue's last heartbeat)\n", beat_line);
  live_beat_written = beat_seq;
  /* (2026-12-02) the last LIVE_ATTEMPTS: the owner tried every controller in one run, and a freeze kept only the
   * last two (both the DualSense): the failed Xbox, Switch Pro and 8BitDo ones were lost with the exit's log */
  write_attempts(f, text, sizeof(text), LIVE_ATTEMPTS);
  live_att_sig = attempts_sig(text, sizeof(text));
  {
    long end = ftell(f);
    live_bytes = end > 0 ? (uint32_t)end : 1;
  }
  fclose(f);
  n_live++;
  live_any = 1;
}

/* (2026-12-03) The player is doing Bluetooth now: a search runs, or a connect they asked for is under way. Out of
 * a game (live_tick's in_game 0: the Bluetooth page, the menus; no game sound or play to break up) the live log is
 * written then as if nothing played: a run that reset during "bluetooth stuff" with the sound adapter in had left
 * no live log at all. In a game (a connect still under way after the page was left) R11t's rule stands. */
static int player_on_bt(void)
{
#if NSPIRE_BT_API_LEVEL >= 2
  const struct nspire_bt_device *d;
  int i;

  if (nspire_bt_scanning())
    return 1;
  for (i = 0; (d = nspire_bt_scan_result(i)) != NULL; i++)
    if (d->attempt == NSPIRE_BT_ATTEMPT_ASKED)
      return 1;
  for (i = 0; (d = nspire_bt_paired(i)) != NULL; i++)
    if (d->attempt == NSPIRE_BT_ATTEMPT_ASKED)
      return 1;
  return 0;
#else
  return nspire_bt_scanning();
#endif
}

/* Each frame's (or menu pass's) poll, after it: the heartbeat line and the
 * live write when they are due (a compare or two otherwise). */
static void live_tick(int in_game)
{
  uint32_t now, critical, other;
  bt_port_info_t in;
  int streaming, on_bt;

  if (n_live >= LIVE_MAX)
    return;
  now = clock_ms();
  if (now - live_at < LIVE_URGENT_MS)
    return;

  bt_port_info(&in);
  if (!in.dongles_seen && !bt_port_problem()[0])
    return;
  if (bt_port_usb_active() && now - live_beat_at >= (in_game ? LIVE_BEAT_MS : LIVE_BEAT_MENU_MS))
  {
    int n;
    /* the heartbeat: the glue's own line (never in the port's ring, where
     * a long session's would push the incident's lines out), replaced */
    live_beat_at = now;
    beat_seq++;
    snprintf(beat_line, sizeof(beat_line), "[%4lu.%03lu] glue: alive: polls %lu (%lu framed), windows %lu, "
             "sleeps %lu; events %lu, ACL in %lu out %lu, hung %u", (unsigned long)(now / 1000),
             (unsigned long)(now % 1000), (unsigned long)n_polls, (unsigned long)n_polls_frame,
             (unsigned long)n_windows, (unsigned long)n_sleeps, (unsigned long)in.events_in,
             (unsigned long)in.acl_in, (unsigned long)in.acl_out, (unsigned)in.hung);
    /* (2026-12-12) what gpSP was doing: a freeze's last heartbeat says it */
    n = (int)strlen(beat_line);
    if (n > 0 && (unsigned)n < sizeof(beat_line))
      snprintf(beat_line + n, sizeof(beat_line) - (unsigned)n, "; now: %s%s%s, pads %d, headphones %s, port %s, "
               "hub %s, wired pads %d", in_game ? "in a game" : "in the menus",
               nspire_bt_scanning() ? ", searching" : "", player_on_bt() ? ", a connect asked" : "",
               nspire_bt_pad_count(), nspire_bt_audio_active() ? "on" : "off",
               bt_port_state() == BT_PORT_READY ? "ready" : bt_port_state() == BT_PORT_STARTING ? "starting" :
               bt_port_state() == BT_PORT_FAILED ? "failed" : "other",
               nspire_usbhub_present() ? "in" : "out", nspire_usbpad_pads());
  }
  if ((bt_port_log_count() == live_count_seen && beat_seq == beat_seq_seen && nspire_padlog_pushed() == live_pad_seen) ||
      !nspire_link_quiet_for_writes())
    return;
  /* (r19-quiet) nor while the OS's USB stack sets a device up, the dongle between its attach and WORKING + 2 s
   * among them (nspire_usbquiet.h): the lines stay in the port's log; the next write has them (live_write: all
   * since the last one, as many as the port's ring keeps) */
  if (!nspire_usb_quiet_for_writes())
  {
    nspire_usb_quiet_held(QW_BTLIVE);
    live_waited = 1;
    return;
  }
  /* critical: the watchdog, the port given up (written whatever plays: the
   * moments a freeze would follow); other changes (pads, headphones, the
   * port's other states) and new lines only while nothing plays that a
   * 100-290 ms stall of the USB callbacks would be heard or felt in (R11t):
   * a sound adapter, headphones, a controller on the cable */
  critical = (in.watchdog_fires & 0xFF) | (u32)in.hung << 8 | (u32)(bt_port_state() == BT_PORT_FAILED) << 12;
  if (bt_port_state() == BT_PORT_STARTING && critical == live_critical)
    return;   /* (r19-bt: no file write while a dongle is brought up, but for the watchdog's moments: the
               * bring-up's own markers say where it is) */
  other = (u32)bt_port_state() | (u32)nspire_bt_pad_count() << 4 | (u32)(nspire_bt_audio_active() != 0) << 8;
  /* (2026-12-03) the sound adapter only while the game's sound plays through it (nspire_usbaudio_audible), and
   * nothing counts while the player is doing Bluetooth (player_on_bt) */
  on_bt = !in_game && player_on_bt();
  streaming = !on_bt && (nspire_usbaudio_audible() || nspire_bt_audio_active() || nspire_usbpad_pads() > 0);
  if (critical == live_critical)
  {
    if (streaming)
      return;
    if (other == live_other && now - live_at < LIVE_GAP_MS)
      return;
    if (other == live_other && nspire_bt_pad_count() && !on_bt)
      return;   /* (new lines alone: not under a Bluetooth controller's play either) */
  }
  live_critical = critical;
  live_other = other;
  live_count_seen = bt_port_log_count();
  live_pad_seen = nspire_padlog_pushed();
  beat_seq_seen = beat_seq;
  live_at = now;
  live_write(now);
}

/* r19-bt (a freeze at quit that left nothing of the exit in any
 * log): the stop's steps (bt_port_config_t.stop_step: the library's, the
 * port's, the USB transport's), each appended to the live log BEFORE it
 * runs (the line alone: a small write), after a fresh live log at the
 * stop's start; a stop that never comes back leaves the step it was in.
 * Not while the link runs (nspire_link_quiet_for_writes, as ever). */
static int stop_marks;
static uint32_t stop_marks_n, stop_marks_ms;
static void live_append(const char *line)
{
  char path[600];
  FILE *f;
  uint32_t t;

  if (!stop_marks || keep_previous_live)
    return;
  t = clock_ms();
  live_path(path, sizeof(path), "gpsp_bt_live.txt.tns");
  f = fopen(path, "ab");
  if (!f)
    return;
  fprintf(f, "%s\n", line);
  fclose(f);
  live_any = 1;
  stop_marks_n++;
  stop_marks_ms += clock_ms() - t;
}

/* r19-bt: the bring-up's markers ("bt start: step N: ...") on storage, but never near a dongle's attach:
 * three unclean runs stopped within 0.1-1 s of an attach behind a hub, each with a live-log write of
 * gpSP's in the poll that saw the attach (a write stalls the USB callbacks 100-290 ms, R11t); a good
 * bring-up had none there. So: no write at the attach (the rings' step) nor inside the upload; a fresh live
 * log at the first request after the port's settle (1.5 s after the attach), at BTstack's power-on, at
 * WORKING, and for the start's firmware read and a waiting connect's turn. A stop in a bring-up leaves the
 * last of these. Not while the link runs; START_MARKS_MAX a run, not counted among the live writes. */
#define START_MARKS_MAX 64
static uint32_t start_marks_n;
static void start_mark(const char *line)
{
  uint32_t n0;

  if (!strstr(line, ": up: ") && !strstr(line, ": BTstack power on") && !strstr(line, ": USB: its first requests") &&
      !strstr(line, "firmware files read once") && !strstr(line, ": connect "))
    return;   /* (the attach moment, the upload's commands: in the log, not written now) */
  if (start_marks_n >= START_MARKS_MAX || !nspire_link_quiet_for_writes())
    return;
  if (!nspire_usb_quiet_for_writes())
  {
    /* Keep the line in the port's log for the next write after USB settles. */
    nspire_usb_quiet_held(QW_BTMARK);
    live_waited = 1;
    return;
  }
  start_marks_n++;
  n0 = n_live;
  live_write(clock_ms());
  n_live = n0;
  if (strcmp(bt_port_log_recent(0), line))
  {
    /* (a port whose log ring does not hold the step's line: it is added at the end) */
    uint32_t ms0 = stop_marks_ms;   /* (not the stop's) */
    stop_marks++;
    live_append(line);
    stop_marks--;
    stop_marks_n--;
    stop_marks_ms = ms0;
  }
}

static void stop_step(const char *line)
{
  if (!strncmp(line, "bt start:", 9) && !stop_marks)
    start_mark(line);
  else
    live_append(line);
}

/* the exit: the full log is written; the live one is not left behind */
static void live_remove(void)
{
  char path[600];

  if (!live_any)
    return;
  live_path(path, sizeof(path), "gpsp_bt_live.txt.tns");
  remove(path);
  live_any = 0;
  live_bytes = 0;
}

/* ---- start, poll ---- */

static void apply_audio_buffer(void)
{
  /* Medium is the library's original 100 ms setting. The negotiated
   * packet lead and the headphones' own buffering are additional. */
  bt_buffer = nspire_audio_buffer;
  nspire_bt_audio_set_latency(70u + 30u * (bt_buffer % 3));
}

static void codec_apply(void)
{
  int mono = nspire_bt_codec == NSPIRE_BT_CODEC_MONO || (nspire_bt_codec == NSPIRE_BT_CODEC_AUTO && !is_cx2);

  /* the CX: mono (SBC stereo costs ~12% of its CPU, docs/profiles.md); the
   * CX II joint stereo, bitpool 35 (the library's default); High: joint
   * stereo, bitpool 53 (A2DP's "high quality", what phones send: the
   * encoder ~7% more, 69 packets a second of 5 frames, not 43 of 8) */
  nspire_bt_audio_set_codec(mono, nspire_bt_codec == NSPIRE_BT_CODEC_HIGH ? 53 : 0);
}

/* An exit() that didn't come through quit(): the store, the stop within
 * what the exit's USB clock leaves (half, 1.5 s at most), the log; a USB
 * callback still inside gpSP: the exit's restart, as quit()'s. Registered
 * after the pad driver's handler (nspire_bt_glue_atexit), so it runs first,
 * while the pad driver and its keep-awake are still up. */
static void stop_at_exit(void)
{
  unsigned left;

  if (!started)
    return;
  nspire_bt_glue_flush();
  left = nspire_exit_usb_left_ms() / 2;
  if (nspire_bt_glue_stop_within(left < 1500 ? left : 1500) != 0)
  {
    nspire_bt_glue_write_log();
    nspire_exit_usb_timed_out("Bluetooth");
  }
  nspire_bt_glue_write_log();
}

void nspire_bt_glue_atexit(void)
{
  if (!exit_set)
    exit_set = atexit(stop_at_exit) == 0;
}

/* The key store written now, from quit() before its USB shutdowns (the stop
 * writes no file), or a menu pass. */
/* r19-bt: a hub that leaves the port and comes back by itself. In a hardware log a bus-powered hub fell off
 * twice in 12 s (once 0.3 s into the radio's first page), then the run stopped 0.02 s into the next page: the
 * dongle's current through a hub with no power of its own. Twice within HUB_DROPS_MS: said once (a toast, the
 * Bluetooth page's line), and the dongle is held (Bluetooth's radio off, the setting kept) until the hub has
 * stayed 10 s or the player asks (the Bluetooth page's switch, off and on). */
#define HUB_DROPS_MS  60000u   /* (2026-12-03: 60 s again. 15 s on Dec 2 only (a2132a8): the dock's two drops 50 s
                                * apart on Dec 2 were taken for the owner moving its cable, and with the hold that
                                * short the dock reset the calculator on Dec 3, nothing moved; bfb64b4, the build
                                * that ran the dock with the dongle, the sound adapter and a wired pad, had 60 s) */
#define HUB_STAY_MS   10000u
static int hub_seen, hub_held;
static uint32_t hub_drop_at[2], hub_back_at;
static unsigned hub_drops, hub_lost_seen;

static void hub_watch(void)
{
  int in = nspire_usbhub_present() != 0;
  unsigned lost = nspire_usbhub_lost();
  uint32_t t = clock_ms();

  /* (r19-usb) the pad glue's one observation of it: a hub that left the port by itself (not the adapter out,
   * not a restart of gpSP's), which also counts it as having no power of its own from then on */
  if (lost != hub_lost_seen)
  {
    hub_lost_seen = lost;
    hub_drop_at[0] = hub_drop_at[1];
    hub_drop_at[1] = t;
    hub_drops++;
    bt_port_log("glue: the hub left the port by itself (%u so far)", hub_drops);
    if (hub_drops >= 2 && t - hub_drop_at[0] < HUB_DROPS_MS && !hub_held && nspire_bt_enabled)
    {
      hub_held = 1;
      bt_port_log("glue: the hub left twice in %lu ms: the dongle held (a hub with its own power, or the dongle "
                  "alone on the adapter)", (unsigned long)(t - hub_drop_at[0]));
      (void)nspire_bt_power(0);
      toast("The hub lost power: use a powered hub or the dongle alone");
    }
  }
  if (!hub_seen && in)
    hub_back_at = t;
  if (hub_held && in && t - hub_back_at >= HUB_STAY_MS)
    nspire_bt_glue_hub_release();
  hub_seen = in;
}

int nspire_bt_glue_hub_held(void)
{
  return hub_held;
}

/* A hub came onto the port or left it by itself: the pad glue's word (it watches the port whether or not
 * Bluetooth has anything to do). With Bluetooth on and nothing for it to do (no dongle yet) the per-frame sites
 * have stopped calling the poll, and the library's own USB match takes a dongle only: without this a hub plugged
 * in after that was never seen here, so neither the hub watch (two drops in a minute) nor the menus' OS time
 * for a hub's devices ran for it. One poll follows; the hub watch then keeps the glue awake while the hub is in. */
void nspire_bt_glue_hub_news(void)
{
  if (started && nspire_bt_enabled)
    nspire_bt_live = 1;
}

void nspire_bt_glue_hub_release(void)
{
  if (!hub_held)
    return;
  hub_held = 0;
  hub_drops = 0;
  bt_port_log("glue: the dongle no longer held (the hub stayed, or asked)");
  if (started && nspire_bt_enabled)
    (void)nspire_bt_power(1);
}

/* (r19-usb) More asked of the hub than it can pass on (the pad glue's nspire_usbhub_over_budget: a hub with no
 * power of its own, by its own word, whose devices declare more current than the USB rules let it pass on).
 * (2026-12-02) A warning only (the Controller page, a toast, the pad log): Bluetooth as ever. Until then the radio
 * only listened (no automatic reconnect, no search the page started by itself), and on Dec 2 that held the
 * owner's dock, which says it has power of its own, after he had moved its cable (counted then as a hub with no
 * power): the owner's word, "make it work with the dock". The Bluetooth log says it once each time it begins. */
static int quiet_on;

int nspire_bt_glue_power_quiet(void)
{
  return 0;
}

static void power_quiet(void)
{
  int over = nspire_usbhub_over_budget();

  if (over && !quiet_on)
    bt_port_log("glue: more asked of the hub than it can pass on (a warning: Bluetooth as before)");
  quiet_on = over;
}

void nspire_bt_glue_flush(void)
{
  if (started && !bt_port_dead() && bt_port_tlv_dirty())
  {
    nspire_bt_flush();
    n_flushes++;
  }
}

/* A BTstack assert with no guarded call to come back to (bt_port.h's
 * backstop; the library's own calls and polls are guarded, the dongle given
 * up and the game carries on): the game's save and the logs written, then
 * the exit's restart (its message), as a USB shutdown that timed out. */
static void fatal(const char *why)
{
  nspire_link_log("bluetooth: %s: the game's save and the logs, then a restart", why);
  update_backup_force();
  nspire_bt_glue_write_log();
  nspire_usbpad_exit_log();
  nspire_exit_usb_timed_out("Bluetooth (an internal check failed)");
}

static void start(void)
{
  static char dir[512];
  bt_port_config_t cfg;

  if (started || stopped)
    return;
  nspire_save_file(dir, sizeof(dir), "bt");
  memset(&cfg, 0, sizeof(cfg));
  cfg.now_ms = clock_ms;
  cfg.sleep_tick = sleep_tick;
  cfg.data_dir = dir;
  cfg.log_level = 1;          /* + every HCI command and event in short: the first hardware runs */
  cfg.keep_usb_awake = 0;     /* (the pad glue keeps the OS's USB awake) */
  cfg.fatal = fatal;          /* (a BTstack assert outside the library's guarded calls: the backstop) */
  cfg.stop_step = stop_step;  /* (the stop's steps, each in the live log before it runs) */
  start_ms = clock_ms();
  if (nspire_bt_start(&cfg) != 0)
  {
    char text[64];
    nspire_padlog_add(PL_BT, PL_BT_STATE, 0, 0xFFFF, (u32)nspire_bt_state(), 0, 0);
    nspire_padlog_milestone(PL_BT, PL_BT_STATE, 0, 0xFFFF, (u32)nspire_bt_state(), 0, 0);
    snprintf(note, sizeof(note), "%s", nspire_bt_status());
    note_seq++;
    /* said on screen too (the game's first frames: nspire_bt_glue_frame runs
     * while the toast waits, nspire_bt_live) */
    nspire_bt_glue_toast_text(NSPIRE_BT_EV_FAILED, 0, 0, NSPIRE_BT_EPORT, "", text, sizeof(text));
    toast(text);
    nspire_bt_live = 1;
    return;
  }
  started = 1;
  live_keep_last();
  live_beat_at = clock_ms();
  nspire_bt_wake = bt_port_idle_word();
  nspire_bt_live = 1;     /* (one poll: the state as it starts) */
  nspire_bt_audio_set_input_rate(sound_frequency);
  apply_audio_buffer();
  codec_apply();
}

void nspire_bt_page_install(void);

void nspire_bt_glue_start(void)
{
  nspire_bt_page_install();   /* (Settings lists Bluetooth: its page, nspire_bluetooth.h) */
  if (nspire_bt_enabled)
    start();
}

void nspire_bt_glue_codec(void)
{
  if (started && !bt_port_dead())
    codec_apply();
}

void nspire_bt_glue_apply(void)
{
  if (nspire_bt_enabled)
  {
    if (!started)
      start();
    else
      (void)nspire_bt_power(1);
  }
  else if (started)
    (void)nspire_bt_power(0);
  if (started)
    codec_apply();
}

static int ahead_frame;
static uint32_t n_ahead, n_ahead_reports;
static uint32_t n_latch, n_latch_reports, n_wait_look, n_wait_reports;

/* the dongle's port read on copies (the read-ahead's way): at the vertical blank, or in the frame's wait */
static void look(uint32_t *calls, uint32_t *reports)
{
#if NSPIRE_BT_API_LEVEL >= 4
  int n;

  if (!started || stopped || !nspire_bt_pad_count() || bt_port_state() != BT_PORT_READY)
    return;
  if (flags & NSPIRE_BT_WANT_IRQ)
    window();
  (*calls)++;
  if ((n = nspire_bt_poll_input()) > 0)
  {
    *reports += (uint32_t)n;
    keys = pad_keys_now(1);
  }
#else
  (void)calls;
  (void)reports;
#endif
}

uint32_t nspire_bt_glue_latch(void)
{
  look(&n_latch, &n_latch_reports);
  return keys;
}

void nspire_bt_glue_wait_look(void)
{
  look(&n_wait_look, &n_wait_reports);
}

int nspire_bt_glue_peek(int slot, uint32_t *reports, uint32_t *buttons)
{
  const struct usbpad_state *s;

  if (!started || stopped || slot < 0 || slot >= NSPIRE_BT_PADS)
    return 0;
#if NSPIRE_BT_API_LEVEL >= 4
  s = nspire_bt_pad_ahead(slot);
#else
  s = nspire_bt_pad(slot);
#endif
  if (!s || !s->connected)
    return 0;
  *reports = s->reports;
  *buttons = s->buttons;
  return 1;
}

uint32_t nspire_bt_glue_poll(int in_game)
{
  if (!started)
    return 0;
  if (in_game)
  {
    /* (the frame's poll runs in its OS-time slot: nspire_bt_os_time.) r19-lat: the pads' reports that came in
     * since then, read now, once a game frame (in_game: its number), while the dongle works (not while it
     * starts or stops) and a pad is in: the CPU's interrupts on for a moment (the dongle's completions), no OS
     * sleep, no BTstack: the library decodes what waits in the port on copies (nspire_bt_poll_input), the
     * slot's poll takes the same packets as before. A report that came before the read is in it, not in the
     * next frame's. */
#if NSPIRE_BT_API_LEVEL >= 4
    if (in_game != ahead_frame && nspire_bt_pad_count() && !stopped && bt_port_state() == BT_PORT_READY)
    {
      int n;

      ahead_frame = in_game;
      if (flags & NSPIRE_BT_WANT_IRQ)
        window();
      n_ahead++;
      if ((n = nspire_bt_poll_input()) > 0)
      {
        n_ahead_reports += (uint32_t)n;
        keys = pad_keys_now(1);
      }
    }
#endif
    /* The USB interrupt can report a physical unplug before the full BT
     * poll retires the pad slots, including during the window above. */
    if (keys && bt_port_state() != BT_PORT_READY)
      keys = 0;
    return keys;
  }
  /* a menu pass: no frame loop places the dongle's time here */
  menu_seen = 1;
  hub_watch();
  if (flags & NSPIRE_BT_WANT_IRQ)
    window();
  /* (r19-bt) also while Bluetooth waits for its dongle with a USB hub in: a device on a hub is set up by the
   * OS's USB task, which runs only in the OS's time; a hardware log had the dongle's port enabled 6 s before
   * the OS offered it, the menus giving the OS no time meanwhile */
  if (((flags & NSPIRE_BT_WANT_TASK) || (nspire_bt_state() == NSPIRE_BT_NO_DONGLE && nspire_usbhub_present())) &&
      nspire_os_since_sleep() >= (u32)MENU_TASK_MS * (NSPIRE_TICK_HZ / 1000) && nspire_os_sleep())
    n_sleeps++;
  poll_now(0);
  return keys;
}

/* (r19-quiet) the dongle's WORKING as the storage rule reads it: when it began (each poll) */
static uint32_t up_at;
static int up_seen, usb_seen;

static void quiet_track(void)
{
  /* (2026-12-02) the dongle let go (pulled out, its hub gone, given up): the storage rule's departure. The
   * CX II froze twice right as the TP-Link was pulled, each time with a storage write within 0.24 s after it */
  int usb = bt_port_usb_active();
  if (usb_seen && !usb && started && !stopped)
    nspire_usb_quiet_gone("the Bluetooth dongle left");
  usb_seen = usb;
  if (bt_port_state() == BT_PORT_READY)
  {
    if (!up_seen)
    {
      up_seen = 1;
      up_at = clock_ms();
    }
  }
  else
    up_seen = 0;
}

const char *nspire_bt_glue_busy_words(void)
{
  bt_port_info_t in;
  enum bt_port_state s;

  if (!started || stopped)
    return NULL;
  /* (2026-12-02) Bluetooth powering off, its dongle gone or not (BTstack's halting after a pull) */
  if (bt_port_state() == BT_PORT_STOPPING)
    return "the Bluetooth dongle is stopping";
  if (!bt_port_usb_active())
    return NULL;
  if (hub_held && nspire_usbhub_present())
    return "the Bluetooth dongle is held (the hub's power)";
  bt_port_info(&in);
  if (in.hung == 1)
    return "the Bluetooth dongle is restarting";
  s = bt_port_state();
  if (s == BT_PORT_STARTING || s == BT_PORT_NO_DONGLE || s == BT_PORT_STOPPING)
    return "the Bluetooth dongle is starting";
  if (s == BT_PORT_READY && (!up_seen || clock_ms() - up_at < QUIET_UP_MS))
    return "the Bluetooth dongle just started";
  return NULL;
}

/* (r19-quiet) lines the live log has not had yet (nspire_usbquiet.c's marker) */
int nspire_bt_glue_unwritten(void)
{
  return started && live_any && bt_port_log_count() != live_count_seen;
}

static void poll_now(int in_game)
{
  n_polls++;
  n_polls_frame += in_game;
  flags = (unsigned)nspire_bt_poll();
  quiet_track();
  nspire_usb_quiet_poll();
  if (flags & NSPIRE_BT_EVENTS)
    take_events(in_game);
  power_quiet();   /* (r19-usb: an automatic reconnect begun in that poll stopped at once while the hub is short) */
  /* (HCI commands go out with the CPU's interrupts on, the OS running
   * meanwhile: its keypad line off again, its busy cursor) */
  if (flags & NSPIRE_BT_WANT_IRQ)
    nspire_os_after_os_time();
  nspire_os_want(OS_WANT_BT, (flags & NSPIRE_BT_WANT_TASK) != 0);
  keys = 0;
  {
    /* a pad in or out (Bluetooth or USB), or its kind known later: the
     * numbers, the lights, the names kept (bits 0-7 the USB slots; a byte a
     * Bluetooth slot: connected, its kind) */
    static unsigned seen = ~0u;
    unsigned now_set = nspire_usbpad_slots() & 0xFFu, i;

    for (i = 0; i < NSPIRE_BT_PADS && i < 3; i++)
    {
      const struct usbpad_state *p = nspire_bt_pad((int)i);
      if (p->connected)
        now_set |= (0x80u | (p->kind & 0x7Fu)) << (8 + 8 * i);
    }
    if (now_set != seen)
    {
      seen = now_set;
      pads_changed();
    }
  }
  if (nspire_bt_pad_count() && bt_port_state() == BT_PORT_READY)
    keys = pad_keys_now(0);
  /* the key store's file: a menu's time, never a game frame's */
  if (!in_game && (flags & NSPIRE_BT_WANT_FLUSH) && !nspire_usb_quiet_for_writes())
    nspire_usb_quiet_held(QW_BTKEYS);   /* (r19-quiet: the store stays dirty in memory, flushed when quiet) */
  else if (!in_game && (flags & NSPIRE_BT_WANT_FLUSH))
  {
    nspire_bt_flush();
    n_flushes++;
  }
  /* a hub to watch, frame by frame, and one that just left by itself: looked at BEFORE the word below is
   * worked out, so the poll that a hub's arrival woke (nspire_bt_glue_hub_news) keeps the glue awake */
  hub_watch();
  /* the glue's own work: pads, headphones, toasts, the OS's time; with the
   * port's word 0 too, the per-frame sites stop calling (NSPIRE_BT_IDLE) */
  nspire_bt_live = keys || nspire_bt_pad_count() || toast_rd != toast_wr || bt_mode > 0 ||
                   (flags & (NSPIRE_BT_WANT_IRQ | NSPIRE_BT_WANT_TASK | NSPIRE_BT_AUDIO | NSPIRE_BT_EVENTS)) ||
                   (nspire_bt_enabled && (hub_seen || hub_held || nspire_usbhub_lost() != hub_lost_seen));
  live_tick(in_game);
}

/* ---- toasts in the game ---- */

void nspire_bt_glue_frame(uint32_t hotkeys)
{
  uint32_t now;

  if (!started && toast_rd == toast_wr)
  {
    nspire_bt_live = 0;   /* (a start that failed: its toast is out) */
    return;
  }
  now = clock_ms();
  if (hotkeys || menu_seen)
  {
    holding = 1;
    hold_until = now + HOLD_MS;
    menu_seen = 0;
  }
  if (toast_rd == toast_wr)
    return;
  if (holding && (int32_t)(now - hold_until) < 0)
    return;
  holding = 0;
  if (toast_any && now - toast_at < TOAST_GAP_MS)
    return;
  nspire_osd_message("%s", toast_q[toast_rd++ % TOASTS]);
  toast_any = 1;
  toast_at = now;
  n_toasts++;
}

/* ---- sound ---- */

static unsigned bt_volume = ~0u;

/* bt10: one record a second while headphones stream, for gpsp_bt.txt.tns
 * (the owner's r16 run: the game 55-58 frames, 27-30 pictures while they
 * streamed, the cost not known part by part): the frame's window (the USB
 * interrupt's completions: the dongle's and a sound adapter's), the poll
 * (BTstack, the media clock's blocks: SBC, packets, the transport), the
 * sound's write (the mixer read and resampled into the ring), in the
 * timer's ticks summed; and the library's counters' steps that second. */
#define BT_SEC_KEEP 180                 /* three minutes: 4.7 KB */
struct bt_sec
{
  uint16_t t, frames, polls;
  uint16_t window_10us, poll_10us, poll_max_10us, write_10us;
  uint16_t packets, sbc, cached;
  uint8_t ring_ms, late, under, trims;
  int16_t speed;                  /* the rate's factor - 1, 1/10000 (saturated: +3.2767 at most) */
  uint16_t delay_ms;              /* bt10 review: how late they play (nspire_bt_glue_audio_delay_ms) */
};
static struct bt_sec bt_secs[BT_SEC_KEEP];
static unsigned bt_sec_n;
static u32 sec_at, sec_win, sec_poll, sec_poll_max, sec_write, sec_frames, sec_polls;
static struct nspire_bt_audio_stats sec_st;
static int sec_on;

static uint16_t ticks_10us(u32 t)
{
  u64 v = (u64)t * 100000u / NSPIRE_TICK_HZ;
  return (uint16_t)(v > 65535 ? 65535 : v);
}

static void audio_second(u32 t0, u32 t1, u32 t2)
{
  struct nspire_bt_audio_stats st;
  struct bt_sec *r;

  if (!nspire_bt_audio_active())
  {
    sec_on = 0;
    return;
  }
  if (!sec_on)
  {
    sec_on = 1;
    sec_at = t0;
    sec_win = sec_poll = sec_poll_max = sec_write = sec_frames = sec_polls = 0;
    nspire_bt_audio_stats(&sec_st);
    return;
  }
  sec_win += t1 - t0;
  sec_poll += t2 - t1;
  if (t2 - t1 > sec_poll_max)
    sec_poll_max = t2 - t1;
  sec_polls++;
  if (t2 - sec_at < NSPIRE_TICK_HZ)
    return;
  nspire_bt_audio_stats(&st);
  r = &bt_secs[bt_sec_n++ % BT_SEC_KEEP];
  r->t = (uint16_t)((clock_ms() - start_ms) / 1000u);
  r->frames = (uint16_t)sec_frames;
  r->polls = (uint16_t)sec_polls;
  r->window_10us = ticks_10us(sec_win);
  r->poll_10us = ticks_10us(sec_poll);
  r->poll_max_10us = ticks_10us(sec_poll_max);
  r->write_10us = ticks_10us(sec_write);
  r->packets = (uint16_t)(st.packets - sec_st.packets);
  r->sbc = (uint16_t)(st.encoded - sec_st.encoded);
  r->cached = (uint16_t)(st.cached - sec_st.cached);
  r->ring_ms = (uint8_t)(st.ring_ms > 255 ? 255 : st.ring_ms);
  r->late = (uint8_t)(st.late - sec_st.late > 255 ? 255 : st.late - sec_st.late);
  r->under = (uint8_t)(st.underruns - sec_st.underruns > 255 ? 255 : st.underruns - sec_st.underruns);
  r->trims = (uint8_t)(st.trims - sec_st.trims > 255 ? 255 : st.trims - sec_st.trims);
  {
    /* (bt10 review: in 64 bits, saturated: fast forward's 16x is 15 x 10000) */
    int64_t sp = ((int64_t)st.speed - 65536) * 10000 / 65536;
    r->speed = (int16_t)(sp > 32767 ? 32767 : sp < -32768 ? -32768 : sp);
  }
  {
    unsigned d = nspire_bt_glue_audio_delay_ms();
    r->delay_ms = (uint16_t)(d > 65535 ? 65535 : d);
  }
  sec_st = st;
  sec_at = t2;
  sec_win = sec_poll = sec_poll_max = sec_write = sec_frames = sec_polls = 0;
}

static void audio_seconds_write(FILE *f)
{
  unsigned first = bt_sec_n > BT_SEC_KEEP ? bt_sec_n - BT_SEC_KEEP : 0, i;

  if (!bt_sec_n)
    return;
  fprintf(f, "\nheadphones' seconds (%u kept of %u): t s; game frames the sound went to them; polls; the frame's"
          " window (USB completions: the dongle's, an adapter's), the poll (BTstack, SBC, packets) and the"
          " sound's write (the mixer resampled into the ring), ms in that second, the longest poll; media"
          " packets, SBC frames encoded (cached silent ones); the ring ms; the rate (+327.67%% at most: fast"
          " forward's); late, underruns, trims; how late they play (their ring and lead averaged, and their"
          " own buffer: a USB card beside them is held back by that, less its own queue)\n",
          bt_sec_n - first, bt_sec_n);
  for (i = first; i < bt_sec_n; i++)
  {
    const struct bt_sec *r = &bt_secs[i % BT_SEC_KEEP];
    int sp = r->speed;
    fprintf(f, "bt %us %u, %u polls; window %u.%02u, poll %u.%02u (max %u.%02u), write %u.%02u ms; %u pkts, %u sbc"
            " (%u cached); ring %u; rate %c%d.%02d%%; late %u under %u trims %u; delay %u ms\n", r->t, r->frames, r->polls,
            r->window_10us / 100, r->window_10us % 100, r->poll_10us / 100, r->poll_10us % 100,
            r->poll_max_10us / 100, r->poll_max_10us % 100, r->write_10us / 100, r->write_10us % 100,
            r->packets, r->sbc, r->cached, r->ring_ms, sp < 0 ? '-' : '+', (sp < 0 ? -sp : sp) / 100,
            (sp < 0 ? -sp : sp) % 100, r->late, r->under, r->trims, r->delay_ms);
  }
}

int nspire_bt_glue_headphones(void)
{
  return started && nspire_bt_audio_active();
}

int nspire_bt_glue_audio_frame(int mode, int usb_streaming)
{
  int take, want;

  if (!started)
    return 0;
  hp_delay_update();
  /* Automatic: the headphones and the USB adapter both, whichever are in
   * (bt10: the owner's "it wont play to 2 audio sources at once"; bt9 gave
   * the headphones the sound alone); Bluetooth: the headphones only; USB
   * adapter: the adapter only (nspire_audio.c reads the setting for the
   * adapter: it plays unless Output is Bluetooth). Glue review 8's fix
   * stands: each output follows the setting every frame, the adapter never
   * plays under Output Bluetooth, the headphones are paused under Output
   * USB adapter. */
  take = nspire_bt_audio_active() && nspire_audio_output != NSPIRE_OUTPUT_USB;
  if (take && bt_buffer != nspire_audio_buffer)
    apply_audio_buffer();         /* a game's own settings were loaded */
  (void)usb_streaming;
  want = take && mode && nspire_audio_enabled && nspire_audio_volume ? mode : 0;
  if (take && bt_volume != nspire_audio_volume % (NSPIRE_VOLUME_MAX + 1))
  {
    bt_volume = nspire_audio_volume % (NSPIRE_VOLUME_MAX + 1);
    nspire_bt_audio_set_volume(bt_volume * 256u / NSPIRE_VOLUME_MAX);
  }
  if (nspire_bt_audio_active() || bt_mode > 0)
  {
    /* (each frame while they stream: pause in the menus and the speed
     * test, normal, fast forward, as the USB adapter's; paused too while
     * they don't take the sound: silence from the library's cached frame,
     * no encoding) */
    nspire_bt_audio_frame_begin(want);
    bt_mode = want;
  }
  if (want)
  {
    n_audio_frames++;
    sec_frames++;
  }
  return want != 0;
}

void nspire_bt_glue_audio_write(const int16_t *lr, unsigned frames)
{
  if (started && frames)
    (void)nspire_bt_audio_write(lr, frames);
}

/* bt10: the mixer's frames read in place by the library, one call a frame
 * (nspire_bt.h nspire_bt_audio_write_mix) */
void nspire_bt_glue_audio_write_mix(uint32_t *w1, unsigned n1, uint32_t *w2, unsigned n2, unsigned flags)
{
  if (started && n1 + n2)
  {
    u32 t = nspire_ticks();
    (void)nspire_bt_audio_write_mix(w1, n1, w2, n2, flags);
    sec_write += nspire_ticks() - t;
  }
}

/* The headphones' delay from the game's frame to the ear, ms: the library's
 * ring and what it sends ahead (its targets, steady), and the headphones'
 * own: their A2DP delay report, or, as most earbuds send none (the owner's
 * "Classic Headphones": 0), BT_SINK_DELAY_MS, what SBC earbuds buffer
 * (100-200 ms by the published measurements; a guess either way). 0 while
 * none stream. */
#define BT_SINK_DELAY_MS 150
/* bt10 review: how late the headphones play the sound written now: what
 * the library's ring and lead measure (ring_ms, ahead_ms), averaged over
 * ~32 frames (the ring wanders a frame either way, the lead a packet), not
 * their targets (after a link stall or a burst the ring sits off its target
 * for a while), and the sink's own buffer (its delay report, or
 * BT_SINK_DELAY_MS). Averaged each frame (nspire_bt_glue_audio_frame) while
 * they stream. */
static uint32_t hp_delay_q8;
static uint16_t hp_sink_ms;
static int hp_delay_have;

static void hp_delay_update(void)
{
  struct nspire_bt_audio_stats st;
  uint32_t v;

  if (!nspire_bt_audio_active())
  {
    hp_delay_have = 0;
    return;
  }
  nspire_bt_audio_stats(&st);
  v = st.ring_ms + st.ahead_ms;
  if (v > 4000)
    v = 4000;
  if (!hp_delay_have)
    hp_delay_q8 = v << 8;
  else
  {
    int32_t d = (int32_t)(v << 8) - (int32_t)hp_delay_q8;
    hp_delay_q8 = (uint32_t)((int32_t)hp_delay_q8 + (d + (d < 0 ? -16 : 16)) / 32);
  }
  hp_sink_ms = (uint16_t)(st.sink_delay_ms ? st.sink_delay_ms : BT_SINK_DELAY_MS);
  hp_delay_have = 1;
}

unsigned nspire_bt_glue_audio_delay_ms(void)
{
  if (!started || !nspire_bt_audio_active() || !hp_delay_have)
    return 0;
  return ((hp_delay_q8 + 128) >> 8) + hp_sink_ms;
}

const char *nspire_bt_glue_headphones_name(void)
{
  int i;
  const struct nspire_bt_device *d = NULL;

  if (!started || !nspire_bt_audio_active())
    return NULL;
  for (i = 0; i < nspire_bt_paired_count(); i++)
    if (nspire_bt_paired(i)->connected && nspire_bt_paired(i)->type == NSPIRE_BT_DEV_HEADPHONES)
      d = nspire_bt_paired(i);
  return d && d->name[0] ? d->name : "headphones";
}

const char *nspire_bt_glue_audio_summary(void)
{
  static char text[80];
  struct nspire_bt_audio_stats st;
  const char *name = nspire_bt_glue_headphones_name();

  if (!name)
    return NULL;
  /* the Sound page's band holds 44 characters: the rate goes first when the
   * name needs the room (bt10: "Bluetooth: Classic Headphones, 44.1 kHz
   * stereo" was cut), then the name is cut */
  nspire_bt_audio_stats(&st);
  {
    char suffix[24];
    int room;
    snprintf(suffix, sizeof(suffix), ", %u.%u kHz %s", (unsigned)(st.rate / 1000), (unsigned)(st.rate % 1000 / 100),
             st.channels == 1 ? "mono" : "stereo");
    if (11 + strlen(name) + strlen(suffix) > 44)
      snprintf(suffix, sizeof(suffix), ", %s", st.channels == 1 ? "mono" : "stereo");
    room = 44 - 11 - (int)strlen(suffix);
    snprintf(text, sizeof(text), "Bluetooth: %.*s%s", room, name, suffix);
  }
  return text;
}

/* ---- what is going on ---- */

/* (2026-11-18, the pad glue's look at a hub after its power fell) what the
 * dongle has brought in so far: HCI events and ACL packets. Reads only. */
uint32_t nspire_bt_usb_traffic(void)
{
  bt_port_info_t in;

  if (!started)
    return 0;
  bt_port_info(&in);
  return in.events_in + in.acl_in;
}

int nspire_bt_usb_active(void)
{
  /* (given up: no longer the driver's working device; the port's restart
   * the watchers make is the replug its message asks for) */
  return started && bt_port_usb_active() && bt_port_state() != BT_PORT_FAILED;
}

const char *nspire_bt_glue_status(void)
{
  if (!started && !stopped && !nspire_bt_enabled)
    return NULL;
  return nspire_bt_status();
}

int nspire_bt_glue_log_text(char *out, unsigned size)
{
  bt_port_info_t in;
  int n;

  if (!size)
    return 0;
  out[0] = 0;
  if (!started && !stopped)
    return snprintf(out, size, "bt: %s", nspire_bt_enabled ? "not started" : "off (setting)");
  bt_port_info(&in);
  n = snprintf(out, size,
               "bt: %s; port: %s%s%s\n"
               "bt: dongle %04x:%04x port %u, firmware %u (%lu B), power-ons %lu, HCI events %lu, ACL in %lu out %lu,"
               " commands %lu, USB errors %lu, drops %lu\n"
               "bt: glue polls %lu (%lu in the frames' OS time), windows %lu, OS sleeps %lu, flushes %lu, events %lu, toasts %lu, sound frames %lu;"
               " the dongle a working device of gpSP's: %s; read ahead at the keys %lu times, %lu reports; at the vertical blank %lu times, %lu reports;"
               " in the frames' waits %lu times, %lu reports\n"
               "bt: watchdog fired %lu, restarts that worked %lu, now %s; live log writes %lu\n"
               "bt: memory: %lu KB held now, peak %lu KB (USB slots, rings, the firmware's copies while uploading);"
               " the last that failed: %lu B (%s)",
               nspire_bt_status(), bt_port_status(), bt_port_problem()[0] ? "; " : "", bt_port_problem(),
               (unsigned)in.vid, (unsigned)in.pid, (unsigned)in.usb_port, (unsigned)in.firmware,
               (unsigned long)in.firmware_bytes, (unsigned long)in.power_ons, (unsigned long)in.events_in,
               (unsigned long)in.acl_in, (unsigned long)in.acl_out, (unsigned long)in.cmds_out,
               (unsigned long)in.usb_errors, (unsigned long)in.drops, (unsigned long)n_polls, (unsigned long)n_polls_frame,
               (unsigned long)n_windows, (unsigned long)n_sleeps, (unsigned long)n_flushes, (unsigned long)n_events,
               (unsigned long)n_toasts, (unsigned long)n_audio_frames, nspire_bt_usb_active() ? "yes" : "no",
               (unsigned long)n_ahead, (unsigned long)n_ahead_reports, (unsigned long)n_latch, (unsigned long)n_latch_reports, (unsigned long)n_wait_look, (unsigned long)n_wait_reports,
               (unsigned long)in.watchdog_fires, (unsigned long)in.recoveries,
               in.hung == 1 ? "restarting the dongle" : in.hung == 2 ? "given up (replug)" : "fine",
               (unsigned long)n_live, (unsigned long)(in.heap_now + 1023) / 1024,
               (unsigned long)(in.heap_peak + 1023) / 1024, (unsigned long)in.mem_fail_bytes,
               in.mem_fail_what == 1 ? "the USB slots at the start" : in.mem_fail_what == 2 ? "the dongle's rings" :
               in.mem_fail_what >= 3 ? "the dongle's firmware" : "none");
  return n < 0 ? 0 : n >= (int)size ? (int)size - 1 : n;
}

/* ---- the exit ---- */

int nspire_bt_glue_stop_within(unsigned ms)
{
  u32 t0;
  int r, any_dongle;

  if (!started)
    return stopped && nspire_bt_stop_pending() ? -1 : 0;
  started = 0;
  stopped = 1;
  t0 = nspire_ticks();
  nspire_os_keypad_keep_off();
  bt_port_log("glue: bt stop begins (within %u ms): each step is in the live log before it runs", ms);
  {
    bt_port_info_t in;
    bt_port_info(&in);
    any_dongle = in.dongles_seen != 0;
  }
  /* (r19-bt: with no dongle ever attached the stop touches no USB: its markers, a dozen file writes, 441 ms on
   * a CX, are not written) */
  if (any_dongle && nspire_link_quiet_for_writes())
  {
    uint32_t n0 = n_live;   /* (the exit's: not one of the run's live writes, counted with the step lines) */
    live_write(clock_ms());
    n_live = n0;
    stop_marks_n++;
    stop_marks = 1;
  }
  r = nspire_bt_stop_within(ms);
  /* a USB callback still inside gpSP: waited for within the budget, else
   * the caller restarts the calculator (nothing is unloaded under it) */
  if (r < 0 && nspire_bt_stop_pending())
  {
    unsigned sleeps = 0;   /* (and by sleeps: with the timer stopped its ticks move only in waits) */
    bt_port_stop_step("glue: a USB callback still inside the OS waited for");
    while (nspire_bt_stop_pending() && (u64)(nspire_ticks() - t0) * 1000 < (u64)ms * NSPIRE_TICK_HZ &&
           sleeps++ < ms / 5 + 1)
      if (!nspire_os_sleep())
        break;
    if (nspire_bt_stop_pending())
      bt_port_log("glue: the callback still inside the OS after %lu ms, %u sleeps (the deadline): the restart",
                  (unsigned long)((u64)(nspire_ticks() - t0) * 1000 / NSPIRE_TICK_HZ), sleeps);
  }
  bt_port_log("glue: bt start-up trail lines written this run: %lu", (unsigned long)start_marks_n);
  bt_port_log("glue: bt stop done in %lu ms (%s); %lu step lines written in %lu ms",
              (unsigned long)((u64)(nspire_ticks() - t0) * 1000 / NSPIRE_TICK_HZ),
              r < 0 && nspire_bt_stop_pending() ? "a callback in the OS" : r > 0 ? "memory left to the OS" : "clean",
              (unsigned long)stop_marks_n, (unsigned long)stop_marks_ms);
  if (any_dongle)
    live_append(bt_port_log_recent(0));
  stop_marks = 0;
  nspire_os_keypad_keep_off();
  nspire_os_after_os_time();
  nspire_os_want(OS_WANT_BT, 0);
  flags = 0;
  keys = 0;
  nspire_bt_live = 0;
  nspire_bt_wake = &zero_word;
  nspire_padlog_add(PL_BT, PL_BT_STOP, r < 0 ? 2 : (u32)r, 0,
                    (u32)((u64)(nspire_ticks() - t0) * 1000 / NSPIRE_TICK_HZ), 0, 0);
  if (r < 0 && nspire_bt_stop_pending())
    return -1;
  return 0;
}

/* gpsp_bt.txt.tns: the port's log (its first lines kept, then the latest),
 * the library's and the port's counters. After the USB shutdowns. */
void nspire_bt_glue_write_log(void)
{
  char path[600], buf[2048];
  FILE *f;
  bt_port_info_t in;

  if (!started && !stopped)
    return;
  /* (only when there is something to read: a dongle was seen, or Bluetooth
   * has a problem; the pad log's Bluetooth lines say the rest) */
  bt_port_info(&in);
  if (!in.dongles_seen && !bt_port_problem()[0] && nspire_bt_state() != NSPIRE_BT_FAILED)
    return;
  nspire_save_file(path, sizeof(path), "gpsp_bt.txt.tns");
  f = fopen(path, "w");
  if (!f)
    return;
  /* (no heap taken: a memory shortage is what this log may have to show) */
  nspire_bt_glue_log_text(buf, sizeof(buf));
  fprintf(f, "gpSP Bluetooth log\nbuild " NSPIRE_BUILD_GIT "\n%s\n\n", buf);
  bt_port_log_fwrite(f);
  if (beat_line[0])
    fprintf(f, "%s (the glue's last heartbeat)\n", beat_line);
  fputs("\n-- the library --\n", f);
  nspire_bt_diag(buf, sizeof(buf));
  fputs(buf, f);
  fputs("\n-- the port --\n", f);
  bt_port_diag(buf, sizeof(buf));
  fputs(buf, f);
  write_attempts(f, buf, sizeof(buf), 0);
  fputc('\n', f);
  audio_seconds_write(f);
  {
    int ok = !ferror(f);
    if (fclose(f) == 0 && ok)
      live_remove();
  }
}

#endif
