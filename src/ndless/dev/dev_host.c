/* NesNspire under gpSP's device files (dev_compat.h): the clock, the keys, the files' names, the message line and
 * the exit marker, over nes_platform.h and the frontend's callbacks (nes_devices.h struct devices_host). After
 * PocketSNES's platform_nspire.cpp and paths.cpp (f166d34), which give its vendored copy the same names. */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "common.h"
#include "nspire_os.h"
#include "nspire_exit.h"
#include "nspire_build_id.h"
#include "../nes_platform.h"
#include "../nes_devices.h"
#include "dev_host.h"

const struct devices_host *dev_host;
static char dev_folder[300];

/* The layer's files: a folder of their own beside the program (nesnspire_files), so its logs don't sit among the
 * games; the program's folder if that can't be made. */
void dev_host_start(const struct devices_host *host)
{
  struct stat st;

  dev_host = host;
  dev_folder[0] = 0;
  if (!host || !host->folder)
    return;
  snprintf(dev_folder, sizeof(dev_folder), "%s/nesnspire_files", host->folder);
  if (stat(dev_folder, &st) != 0 && mkdir(dev_folder, 0777) != 0)
    snprintf(dev_folder, sizeof(dev_folder), "%s", host->folder);
}

/* ---- the clock ---- */
u32 nspire_ticks(void)
{
  return plat_ticks();
}

int nspire_timer_runs(void)
{
  return plat_timer_runs();
}

void nspire_wait_until(u32 tick)
{
  plat_wait_until(tick);
}

void nspire_timer_hand_back(void)
{
  plat_timer_hand_back();
}

void nspire_timer_lend(void) {}
void nspire_timer_retake(void) {}

void nspire_timer_usb_probe(uint32_t w[6])
{
  plat_timer_words(w);
}

void nspire_timer_log_text(char *text, u32 size)
{
  plat_timer_text(text, size);
}

/* (the logs' clock line: said once the timer's kind is known, which is at once here) */
int nspire_timer_clock_text(char *text, u32 size)
{
  plat_timer_text(text, size);
  return 1;
}

int nspire_timer_header_text(int line, char *text, u32 size)
{
  if (line != 1)
    return 0;
  plat_timer_text(text, size);
  return 1;
}

u32 nspire_rtc_seconds(void)
{
  return plat_rtc_seconds();
}

int keys_raw_down(void)
{
  return plat_keys_raw();
}

/* ---- the files' names ---- */
void nspire_save_file(char *out, size_t size, const char *name)
{
  if (!out || !size)
    return;
  out[0] = 0;
  if (!dev_folder[0])
    return;   /* (before the start: no file) */
  if (!name)
    name = "";
  if (!strncmp(name, "gpsp_", 5))
    snprintf(out, size, "%s/nesnspire_%s", dev_folder, name + 5);
  else
    snprintf(out, size, "%s/%s", dev_folder, name);
}

void nspire_log_buffered(void *f)
{
  if (f)
    (void)setvbuf((FILE *)f, NULL, _IOFBF, NSPIRE_LOG_BUFFER);
}

