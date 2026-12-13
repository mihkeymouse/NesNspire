/* NesNspire: PocketSNES's frontend/dev/dev_log.c (f166d34) with NesNspire's names for the files and the build (the
 * four LOG_ names, BUILD_TEXT from nspire_build_id.h, dev_host.h for the message line, two sentences); nothing else
 * is changed.
 *
 * The USB log (dev_compat.h "The USB log"): gpSP's link log without the
 * link. gpSP keeps it in nspire_link.c (r18 7baa00e; "l:N" below is that
 * file's line N), because the cable was its first user; the port observer,
 * the arbiter, the bus power cycle and (T4 on) the pad glue write their
 * "seamless:", "reenum:", "usb:" and "pad:" lines into it. PocketSNES has
 * no link, so what is here is that log's part, line for line where it
 * applies:
 *
 *  - a ring of LOG_BYTES (12 KB, l:266) in memory, one line each with the
 *    ms since start (l:283-310); full, the lines after are counted and
 *    said at the end of the file (l:326-336, 517-561);
 *  - the header with the first line of a run (l:351-375): the build
 *    (PocketSNES's version and build name for gpSP's git id), the
 *    calculator and OS, the OS sleep's state, the timer's lines; nothing
 *    plugged in, no line ever: "a game played with nothing on the port
 *    leaves the last log alone" (l:303-307);
 *  - the messages shown before the log started, kept in 6 slots and put
 *    behind the header (l:376-410), then at most 20 as "toast:" lines
 *    (l:563-582);
 *  - written whole (appending has garbled files on the calculator, l:250)
 *    to zPocketSNES_files/pocketsnes_usb.txt.tns, never from the line's
 *    call (a line only asks: nspire_link_log_request_flush), at the write
 *    points: between frames (dev_log_frame_point: l:3080-3087, the flush
 *    if asked, else the live policy: at most every 2 s, 6 times a run,
 *    a heartbeat line every 10 s while something is plugged in, l:3018-3056)
 *    and in the menus (dev_log_menu_point: the pad glue's menu flush,
 *    nspire_usbpad_glue.c:432-441, at most every 2 s and 30 times a run);
 *    none while a USB sound adapter plays (R11t, l:839-853);
 *  - a run's first write moves the older log one place down (_prev only;
 *    gpSP keeps three, l:682-692; a _prev2 or _prev3 an older PocketSNES
 *    left goes then), after reading last time's exit marker (l:756-835),
 *    and marks this run "running" in the marker (l:501-509), which the
 *    exit's "clean" replaces (platform_nspire.cpp), unless that first write
 *    is the exit's own (the "clean" follows at once);
 *  - at exit the marker's lines go in as "exit:" lines and the log is
 *    written once more (l:1638-1660; nspire_exit.c's hand-back calls it).
 *
 * Third review, B-3/B-4/B-5: a run with no port activity writes no log at
 * all. A line logged while dev_log_quiet(1) holds (the quit's "the USB
 * shutdowns begin/done", the start's "the driver isn't started": said at
 * every run) goes into the ring like any other but doesn't make the log
 * one to write; the first line that isn't quiet does (gpSP writes its log
 * at every quit: l:1645-1660 with nspire_exit.c:116, 137).
 *
 * In the menus and at the quit the log is replaced whole through
 * paths.cpp's part and commit (nspire_part_open/commit: a .part written,
 * then renamed in, the old file kept until then): a reset or hang inside a
 * write (the OS runs in each file call: the case the log is for) keeps the
 * last whole log of this run instead of a cut one. In a game (the frame
 * point) it is overwritten plainly, as gpSP does (one file operation a
 * write: the four of a part and commit stalled the game 28-230 ms each, at
 * the plug), at most LOG_GAME_MAX times a run and LOG_GAME_GAP_MS apart
 * (review-t4b S5); what waits is written in the menus or at the quit. The
 * exit marker and the file after the hand-back stay plain writes
 * (platform_nspire.cpp).
 *
 * Not here (the link's own): the heartbeat ring's link figures (only the
 * port's, the timer's and the OS's lines), the linked run's ring and its
 * file (gpsp_link_last.txt.tns, written only while linked), the kept copy
 * of a linked run's log, the link's speed marker.
 *
 * Never call this from an OS callback (l:121-124): it formats and copies. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "nspire.h"
#include "nspire_os.h"
#include "nspire_link.h"
#include "nspire_paths.h"
#include "nspire_audio.h"
#include "nspire_build_id.h"
#include "dev_host.h"

#ifndef BUILD_NAME
#define BUILD_NAME "?"
#endif
#define BUILD_TEXT NSPIRE_BUILD_GIT

#define LOG_FILE      "nesnspire_usb.txt.tns"
#define LOG_PREV      "nesnspire_usb_prev.txt.tns"
#define LOG_PREV2     "nesnspire_usb_prev2.txt.tns"
#define LOG_PREV3     "nesnspire_usb_prev3.txt.tns"

#define LOG_BYTES     12288   /* l:266 */
#define LOG_LINE      520     /* l:267 */
#define BEAT_BYTES    4096    /* l:268 has 12288: there the link's lines too */
static char log_text[LOG_BYTES];
static unsigned log_len, log_lost;
static int log_new, log_flush_wanted, log_written;
static int log_held;           /* lines new since the last write, kept for the menus' or the quit's (nspire_link_log_held) */
static int log_activity, log_quiet, log_quitting;   /* (third review, B-3/B-5: above) */
static int log_in_game;        /* the write is the frame point's (review-t4b S5) */
#define LOG_GAME_MAX 6         /* in-game writes a run (gpSP's LOG_LIVE_MAX) */
#define LOG_GAME_GAP_MS 2000   /* and apart (gpSP's LOG_LIVE_FLUSH_MS) */
static unsigned game_writes;
static u32 game_written_at;
static u32 log_t0;
static char beat_text[BEAT_BYTES];
static unsigned beat_len, beats_dropped;

