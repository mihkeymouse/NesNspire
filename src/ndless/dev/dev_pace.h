/* T5: when the OS gets its time inside a game's frames (gpSP r18 7baa00e
 * nspire_frameskip.c "A pad's OS time when the OS's tick comes", fs:932-1189:
 * the osp_* rules, nspire_frameskip_os_point / os_keys / os_none / os_task),
 * with the frame loop's state as parameters instead of gpSP's globals
 * (nspire_pace, synchronize_flag, next_frame, FRAME_TICKS). PocketSNES's
 * frame points only (emu.cpp: the frame's start after its wait, the picture
 * made, before it is shown); no per-line watch (gpSP's nspire_lines.c arms
 * one: not carried over, gpsp-devices.md 6). DEVNOTES "T5". C. */
#ifndef DEV_PACE_H
#define DEV_PACE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The frame loop as it stands (emu.cpp pace_frame, each frame before its
 * wait): */
struct dev_pace_frame
{
  int normal;            /* gpSP's nspire_pace == PACE_NORMAL: a game's frames (normal play or fast forward), not the speed test's unpaced parts */
  int synced;            /* gpSP's synchronize_flag: the frames are paced (not fast forward) */
  uint32_t next_frame;   /* the frame's due time (timer ticks) */
  uint32_t frame_ticks;  /* a frame's length (timer ticks; gpSP's FRAME_TICKS) */
};

/* The frame points (devices.h DEVICES_OSP_*, gpSP's NSPIRE_OSP_*). */
enum { DEV_PACE_START, DEV_PACE_PRESENT, DEV_PACE_FLIP, DEV_PACE_KEYS };

/* gpSP's nspire_frameskip_os_point (fs:1129-1140). */
void dev_pace_point(int where, const struct dev_pace_frame *f);
/* nspire_frameskip_os_keys (fs:1142-1157): a pad wants a tick at least
 * every 'force' ticks; 1 if the frame loop takes it (r18's glue doesn't
 * call it: its own rule, glue:3693-3696). */
int dev_pace_os_keys(uint32_t force, const struct dev_pace_frame *f);
/* nspire_frameskip_os_none (fs:1159-1166): no pad wants the OS. */
void dev_pace_os_none(void);
/* nspire_frameskip_os_task (fs:1168-1183): the sound's task wants a tick
 * at least every 'force' ticks (0: no more); 1 if the frame loop takes it. */
int dev_pace_os_task(uint32_t force, const struct dev_pace_frame *f);
/* The sleeps the frame points made (gpSP's nspire_frameskip_os_sleeps),
 * and of them the ones forced at the key read (osp_missed_n). */
uint32_t dev_pace_sleeps(uint32_t *missed);
/* The tests: everything forgotten. */
void dev_pace_reset(void);

#ifdef __cplusplus
}
#endif

#endif