static int is_file(const char *path)
{
  struct stat st;
  return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int suffixed(char *out, size_t size, const char *path, const char *suffix)
{
  int n = snprintf(out, size, "%s%s", path, suffix);
  return n >= 0 && (size_t)n < size;
}

/* tmp (a whole file) takes path's name; the calculator's rename doesn't replace a name that exists, so the old
 * file steps aside to path.rollback first and goes once the new one is in (gpSP's nspire_paths.c order). */
int nspire_file_replace(const char *tmp, const char *path)
{
  char old[640];

  if (!strcmp(tmp, path) || !suffixed(old, sizeof(old), path, ".rollback") || !strcmp(tmp, old) || !is_file(tmp))
    return 0;
  if (!is_file(path))
  {
    if (rename(tmp, path) != 0)
      return 0;
    remove(old);
    return 1;
  }
  remove(old);
  if (rename(path, old) != 0)
    return 0;
  if (rename(tmp, path) != 0)
  {
    (void)rename(old, path);
    return 0;
  }
  remove(old);
  return 1;
}

FILE *nspire_part_open(const char *path)
{
  char part[640];
  return suffixed(part, sizeof(part), path, ".part") ? fopen(part, "w") : NULL;
}

int nspire_part_commit(const char *path, int ok)
{
  char part[640];

  if (!suffixed(part, sizeof(part), path, ".part"))
    return 0;
  if (!ok)
  {
    remove(part);
    return 0;
  }
  return nspire_file_replace(part, path);
}

/* What a reset in a replace left: the old file back if the new one never got its name. */
void nspire_part_recover(const char *path)
{
  char old[640], part[640];

  if (!suffixed(old, sizeof(old), path, ".rollback") || !suffixed(part, sizeof(part), path, ".part"))
    return;
  if (is_file(old))
  {
    if (is_file(path))
      remove(old);
    else
      (void)rename(old, path);
  }
  if (is_file(part))
    remove(part);
}

/* ---- the message line: the frontend's, with gpSP's questions about it ---- */
static char osd_text[64];
static u32 osd_at, osd_for;
static int osd_on;

void dev_osd_show(const char *text)
{
  unsigned ms = 1000u + 70u * (unsigned)strlen(text);   /* (menu/nes_osd.c's time for a message) */

  snprintf(osd_text, sizeof(osd_text), "%s", text);
  osd_at = nspire_ticks();
  osd_for = (ms < 2000u ? 2000u : ms) * (NSPIRE_TICK_HZ / 8) / 125;
  osd_on = 1;
  if (dev_host && dev_host->message)
    dev_host->message(osd_text);
}

const char *nspire_osd_visible(void)
{
  if (osd_on && nspire_ticks() - osd_at >= osd_for)
    osd_on = 0;
  return osd_on ? osd_text : NULL;
}

void nspire_osd_withdraw(const char *text)
{
  if (!nspire_osd_visible() || !text || strcmp(text, osd_text))
    return;
  osd_on = 0;
  if (dev_host && dev_host->message)
    dev_host->message("");
}

void nspire_osd_extend(void)
{
  if (nspire_osd_visible())
    dev_osd_show(osd_text);
}

void nspire_reset_timing(void)
{
  if (dev_host && dev_host->timing_reset)
    dev_host->timing_reset();
}

u32 nspire_rom_load_need_mb;

void update_backup_force(void)
{
  if (dev_host && dev_host->save_now)
    dev_host->save_now();
}

/* ---- the exit marker (gpSP's nspire_link.c:1638-1690, PocketSNES's platform_nspire.cpp): the exit's steps and
 * the hardware words, written by nspire_exit.c's hand-back right before the OS gets its keypad back; and, with
 * every key up, the words read back after it. Plain writes, each recognised by its first words. ---- */
unsigned dev_log_exit_lines(const char *lines);
static unsigned exit_clock;

static int exit_file(const char *name, const char *head, const char *lines, const char *tail)
{
  /* (the vendored nspire_exit.c names gpSP's file in the marker: NesNspire's here) */
  static const char gpsp_after[] = "gpsp_exit_after.txt.tns";
  char path[400];
  const char *at;
  FILE *f;
  int ok;

  nspire_save_file(path, sizeof(path), name);
  f = path[0] ? fopen(path, "w") : NULL;
  if (!f)
    return 0;
  fputs(head, f);
  for (; (at = strstr(lines, gpsp_after)); lines = at + sizeof(gpsp_after) - 1)
  {
    fwrite(lines, 1, (size_t)(at - lines), f);
    fputs(DEV_EXIT_AFTER, f);
  }
  fputs(lines, f);
  fputs("\n", f);
  if (tail)
    fputs(tail, f);
  ok = !ferror(f);
  return fclose(f) == 0 && ok;
}

static const char *version_text(void)
{
  return dev_host && dev_host->version ? dev_host->version : "?";
}

void nspire_link_exit_close(const char *lines)
{
  char head[160], tail[40];
  unsigned ms = dev_log_exit_lines(lines);

  exit_clock = nspire_rtc_seconds();
  snprintf(head, sizeof(head), "clean at clock %u s, build NesNspire %s %s\n", exit_clock, version_text(),
           NSPIRE_BUILD_GIT);
  snprintf(tail, sizeof(tail), "log written in %u ms\n", ms);
  exit_file(DEV_EXIT_MARKER, head, lines, tail);
}

void nspire_link_exit_after(const char *line)
{
  char head[200];

  snprintf(head, sizeof(head), "after the hand-back of the run marked clean at clock %u s, build NesNspire %s %s\n",
           exit_clock, version_text(), NSPIRE_BUILD_GIT);
  if (!exit_file(DEV_EXIT_AFTER, head, line, NULL))
  {
    char path[400];
    nspire_save_file(path, sizeof(path), DEV_EXIT_MARKER);
    if (path[0])
      remove(path);
  }
}

void nspire_picture_log_text(char *text, u32 size)
{
  if (size)
    snprintf(text, size, "picture at the quit: %s\n", plat_output_name());
}
