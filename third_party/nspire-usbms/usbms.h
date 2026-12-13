/* nspire-usbms: read games from a USB flash drive (FAT32 or exFAT) on a
 * TI-Nspire CX / CX II, through an OTG adapter (mini-A plug to USB-A socket),
 * and keep small files (saves) on it.
 *
 * Use:
 *   usbms_start() once at program start (registers the driver with the OS),
 *   usbms_poll() from the main loop (opens the drive once it is plugged in,
 *   notices when it is pulled out), the file and folder calls below, and
 *   usbms_stop() before the program exits (always: see nspire-usbshim).
 * Nothing is written to a drive unless one of the writing calls at the end
 * of this file is made.
 *
 * A drive that was already plugged in before usbms_start() is not offered to
 * the driver by the OS: usbms_status() says to unplug and replug it.
 * Single-threaded: call everything from the main loop. */
#ifndef NSPIRE_USBMS_H
#define NSPIRE_USBMS_H

/* Includes detach generation checks, cycle-bounded FAT maps and the TI
 * descriptor/status/callback lifetime adapter. */
#define USBMS_SAFE_REMOVABLE_API 1
#define USBMS_PORT_OWNERSHIP_API 1

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum usbms_state {
	USBMS_NONE = 0,   /* no drive (or not yet replugged) */
	USBMS_READY,      /* mounted: files can be opened */
	USBMS_ERROR,      /* a drive is there but can't be used: see usbms_status() */
};

int  usbms_start(void);
void usbms_stop(void);
int  usbms_poll(void);                 /* enum usbms_state; may block up to ~5 s while a drive spins up */
/* A drive that is in and could not be used (USBMS_ERROR: a card reader
 * without its card yet, a drive not ready in time, a read error) gets
 * another try at the next usbms_poll(), without being unplugged. Nothing
 * for a drive that is mounted or gone. */
void usbms_retry(void);
#define USBMS_HAS_RETRY 1
/* 2026-11-18: 1 while the drive that is in could not be opened for lack of
 * memory (USBMS_ERROR, usbms_status() says so): a program may give memory
 * back and usbms_retry(). */
int usbms_no_memory(void);
#define USBMS_HAS_NO_MEMORY 1
const char *usbms_status(void);        /* one line for the user */

/* Files. Paths use '/' and start at the drive's root ("/games/FF7.chd").
 * Reads are fast when large and sequential; seeks are cheap (fast seek). */
typedef struct usbms_file usbms_file_t;
usbms_file_t *usbms_open(const char *path);
long     usbms_read(usbms_file_t *f, void *buf, unsigned long len); /* bytes read, < 0 on error */
int      usbms_seek(usbms_file_t *f, uint64_t pos);                 /* 0 = ok */
uint64_t usbms_tell(usbms_file_t *f);
uint64_t usbms_size(usbms_file_t *f);
void     usbms_close(usbms_file_t *f);

/* Folders. */
typedef struct {
	char name[256];        /* UTF-8 */
	uint64_t size;
	int is_dir;
	uint32_t mtime;        /* last written: seconds since 1970, the FAT time taken as it is (0: none) */
} usbms_entry_t;
typedef struct usbms_dir usbms_dir_t;
usbms_dir_t *usbms_opendir(const char *path);
int  usbms_readdir(usbms_dir_t *d, usbms_entry_t *e);  /* 1 = got one, 0 = end, < 0 error */
void usbms_closedir(usbms_dir_t *d);

/* Counters for a status or debug screen. */
typedef struct {
	char vendor[9], product[17];
	uint64_t bytes;          /* drive size */
	uint32_t block_size;
	uint32_t commands, resets, cache_hits, cache_misses;
	uint32_t filesystem;     /* 0 none, 1 FAT12, 2 FAT16, 3 FAT32, 4 exFAT */
	uint32_t unbuffered;     /* 2026-11-18: times the write buffer could not be taken (no memory): writes
	                          * went out one by one, slower, the same bytes */
} usbms_info_t;
void usbms_info(usbms_info_t *info);

