/* r19-quiet: storage writes kept away from the moments the OS's USB stack is
 * setting a device up (nspire_usbquiet.c).
 *
 * Six runs with a Bluetooth dongle on a hub with no power of its own did not
 * end cleanly (CX II, r19). In each, a file write of gpSP's came 0.03 to 1.1 s
 * before the stop while the OS was setting a device up: the pad log and the
 * link log at the end of a try (a drive's or the dongle's) with another device
 * on a hub port connected and not yet made a device of, or the Bluetooth live
 * log and its markers between the dongle's attach and WORKING. A file write
 * stalls the USB callbacks 100-290 ms (R11t). Nothing proves the write is the
 * cause (the same writes happen in runs that went on); it is the one thing
 * present before every stop that is taken away here.
 *
 * The rule, in one place (nspire_usb_quiet_for_writes): storage is written
 * only while the USB tree is quiet:
 *  - no hub port changed in the last QUIET_CHANGE_MS, none connected with no
 *    device made of it yet (until the pad glue gives the port up), the OS's
 *    "a hub port changed" flag down;
 *  - no device in its come-up at the adapter's end, no try of the pad glue in
 *    flight (an offer not judged yet);
 *  - no Bluetooth dongle between its attach and WORKING, held or restarting,
 *    nor within QUIET_UP_MS after WORKING, nor powering off;
 *  - no device gone in the last QUIET_GONE_MS: the adapter's own port's
 *    wires emptied, a hub port's device gone, the dongle let go
 *    (nspire_usb_quiet_gone).
 * gpSP's own writers (the logs, the Bluetooth markers and key store, the
 * game's save, autosaves, the state times) wait with what they hold in memory.
 * The player's own acts (a save state, the settings) wait QUIET_ACT_MAX_MS at
 * the most, with a word on the band after QUIET_ACT_WORD_MS, then go ahead
 * (the link log says so). From the exit on, everything is written as before.
 *
 * Busy transitions and writes forced after the timeout are logged in memory,
 * then flushed once quiet. A stop during a transition can lose those entries.
 * Markers left by older builds are still read and preserved at startup. */
#ifndef NSPIRE_USBQUIET_H
#define NSPIRE_USBQUIET_H

#include <stdint.h>

#define QUIET_CHANGE_MS    3000   /* a hub port's or the port's change: this long */
#define QUIET_GONE_MS      5000   /* a device gone (the adapter's port, a hub port, the dongle): this long */
#define QUIET_UP_MS        2000   /* a dongle's WORKING: this long after it */
#define QUIET_ACT_MAX_MS   10000  /* the player's act waits this long at the most */
#define QUIET_ACT_WORD_MS  300    /* ...and says so on the band after this */
#define QUIET_LOG_MAX      8      /* busy times said in the link log (its 12 KB are for the rest) */
#define QUIET_MARK_FILE    "gpsp_usb_busy.txt.tns"
#define QUIET_MARK_PREV    "gpsp_usb_busy_prev.txt.tns"
#define QUIET_WAIT_TEXT    "Waiting for USB to settle..."
#define QUIET_LAST_RUN     "the last run stopped while the USB tree was busy"

/* The writers that wait (bits of nspire_usb_quiet_held's what). */
enum
{
  QW_PADLOG = 1 << 0, QW_LINKLOG = 1 << 1, QW_LINKRING = 1 << 2, QW_BTLIVE = 1 << 3, QW_BTMARK = 1 << 4,
  QW_BTKEYS = 1 << 5, QW_GAMESAVE = 1 << 6, QW_AUTOSAVE = 1 << 7, QW_STATE = 1 << 8, QW_SETTINGS = 1 << 9,
  QW_STATETIMES = 1 << 10, QW_OTHER = 1 << 11
};

/* The pad glue's word on the tree (nspire_usbpad_tree's bits). */
#define QUIET_TREE_HUB_WAITING 1   /* a hub port connected, no device made of it yet */
#define QUIET_TREE_COMEUP      2   /* a device in its come-up at the adapter's end */
#define QUIET_TREE_TRY         4   /* an offered device the pad glue has not judged yet */
#define QUIET_TREE_HUB_NEWS    8   /* the OS's flag: a port of the hub changed */
/* (nspire_usbpad_glue.c) the bits now; *since_ms: ms since the tree last
 * changed (a hub port's letters, a hub in or out, a device onto the
 * adapter's wires, an offer; ~0 never), *what: that change in a few words */