/* (weak: a build without USB sound has none; nspire_audio.c's) */
int nspire_usbaudio_active(void) __attribute__((weak, noipa));
int nspire_usbaudio_active(void) { return 0; }
/* (the pad glue's heartbeat line, l:1327-1328; weak: none) */
int nspire_usbpad_heartbeat(char *line, unsigned size) __attribute__((weak, noipa));
int nspire_usbpad_heartbeat(char *line, unsigned size) { (void)line; (void)size; return 0; }

static unsigned ticks_us(u32 ticks)
{
  return (unsigned)((u64)ticks * 1000000 / NSPIRE_TICK_HZ);
}

static u32 ms_since(u32 at)
{
  return (u32)((u64)(nspire_ticks() - at) * 1000 / NSPIRE_TICK_HZ);
}

/* l:283-298 */
static int log_into_at(u32 at, char *text, unsigned *len, unsigned bytes, const char *fmt, va_list ap)
{
  char line[LOG_LINE];
  unsigned n;

  n = (unsigned)snprintf(line, sizeof(line), "%6u ", ticks_us(at - log_t0) / 1000);
  vsnprintf(line + n, sizeof(line) - n, fmt, ap);
  n = (unsigned)strlen(line);
  if (*len + n + 1 > bytes)
    return -1;
  memcpy(text + *len, line, n);
  text[*len + n] = '\n';
  *len += n + 1;
  log_new = 1;
  return 0;
}

static int log_into(char *text, unsigned *len, unsigned bytes, const char *fmt, va_list ap)
{
  return log_into_at(nspire_ticks(), text, len, bytes, fmt, ap);
}

/* l:309-315 */
static int pad_os_time = -1;

void nspire_link_log_pad_setting(int os_time)
{
  pad_os_time = os_time;
}