/* 2026-11-18: the bytes of memory the driver holds now, for a program's
 * memory log. Nothing is taken at usbms_start: a drive's read cache (64 KB
 * windows, usbms.c's CACHE_SLOTS) and its transfer memory (64 KB) when it is attached and opened by
 * usbms_poll, given back when it is pulled out, can't be used, or at
 * usbms_stop; the write buffer (64 KB) from a writing call to usbms_tick
 * or usbms_trim (below); each open file
 * or folder its handle (a file ~4.4 KB: FatFs's FIL with its 4 KB sector
 * buffer, and its map of cluster runs). Not
 * enough memory at a drive's opening: USBMS_ERROR, usbms_status() says so,
 * and usbms_retry() or a replug tries again. A transfer the OS could not be
 * made to give up keeps its 64 KB for good (the OS may still write it). */
#define USBMS_HAS_MEM_HELD 1
size_t usbms_mem_held(void);
/* The write buffer is kept through a burst of writing calls (a save is a
 * few): usbms_tick(), from the main loop (cheap, never touches the drive),
 * gives it back once no writing call came for 3 seconds; usbms_trim() at
 * once (memory wanted now). Never while blocks wait in it. */
void usbms_tick(void);
void usbms_trim(void);

/* ---- Writing (2026-11-17) ----
 *
 * For small files written whole (saves). Every call returns when the drive
 * has the data or says why not (USBMS_E_*, also from usbms_error()): nothing
 * is left to be written later. They block for as long as the drive takes:
 * tens of milliseconds to seconds. Not for a main loop that must keep time.
 *
 * usbms_put is the safe way to replace a file: the data goes to
 * "<path>.tmp", is synced, then the old file is removed and the .tmp takes
 * its name. A drive pulled out (or a power cut) at any point leaves the old
 * file as it was, or the new one, or the two names of a replacement half
 * done: no file of the name and the whole new one as "<path>.tmp"; or both
 * names for the one new file (a rename's two folder writes); or, on exFAT,
 * an empty file of the name beside the whole .tmp. usbms_settle(path) makes
 * them one file again: the new one when it was written whole, else the old
 * one. usbms_put and usbms_remove do it first; a program that reads a file
 * it writes with usbms_put calls it before. One that can tell a whole file
 * of its own from a broken one looks at the .tmp first and, when it is not
 * whole (a drive that kept a name and lost the data), calls
 * usbms_discard(path) instead: the .tmp goes, the file of the name stays as
 * it is. Never usbms_remove on a .tmp: it may share its clusters with the
 * file. The drive needs room for the new file beside the old one
 * (USBMS_E_FULL otherwise, the old one kept).
 *
 * After a write the drive failed, the file system is read from the drive
 * again: files opened before are dead (as after a replug). */
#define USBMS_WRITE_API 1
enum {
	USBMS_OK = 0,
	USBMS_E_GONE = -1,       /* no drive, or it was pulled out */
	USBMS_E_PROTECTED = -2,  /* the drive is write-protected */
	USBMS_E_FULL = -3,       /* no room left on it (or in the folder) */
	USBMS_E_IO = -4,         /* the drive failed the write */
	USBMS_E_NAME = -5,       /* a name the file system can't hold, or a folder of the path is missing */
	USBMS_E_NOENT = -6,      /* no such file */
	USBMS_E_EXIST = -7,      /* the name is taken */
	USBMS_E_MEMORY = -8,
};
int usbms_put(const char *path, const void *data, unsigned long len);
/* 0 also when nothing was cut (or there is no .tmp). When it can't be told
 * whether the two names share their clusters (USBMS_E_MEMORY, a read that
 * failed) nothing is removed: the error, and the next call tries again. */
int usbms_settle(const char *path);
int usbms_discard(const char *path);
/* A new file written in pieces (it replaces one of that name at once: for a
 * safe replace use usbms_put). usbms_commit closes it: 0 when all of it is on
 * the drive. usbms_close() instead leaves whatever was written. */
usbms_file_t *usbms_create(const char *path);
long usbms_write(usbms_file_t *f, const void *buf, unsigned long len); /* len, or USBMS_E_* */
int usbms_commit(usbms_file_t *f);
int usbms_remove(const char *path);                    /* a file or an empty folder */
int usbms_rename(const char *from, const char *to);    /* to must not exist */
int usbms_mkdir(const char *path);                     /* with the folders above it; 0 also when it is there */
int usbms_stat(const char *path, usbms_entry_t *e);    /* 0, or USBMS_E_NOENT / USBMS_E_GONE */
/* 1 when the drive is mounted and not write-protected (asks the drive once). */
int usbms_writable(void);
int usbms_error(void);                  /* what the last writing call returned */
const char *usbms_strerror(int error);  /* a few plain words for the user */

#ifdef __cplusplus
}
#endif

#endif
