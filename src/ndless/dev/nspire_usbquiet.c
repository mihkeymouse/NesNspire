/* r19-quiet: storage writes kept away from the moments the OS's USB stack is
 * setting a device up (nspire_usbquiet.h has the why and the rule). Cold: a
 * few compares a poll; transition details stay in memory until quiet. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "nspire.h"
#include "nspire_os.h"
#include "nspire_paths.h"
#include "nspire_link.h"
#include "nspire_frontend.h"
#include "nspire_usbquiet.h"

/* (weak: the builds without the pad glue, Bluetooth, the menus' drawing) */
unsigned nspire_usbpad_tree(uint32_t *since_ms, const char **what) __attribute__((weak));
const char *nspire_bt_glue_busy_words(void) __attribute__((weak));
uint32_t nspire_usbpad_keys(void) __attribute__((weak));
uint32_t nspire_bt_glue_poll(int in_game) __attribute__((weak));
void nspire_usb_quiet_band(const char *text) __attribute__((weak));   /* (gui.c: the menus' band, drawn now) */

static int exiting, busy, act_on, act_forced, act_word, gone_set;
static u32 busy_at, act_at, gone_at;
static unsigned held_mask, busy_n, busy_writes, forced_n;
static const char *gone_what;
static char why_text[120], busy_why[120], last_run[400], act_what[40];

static u32 ms_since(u32 at)
{
  return (u32)((u64)(nspire_ticks() - at) * 1000 / NSPIRE_TICK_HZ);
}

/* ---- the rule ---- */

void nspire_usb_quiet_gone(const char *what)
{
  gone_set = 1;
  gone_at = nspire_ticks();
  gone_what = what;
  nspire_usb_quiet_poll();   /* (busy from this moment: before any writer's next look) */
}

const char *nspire_usb_quiet_why(void)
{
  uint32_t since = ~0u;
  const char *what = NULL;
  unsigned bits;

  if (exiting)
    return NULL;
  if (gone_set)
  {
    u32 ms = ms_since(gone_at);
    if (ms < QUIET_GONE_MS)
    {
      snprintf(why_text, sizeof(why_text), "%s %lu ms ago", gone_what ? gone_what : "a device left", (unsigned long)ms);
      return why_text;
    }
    gone_set = 0;
  }
  bits = nspire_usbpad_tree ? nspire_usbpad_tree(&since, &what) : 0;
  if (bits & QUIET_TREE_COMEUP)
    return "a device in its come-up at the adapter";
  if (bits & QUIET_TREE_HUB_WAITING)
    return "a device on a hub port not set up yet";
  if (bits & QUIET_TREE_TRY)
    return "an offered device not judged yet";
  if (bits & QUIET_TREE_HUB_NEWS)
    return "the OS's flag: a hub port changed";
  if (since < QUIET_CHANGE_MS)
  {
    snprintf(why_text, sizeof(why_text), "%s %lu ms ago", what ? what : "a USB port changed", (unsigned long)since);
    return why_text;
  }
  return nspire_bt_glue_busy_words ? nspire_bt_glue_busy_words() : NULL;
}

int nspire_usb_quiet_for_writes(void)
{
#ifdef NSPIRE_HOST
  /* (the PC's tests: GPSP_HOST_QUIET_OFF=1 writes as before this rule, the busy times still seen and counted) */
  static int off = -1;
  if (off < 0)
    off = getenv("GPSP_HOST_QUIET_OFF") && getenv("GPSP_HOST_QUIET_OFF")[0] == '1';
  if (off)
    return 1;
#endif
  return nspire_usb_quiet_why() == NULL;
}

void nspire_usb_quiet_held(unsigned what)
{
  held_mask |= what;
}

static void held_words(char *out, unsigned size)
{
  static const char *const name[] = { "pad log", "link log", "link ring", "Bluetooth live log", "Bluetooth markers",
                                      "Bluetooth keys", "game's save", "autosave", "save state", "settings",
                                      "state times", "other" };
  unsigned i, n = 0;

  out[0] = 0;
  for (i = 0; i < sizeof(name) / sizeof(name[0]); i++)
    if (held_mask & (1u << i))
      n += (unsigned)snprintf(out + n, n < size ? size - n : 0, "%s%s", n ? ", " : "", name[i]);
  if (!n)
    snprintf(out, size, "nothing");
}

