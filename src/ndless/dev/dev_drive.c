/* The USB flash drive for NesNspire's frontend: nes_devices.h's drive calls over gpSP's nspire_drive.c (vendored
 * byte for byte: README.md) and the owner's nspire-usbms under it (third_party/nspire-usbms). Only what does not
 * need the rest of the device layer is here, so the PC's unit tests build this file with nspire_drive.c as the
 * calculator does (tests/unit/drive_*_test.c); the driver's start, its look at every key read and frame, its
 * stop and its status line are devices_nspire.c's.
 *
 * gpSP's rules, kept: a path on the drive starts with "usb:/" and is routed by that alone (nspire_drive.h
 * DRIVE_PREFIX; the drive's own path is what follows "usb:"); the drive is asked something only from the list, the
 * loader and the menus; a drive the OS attached is opened (its first commands) by the list's look or by the first
 * file opened on it; nothing is asked of a drive on a hub whose devices may be dead. NesNspire calls none of the
 * library's writing calls: a drive is only read. */
#include <string.h>
#include <strings.h>

#include "nspire_drive.h"
#include "usbms.h"
#include "../nes_devices.h"

/* (the pad glue's: a hub that lost its power and may come back; weak: a build without the glue) */
int nspire_usbhub_doubtful(void) __attribute__((weak));

int devices_drive_path(const char *path)
{
  return nspire_drive_path(path);
}

int devices_drive_state(void)
{
  switch (nspire_drive_state())
  {
  case DRIVE_OFF: return DEVICES_DRIVE_OFF;
  case DRIVE_NONE: return DEVICES_DRIVE_NONE;
  case DRIVE_ATTACHED: return DEVICES_DRIVE_OPENING;
  case DRIVE_READY: return DEVICES_DRIVE_READY;
  default: return DEVICES_DRIVE_ERROR;   /* (DRIVE_ERROR, DRIVE_NOMEM: the status line says which) */
  }
}

unsigned devices_drive_epoch(void)
{
  return nspire_drive_epoch();
}

/* gpSP's drive page, each pass (nspire_drive_page.c:76): the OS's time every 50 ms, and a drive that is attached
 * and not opened yet is opened: seconds for one that spins up */
int devices_drive_look(void)
{
  return (int)nspire_drive_menu_tick();
}

/* gpSP's drive page, enter on a drive that could not be opened (nspire_drive_page.c:121) */
void devices_drive_retry(void)
{
  nspire_drive_retry();
}

/* In and opened, and not on a hub whose devices may be dead (nspire_drive.c drive_live). */
static int live(void)
{
  return nspire_drive_state() == DRIVE_READY && !(nspire_usbhub_doubtful && nspire_usbhub_doubtful());
}

/* A folder's entries as the drive has them (UTF-8, in the folder's own order). What nspire_drive_list leaves out
 * is left out here: names that start with a dot and Windows' "System Volume Information"; which files are games
 * is the caller's to say (gpSP's list knows only the GBA's). */
int devices_drive_list(const char *folder, int (*each)(const char *name, int is_dir, void *arg), void *arg)
{
  usbms_dir_t *d;
  usbms_entry_t e;
  int r;

  if (!each || !nspire_drive_path(folder) || !live() || !(d = usbms_opendir(folder + 4)))
    return -1;
  while ((r = usbms_readdir(d, &e)) == 1)
  {
    if (e.name[0] == '.' || !strcasecmp(e.name, "System Volume Information"))
      continue;
    if (!each(e.name, e.is_dir, arg))
    {
      r = 0;
      break;
    }
  }
  usbms_closedir(d);
  return r < 0 ? -1 : 0;
}

/* gpSP's stream on a drive's file (nspire_drive.c nspire_drive_fopen): read only, unbuffered, each fread a read of
 * the drive, fseek and ftell the file's own; a drive that is attached and not opened yet is opened first. */
FILE *devices_drive_fopen(const char *path)
{
  return nspire_drive_fopen(path, "rb");
}

/* g:648, 784 (nspire_host_main.c): around a game's load */
void devices_drive_game_begin(const char *path)
{
  nspire_drive_game_begin(path);
}

void devices_drive_game_end(int loaded)
{
  nspire_drive_game_end(loaded);
}

/* g:696: the drive's own reason, when it has one (gpSP's words) */
const char *devices_drive_load_error(void)
{
  static const char none[] = "";
  const char *why = nspire_drive_load_error(none);

  return why == none ? NULL : why;
}