unsigned nspire_usbpad_tree(uint32_t *since_ms, const char **what);
/* (nspire_bt_glue.c) the dongle between its attach and WORKING (or held,
 * restarting, or within QUIET_UP_MS after WORKING), in a few words; NULL not */
const char *nspire_bt_glue_busy_words(void);

/* (2026-12-02) A device left: the adapter's own port's wires went empty, a
 * hub port lost its device, or the Bluetooth dongle's driver let it go.
 * Storage waits QUIET_GONE_MS from the latest one. Two CX II freezes came
 * right as the TP-Link dongle was pulled, each with a storage write 0-0.24 s
 * after it (the busy marker at a hub port's departure on 50f4558; the pad log
 * on the timer 0.24 s after the adapter's port emptied on 70e9ce2), where
 * arrivals and a hub's departure, held, never stopped a run. what: a few
 * words (a string that lives on). */
void nspire_usb_quiet_gone(const char *what);

/* 1: storage may be written now (above). Always 1 once the exit began. */
int nspire_usb_quiet_for_writes(void);
/* Why not, in a few words; NULL when quiet. */
const char *nspire_usb_quiet_why(void);
/* A writer that waited now (QW_*): said in the link log when the tree is
 * quiet again. */
void nspire_usb_quiet_held(unsigned what);
/* The player's own act (what: "a save state", "the settings") about to write:
 * 1 go ahead (quiet, or it waited QUIET_ACT_MAX_MS: then the link log
 * records it, and its later parts go ahead too); 0 not yet: the caller
 * comes back (a part a frame); in_game: the game's message line says
 * QUIET_WAIT_TEXT after QUIET_ACT_WORD_MS. Its clock runs from the first 0
 * until nspire_usb_quiet_act_done. */
int nspire_usb_quiet_act(const char *what, int in_game);
void nspire_usb_quiet_act_done(void);
/* The same where nothing comes back (a menu's own save): waits here, giving
 * the OS its time and polling the USB glue; band: the menus' band says
 * QUIET_WAIT_TEXT after QUIET_ACT_WORD_MS (gui.c nspire_usb_quiet_band); 1
 * quiet, 0 went ahead after QUIET_ACT_MAX_MS. */
int nspire_usb_quiet_wait(const char *what, int band);
void nspire_usb_quiet_band(const char *text);
/* Observe USB transitions and record them in memory on each transport poll. */
void nspire_usb_quiet_poll(void);
/* The settings a menu closed with while the tree was busy (the player's act,
 * not waited for in place): _later notes them due; _now 1 when they may be
 * written (quiet, or QUIET_ACT_MAX_MS after: then said, as an act that went
 * ahead); _done once written (save_config_file). */
void nspire_usb_quiet_settings_later(void);
int nspire_usb_quiet_settings_now(void);
void nspire_usb_quiet_settings_done(void);
/* The start: the last run's marker read, said in the link log, kept as
 * QUIET_MARK_PREV. */
void nspire_usb_quiet_start(void);
/* (2026-12-02) The player's quit, before the exit begins: waits out the rest of
 * a departure's QUIET_GONE_MS (nspire_usb_quiet_gone), the OS given its time. */
void nspire_usb_quiet_exit_wait(void);
/* The exit began. Allow final writes. */
void nspire_usb_quiet_exit(void);
/* The file calls' wrappers: a write, remove or rename of a file (name), as it
 * is made: counted when made in a busy time. */
void nspire_usb_quiet_file_call(const char *kind, const char *name);
/* The last start's sentence about the run before it ("" none). */
const char *nspire_usb_quiet_last_run(void);
/* (tests) the busy times seen, the markers written, the writes made in a busy
 * time (not the marker's), the acts that went ahead after the wait */
void nspire_usb_quiet_counts(unsigned *busy, unsigned *marks, unsigned *busy_writes, unsigned *forced);
#ifdef NSPIRE_HOST
void nspire_usb_quiet_reset(void);
#endif

#endif