/* Old busy markers are still read on the next start, but no marker is written
 * on a USB transition. The link log retains the events in memory until quiet. */
static void mark_path(char *out, unsigned size, const char *name)
{
  nspire_save_file(out, size, name);
}

void nspire_usb_quiet_poll(void)
{
  const char *why;

  if (exiting)
    return;
  why = nspire_usb_quiet_why();
  if (why && !busy)
  {
    busy = 1;
    busy_at = nspire_ticks();
    busy_n++;
    held_mask = 0;
    snprintf(busy_why, sizeof(busy_why), "%s", why);
    if (busy_n <= QUIET_LOG_MAX)
      nspire_link_log("usb quiet: busy (%s): storage writes wait", busy_why);
  }
  else if (!why && busy)
  {
    char held[160];

    busy = 0;
    held_words(held, sizeof(held));
    if (busy_n <= QUIET_LOG_MAX)
      nspire_link_log("usb quiet: quiet again after %lu ms (%s); waited meanwhile: %s", (unsigned long)ms_since(busy_at),
                      busy_why, held);
  }
}

void nspire_usb_quiet_file_call(const char *kind, const char *name)
{
  if (exiting || !busy || !nspire_usb_quiet_why())
    return;
  busy_writes++;
  (void)name;
  (void)kind;
}

/* ---- the player's acts ---- */

static int act_core(const char *what, int in_game)
{
  u32 ms;
  const char *why;

  if (act_forced)
    return 1;
  why = nspire_usb_quiet_why();
  if (!why)
    return 1;
  if (!act_on)
  {
    act_on = 1;
    act_at = nspire_ticks();
    act_word = 0;
    snprintf(act_what, sizeof(act_what), "%s", what);
  }
  ms = ms_since(act_at);
  if (ms >= QUIET_ACT_MAX_MS)
  {
    act_forced = 1;
    forced_n++;
    nspire_link_log("usb quiet: %s went ahead after waiting %lu ms for the USB tree (%s)",
                    act_what, (unsigned long)ms, why);
    nspire_link_log_request_flush();
    return 1;
  }
  if (in_game && !act_word && ms >= QUIET_ACT_WORD_MS)
  {
    act_word = 1;
    nspire_osd_message("%s", QUIET_WAIT_TEXT);
  }
  return 0;
}

int nspire_usb_quiet_act(const char *what, int in_game)
{
  return act_core(what, in_game);
}

void nspire_usb_quiet_act_done(void)
{
  if (act_word)
    nspire_osd_withdraw(QUIET_WAIT_TEXT);
  act_on = act_forced = act_word = 0;
}

int nspire_usb_quiet_wait(const char *what, int band)
{
  int drawn = 0, forced;

  while (!act_core(what, 0))
  {
    if (band && !drawn && ms_since(act_at) >= QUIET_ACT_WORD_MS && nspire_usb_quiet_band)
    {
      drawn = 1;
      nspire_usb_quiet_band(QUIET_WAIT_TEXT);
    }
    /* the OS's time (what it is setting up gets done), and the glues' polls (they see it done) */
    (void)nspire_os_sleep();
    if (nspire_usbpad_keys)
      (void)nspire_usbpad_keys();
    if (nspire_bt_glue_poll)
      (void)nspire_bt_glue_poll(0);
  }
  forced = act_forced;
  nspire_usb_quiet_act_done();
  return !forced;
}

/* (2026-12-02) The player's quit right after a device left: the exit's writes (the game's save, the logs) wait out
 * the rest of QUIET_GONE_MS, the OS given its time (the departure's teardown) and the glues polled. Only that: the
 * other busy times are the exit's as before. At most QUIET_GONE_MS; the menus' band says so after
 * QUIET_ACT_WORD_MS. */