/* l:326-336 */
static void log_raw(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void log_raw(const char *fmt, ...)
{
  va_list ap;

  va_start(ap, fmt);
  if (log_into(log_text, &log_len, LOG_BYTES - 64, fmt, ap) < 0)
    log_lost++;
  va_end(ap);
}

static int clock_logged;   /* l:338 */

/* l:342-349 */
static void log_timer_lines(char *text, unsigned size)
{
  int i;

  log_raw("%s", text);
  for (i = 1; nspire_timer_header_text(i, text, size); i++)
    log_raw("%s", text);
}

/* l:351-366: which build ran, on what calculator, whether the OS can sleep
 * for us, the settings (gpSP's Link mode: none here), the timer's lines. */
static void log_header(void)
{
  char text[LOG_LINE - 120];

  nspire_os_diag_system(text, sizeof(text));
  log_raw("NesNspire build %s; USB log %s; %s", BUILD_TEXT, LOG_FILE, text);
  nspire_os_report(text, sizeof(text));
  log_raw("%s", text);
  log_raw("settings: pad os_time %s", pad_os_time < 0 ? "n/a" : pad_os_time ? "1" : "0");
  if ((clock_logged = nspire_timer_clock_text(text, sizeof(text))))
    log_timer_lines(text, sizeof(text));
}

/* l:368-374 */
static void log_clock(void)
{
  char text[LOG_LINE - 120];

  if (!clock_logged && (clock_logged = nspire_timer_clock_text(text, sizeof(text))))
    log_timer_lines(text, sizeof(text));
}

/* l:376-410: the messages before the log started. */
#define TOASTS_KEPT 6
static struct { u32 at; char text[64]; } toasts[TOASTS_KEPT];
static unsigned toasts_n;
#define TOASTS_LOGGED_MAX 20
static unsigned toasts_logged;

static void log_toasts_kept(void)
{
  unsigned i, first = toasts_n > TOASTS_KEPT ? toasts_n - TOASTS_KEPT : 0;

  for (i = first; i < toasts_n; i++)
  {
    char line[LOG_LINE];
    unsigned n = (unsigned)snprintf(line, sizeof(line), "%6u toast (before the log): %s",
                                    ticks_us(toasts[i % TOASTS_KEPT].at - log_t0) / 1000,
                                    toasts[i % TOASTS_KEPT].text);

    if (log_len + n + 1 > LOG_BYTES - 64)
      break;
    memcpy(log_text + log_len, line, n);
    log_text[log_len + n] = '\n';
    log_len += n + 1;
    log_new = 1;
  }
  toasts_n = 0;
}

/* l:471-481: one small file, whole. */
static void write_small(const char *name, const char *text, unsigned len)
{
  char path[600];
  FILE *f;

  nspire_save_file(path, sizeof(path), name);
  f = fopen(path, "w");
  if (!f)
    return;
  fwrite(text, 1, len, f);
  fclose(f);
}

/* l:501-509: "running" from this run's first write; the exit writes
 * "clean" (platform_nspire.cpp, T2). */
static void marker_running(void)
{
  char text[100];

  snprintf(text, sizeof(text), "running at clock %u s, build %s\n", (unsigned)nspire_rtc_seconds(), BUILD_TEXT);
  write_small(DEV_EXIT_MARKER, text, (unsigned)strlen(text));
}

/* l:512-515 */
int nspire_link_log_started(void)
{
  return log_written || log_activity;
}

void dev_log_quiet(int on)
{
  log_quiet = on;
}

/* l:517-561 (the ring of recent events is the link's: not here). */
void nspire_link_log(const char *fmt, ...)
{
  va_list ap;

  if (!log_len)
  {
    log_header();
    log_toasts_kept();
  }
  else
    log_clock();
  if (!log_quiet)
    log_activity = 1;
  va_start(ap, fmt);
  if (log_into(log_text, &log_len, LOG_BYTES - 64, fmt, ap) < 0)
    log_lost++;
  va_end(ap);
}

/* PocketSNES (third drive review's nit): a line kept for the next write in
 * the menus or at the quit: never by itself a cause of the game's frame
 * point's write (its plain overwrite, at most 6 a run): a USB drive's
 * write line from the save key. Another line's write in a game takes it
 * along. */
void nspire_link_log_held(const char *fmt, ...)
{
  va_list ap;
  int was_new = log_new;

  if (!log_len)
  {
    log_header();
    log_toasts_kept();
  }
  else
    log_clock();
  if (!log_quiet)
    log_activity = 1;
  va_start(ap, fmt);
  if (log_into(log_text, &log_len, LOG_BYTES - 64, fmt, ap) < 0)
    log_lost++;
  va_end(ap);
  log_new = was_new;
  log_held = 1;
}

/* l:563-582: every message into the log (gpSP's nspire_osd_message calls
 * it). (The link's own status lines, which skip their toast twin, aren't
 * here.) */
void nspire_link_log_toast(const char *text)
{
  if (log_len)
  {
    if (toasts_logged < TOASTS_LOGGED_MAX && log_len < LOG_BYTES / 2)
    {
      toasts_logged++;
      nspire_link_log("toast: %s", text);
    }
    return;
  }
  toasts[toasts_n % TOASTS_KEPT].at = nspire_ticks();
  snprintf(toasts[toasts_n % TOASTS_KEPT].text, sizeof(toasts[0].text), "%s", text);
  toasts_n++;
}

/* dev_compat.h: the on-screen message, into the log as gpSP's message call
 * does (l:563-582), and (T4) on PocketSNES's message line with gpSP's rule
 * (dev_osd_show: devices_nspire.c, emu.cpp's line). OSD_TEXT_MAX (64) as
 * gpSP's line holds it. */
void nspire_osd_message(const char *format, ...)
{
  char text[64];
  va_list ap;

  va_start(ap, format);
  vsnprintf(text, sizeof(text), format, ap);
  va_end(ap);
  nspire_link_log_toast(text);
  dev_osd_show(text);
}

/* l:587-612: a heartbeat line into its ring, its oldest out for room. */
static void beat_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void beat_log(const char *fmt, ...)
{
  va_list ap;

  for (;;)
  {
    char *end;
    int fitted;
    va_start(ap, fmt);
    fitted = log_into(beat_text, &beat_len, BEAT_BYTES, fmt, ap);
    va_end(ap);
    if (fitted == 0 || !beat_len)
      return;
    end = memchr(beat_text, '\n', beat_len);
    if (!end)
    {
      beat_len = 0;
      continue;
    }
    beat_len -= (unsigned)(end + 1 - beat_text);
    memmove(beat_text, end + 1, beat_len);
    beats_dropped++;
  }
}

/* l:629-632 */
void nspire_link_log_request_flush(void)
{
  log_flush_wanted = 1;
}

/* l:643-692: the old log one place down, each step checked: a rename that
 * fails is copied instead and said in the new log. */
static unsigned rotation_failed;

static void copy_file(const char *from, const char *to)
{
  FILE *a = fopen(from, "rb"), *b;
  char buf[512];
  size_t n;

  if (!a)
    return;
  b = fopen(to, "wb");
  if (b)
  {
    while ((n = fread(buf, 1, sizeof(buf), a)) > 0)
      fwrite(buf, 1, n, b);
    fclose(b);
  }
  fclose(a);
}

static void move_file(const char *from, const char *to)
{
  FILE *f = fopen(from, "rb");

  if (!f)
    return;
  fclose(f);
  remove(to);
  if (rename(from, to) != 0)
  {
    copy_file(from, to);
    remove(from);
    rotation_failed++;
  }
}

static void drop_file(const char *path)
{
  FILE *f = fopen(path, "rb");

  if (!f)
    return;
  fclose(f);
  remove(path);
}

static void rotate_logs(void)
{
  char path[600], p1[600], p2[600], p3[600];

  nspire_save_file(path, sizeof(path), LOG_FILE);
  nspire_save_file(p1, sizeof(p1), LOG_PREV);
  nspire_save_file(p2, sizeof(p2), LOG_PREV2);
  nspire_save_file(p3, sizeof(p3), LOG_PREV3);
  nspire_part_recover(path);   /* (what a reset in a write left: the last whole log back) */
  drop_file(p3);               /* (an older PocketSNES's: one _prev now) */
  drop_file(p2);
  move_file(path, p1);
}

/* ---- Last time's exit (l:694-835) ---- */

static int last_reported;   /* its lines are in this run's log already */

/* l:700-754: a clean marker that said a file comes after the hand-back:
 * that file, if it is the same run's (the marker's clock in it), or that it
 * never came: the main task stopped after the marker, in the hand-back or
 * in the OS's file call (keys dead after quitting, on both calculators in
 * gpSP's SEAM1). 1 when it didn't come. */
static int check_last_exit(const char *marker, int say)
{
  char path[600], after[2000], want[60];
  unsigned clock = (unsigned)strtoul(marker + 15, NULL, 10);
  FILE *f;
  size_t n = 0;
  char *nl;

  if (!strstr(marker, "after the hand-back: " DEV_EXIT_AFTER " follows"))
    return 0;
  nspire_save_file(path, sizeof(path), DEV_EXIT_AFTER);
  f = fopen(path, "rb");
  if (f)
  {
    n = fread(after, 1, sizeof(after) - 1, f);
    fclose(f);
  }
  after[n] = 0;
  snprintf(want, sizeof(want), "marked clean at clock %u s,", clock);
  nl = strchr(after, '\n');
  if (!n || !strstr(after, want) || !nl)
  {
    if (say)
      nspire_link_log("the last run's exit: its marker (clean at clock %u s) said %s follows, and %s: its main task "
                      "stopped after the marker (in the hand-back or the OS's file call)", clock, DEV_EXIT_AFTER,
                      n ? "it is an older run's" : "it is missing");
    return 1;
  }
  if (!say)
    return 0;
  while (*nl == '\n')
    nl++;
  n = strlen(nl);
  while (n && (nl[n - 1] == '\n' || nl[n - 1] == '\r'))
    nl[--n] = 0;
  {
    char *more = strchr(nl, '\n');

    if (more)
      *more++ = 0;
    nspire_link_log("the last run's exit (clean at clock %u s): %s", clock, nl);
    while (more && *more)
    {
      char *next = strchr(more, '\n');
      if (next)
        *next++ = 0;
      if (*more)
        nspire_link_log("the last run's exit, after the hand-back: %s", more);
      more = next;
    }
  }
  return 0;
}

/* l:772-835 without the link's ring of last events: 0 the last run ended
 * cleanly (or left no marker), 1 its marker says "running" (it never got
 * to its exit), 2 its main task stopped after the marker. 'say': into the
 * log. */
static int check_last_run_report(int say)
{
  static char text[5000];   /* l:777: the marker's exit lines (~1.5 KB, with the picture's ~4.5 KB) */
  char path[600];
  FILE *f;
  size_t n;

  nspire_save_file(path, sizeof(path), DEV_EXIT_MARKER);
  f = fopen(path, "rb");
  if (!f)
    return 0;
  n = fread(text, 1, sizeof(text) - 1, f);
  fclose(f);
  text[n] = 0;
  if (!strncmp(text, "clean at clock ", 15))
    return check_last_exit(text, say) ? 2 : 0;
  if (strncmp(text, "running", 7))
    return 0;
  while (n && (text[n - 1] == '\n' || text[n - 1] == '\r'))
    text[--n] = 0;
  if (say)
    nspire_link_log("the last run did not exit cleanly (its marker: %s)", text);
  return 1;
}

const char *dev_log_last_exit(void)
{
  int r = check_last_run_report(0);

  if (!r)
    return NULL;   /* (its lines wait for the log's first write, l:847-849) */
  check_last_run_report(1);
  last_reported = 1;
  nspire_link_log_request_flush();
  return r == 1 ? "NesNspire didn't close normally last time." :
         "Last time NesNspire stopped while closing.";
}

/* l:839-890 */
static unsigned audio_held_flushes;

void nspire_link_log_flush(void)
{
  char path[600];
  FILE *f;

  /* R11t: no file write while a sound adapter plays (l:841-852). */
  if (log_new && nspire_usbaudio_active())
  {
    log_flush_wanted = 1;
    audio_held_flushes++;
    return;
  }
  if (log_in_game && log_new && log_activity &&
      (game_writes >= LOG_GAME_MAX ||
       (game_writes && ticks_us(nspire_ticks() - game_written_at) / 1000 < LOG_GAME_GAP_MS)))
  {
    log_flush_wanted = 1;   /* (the menus or the quit write it) */
    return;
  }
  if (!log_in_game && log_held)
    log_new = 1;   /* (the menus' or the quit's write: the held lines too) */
  log_flush_wanted = 0;
  if (!log_new || !log_activity)
    return;   /* (nothing new, or only quiet lines: no log this run yet) */
  if (log_in_game)
  {
    game_writes++;
    game_written_at = nspire_ticks();
  }
  nspire_save_file(path, sizeof(path), LOG_FILE);
  if (!log_written)
  {
    log_written = 1;
    if (!last_reported)
      check_last_run_report(1);
    rotate_logs();
    if (rotation_failed)
      nspire_link_log("(%u log file renames failed this run: copied instead)", rotation_failed);
    if (!log_quitting)
      marker_running();
  }
  f = log_in_game ? fopen(path, "w") : nspire_part_open(path);
  if (!f)
    return;
  fwrite(log_text, 1, log_len, f);
  if (log_lost)
    fprintf(f, "(%u more lines didn't fit)\n", log_lost);
  if (beats_dropped)
    fprintf(f, "(%u older heartbeat lines dropped)\n", beats_dropped);
  fwrite(beat_text, 1, beat_len, f);
  {
    int ok = !ferror(f);
    ok &= fclose(f) == 0;
    if (!log_in_game)
      nspire_part_commit(path, ok);
  }
  log_new = log_held = 0;
}

/* ---- The write points ---- */

/* l:3018-3056: the log while something is plugged in (a power-off or a hang
 * loses what's still in memory): new lines at most every LOG_LIVE_FLUSH_MS,
 * LOG_LIVE_MAX writes a run, a heartbeat line every LOG_LIVE_BEAT_MS stands
 * in for what changed. Checked once per LOG_LIVE_FLUSH_MS: a compare a
 * frame. (The link's conditions, linked or a link pending, never hold.) */
#define LOG_LIVE_FLUSH_MS 2000
#define LOG_LIVE_BEAT_MS  10000
#define LOG_LIVE_MAX      6
static u32 live_checked_at, heartbeat_at, beat_usb_bits;
static unsigned live_writes;

/* l:3219-3283, the parts that aren't the link's: the clock, the OS's
 * sleeps, the port's and the screen's lines, the watchdog, the time base,
 * the pad glue's line; a write asked only when the port's bits changed. */
static void heartbeat(void)
{
  char usb[LOG_LINE];
  u32 now = nspire_ticks(), bits = nspire_usb_bits();

  beat_log("heartbeat: clock %u s; OS sleeps %u", (unsigned)nspire_rtc_seconds(), (unsigned)nspire_os_sleeps());
  nspire_os_diag_usb(usb, sizeof(usb));
  beat_log("  %s", usb);
  nspire_os_diag_screen(usb, sizeof(usb));
  beat_log("  %s", usb);
  nspire_os_diag_watch(usb, sizeof(usb));
  beat_log("  %s", usb);
  if (nspire_timer_header_text(1, usb, LOG_LINE - 120))
    beat_log("  %s", usb);
  usb[0] = 0;
  if (nspire_usbpad_heartbeat(usb, 240) && usb[0])
    beat_log("  %s", usb);
  if (bits != beat_usb_bits)
    log_flush_wanted = 1;
  beat_usb_bits = bits;
  heartbeat_at = now;
}

static void log_live_policy(void)
{
  u32 now;

  /* (third review, B-7: the compares first; nothing to write without a
   * line that isn't quiet, so no tick read a frame with nothing plugged in) */
  if (live_writes >= LOG_LIVE_MAX || !log_activity)
    return;
  now = nspire_ticks();
  if (ticks_us(now - live_checked_at) / 1000 < LOG_LIVE_FLUSH_MS)
    return;
  live_checked_at = now;
  if (nspire_usb_plugged() == 1 && ticks_us(now - heartbeat_at) / 1000 >= LOG_LIVE_BEAT_MS)
    heartbeat();
  if (log_new || log_flush_wanted)
  {
    live_writes++;
    nspire_link_log_flush();
  }
}

/* l:3080-3087 (nspire_link_frame_begin): between frames, the log can be
 * written. */
void dev_log_frame_point(void)
{
  log_in_game = 1;
  if (log_flush_wanted)
    nspire_link_log_flush();
  else
    log_live_policy();
  log_in_game = 0;
}

/* nspire_usbpad_glue.c:417-441 (the menu's flush of the glue's lines). */
#define MENU_FLUSH_MS 2000
#define MENU_FLUSHES  30
static u32 menu_flushed_at;
static unsigned menu_flushes;

void dev_log_menu_point(void)
{
  u32 now;

  if (!(log_flush_wanted || log_held) || menu_flushes >= MENU_FLUSHES)
    return;
  now = nspire_ticks();
  if (menu_flushes && now - menu_flushed_at < MENU_FLUSH_MS * (NSPIRE_TICK_HZ / 1000))
    return;
  menu_flushed_at = now;
  menu_flushes++;
  nspire_link_log_flush();
}

/* l:1638-1660, the log's part (the marker is platform_nspire.cpp's): only
 * if this run has a log (a first write would rotate the older logs, for an
 * exit's lines). */
unsigned dev_log_exit_lines(const char *lines)
{
  u32 t0 = nspire_ticks();
  const char *line;

  if (!log_written && !log_activity)
    return 0;
  log_quitting = 1;
  for (line = lines; *line;)
  {
    const char *end = strchr(line, '\n');
    unsigned n = end ? (unsigned)(end - line) : (unsigned)strlen(line);
    if (n)
      nspire_link_log("exit: %.*s", (int)n, line);
    line += n + (end ? 1 : 0);
  }
  nspire_link_log_flush();
  return (unsigned)ms_since(t0);
}

/* l:2439-2457 */
static int usb_is_host(uint32_t bits)
{
  switch (bits >> 28)
  {
  case 2:
    return !(bits & 0x20);
  case 1:
    return !(bits & 0x01);
  }
  return -1;
}

const char *nspire_usb_role_text(uint32_t bits)
{
  int host = usb_is_host(bits);

  return host < 0 ? "role unknown" :
         host ? "this calculator is USB host (adapter end)" : "this calculator is USB device (cable end)";
}

void dev_log_reset(void)
{
  log_len = log_lost = 0;
  log_new = log_flush_wanted = log_written = log_held = 0;
  log_activity = log_quiet = log_quitting = log_in_game = 0;
  game_writes = 0;
  game_written_at = 0;
  log_t0 = nspire_ticks();
  beat_len = beats_dropped = 0;
  clock_logged = 0;
  toasts_n = toasts_logged = 0;
  rotation_failed = 0;
  last_reported = 0;
  audio_held_flushes = 0;
  live_checked_at = heartbeat_at = nspire_ticks();
  beat_usb_bits = 0;
  live_writes = 0;
  menu_flushed_at = 0;
  menu_flushes = 0;
  pad_os_time = -1;
}