void nspire_usb_quiet_exit_wait(void)
{
  u32 t0, ms;
  int drawn = 0;

  if (exiting || !gone_set || ms_since(gone_at) >= QUIET_GONE_MS)
    return;
  t0 = nspire_ticks();
  while (gone_set && ms_since(gone_at) < QUIET_GONE_MS && ms_since(t0) < QUIET_GONE_MS)
  {
    if (!drawn && ms_since(t0) >= QUIET_ACT_WORD_MS && nspire_usb_quiet_band)
    {
      drawn = 1;
      nspire_usb_quiet_band(QUIET_WAIT_TEXT);
    }
    (void)nspire_os_sleep();
    if (nspire_usbpad_keys)
      (void)nspire_usbpad_keys();
    if (nspire_bt_glue_poll)
      (void)nspire_bt_glue_poll(0);
  }
  ms = ms_since(t0);
  nspire_link_log("usb quiet: the quit waited %lu ms (%s)", (unsigned long)ms, gone_what ? gone_what : "a device left");
}

/* ---- the settings a menu closed with in a busy time ---- */

static int settings_due, settings_forced;
static u32 settings_at;

void nspire_usb_quiet_settings_later(void)
{
  if (settings_due)
    return;
  settings_due = 1;
  settings_at = nspire_ticks();
  held_mask |= QW_SETTINGS;
}

int nspire_usb_quiet_settings_now(void)
{
  const char *why;
  u32 ms;

  if (!settings_due)
    return 0;
  if (settings_forced || nspire_usb_quiet_for_writes())
    return 1;
  ms = ms_since(settings_at);
  if (ms < QUIET_ACT_MAX_MS)
    return 0;
  why = nspire_usb_quiet_why();
  settings_forced = 1;
  forced_n++;
  nspire_link_log("usb quiet: the settings went ahead after waiting %lu ms for the USB tree (%s)",
                  (unsigned long)ms, why ? why : "-");
  nspire_link_log_request_flush();
  return 1;
}

void nspire_usb_quiet_settings_done(void)
{
  settings_due = settings_forced = 0;
}

/* ---- the start and the exit ---- */

void nspire_usb_quiet_start(void)
{
  char path[600], prev[600], text[600], *nl, *made;
  size_t n;
  FILE *f;

  mark_path(path, sizeof(path), QUIET_MARK_FILE);
  f = fopen(path, "r");
  if (!f)
    return;
  n = fread(text, 1, sizeof(text) - 1, f);
  fclose(f);
  text[n] = 0;
  made = strstr(text, "storage writes were made in this busy time");
  if (made && (nl = strchr(made, '\n')) != NULL)
    *nl = 0;
  if ((nl = strchr(text, '\n')) != NULL)
    *nl = 0;
  snprintf(last_run, sizeof(last_run), "%s; %s (its marker: \"%.160s\")", QUIET_LAST_RUN,
           made ? made : "no other storage write was recorded (the marker itself was written)", text);
  nspire_link_log("usb quiet: %s", last_run);
  nspire_link_log_request_flush();
  mark_path(prev, sizeof(prev), QUIET_MARK_PREV);
  (void)nspire_file_replace(path, prev);
}

void nspire_usb_quiet_exit(void)
{
  if (exiting)
    return;
  exiting = 1;
  if (act_word)
    nspire_osd_withdraw(QUIET_WAIT_TEXT);
  act_on = act_word = 0;
}

const char *nspire_usb_quiet_last_run(void)
{
  return last_run;
}

void nspire_usb_quiet_counts(unsigned *busy_count, unsigned *marks, unsigned *writes, unsigned *forced)
{
  *busy_count = busy_n;
  *marks = 0;
  *writes = busy_writes;
  *forced = forced_n;
}

#ifdef NSPIRE_HOST
void nspire_usb_quiet_reset(void)
{
  exiting = busy = act_on = act_forced = act_word = settings_due = settings_forced = gone_set = 0;
  held_mask = busy_n = busy_writes = forced_n = 0;
  gone_what = NULL;
  last_run[0] = 0;
}
#endif
