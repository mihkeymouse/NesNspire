/* nspire-usbms: drive state, a small read cache, a run of blocks waiting to
 * be written, FatFs glue and the file API of usbms.h. The USB side comes
 * from usbms_platform.h. */
#include "usbms.h"
#include "usbms_platform.h"
#include "fatfs/ff.h"
#include "fatfs/diskio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Small reads (FAT and directory sectors, the ends of unaligned file reads)
 * go through CACHE_SLOTS aligned windows, least recently used out; reads of a
 * whole window or more go straight into the caller's buffer. Each USB command
 * costs about a millisecond or more, so reading 64 KB (one READ(10)) instead of 512 bytes is
 * nearly free and saves the next dozens of commands. */
#define CACHE_BYTES (64u * 1024u)
/* 2026-11-18: 4 still. Fewer cost a save: a save walks the path's folders,
 * the FAT and the folder it lists after, more windows than 3. With 3, gpSP's
 * drive_tests (FAT32, 512-byte clusters) took 81 commands for a state's save
 * instead of 63 and 19 instead of 8 to read 3 states' headers (FAT16: 22
 * instead of 16, 9 instead of 5); usbms_test's costs (bench), with 2: each
 * 70 KB state saved over 5 commands and 320 KB of reads more on FAT16/FAT32.
 * (A ROM's reads go around the cache: the same with any.) The cache is held
 * only while a drive is open (mem_take). */
#define CACHE_SLOTS 4

struct slot { uint32_t base, blocks, age; int valid; uint8_t *buf; };

static struct {
	int started, state, mounted;
	uint32_t attach_seen;   /* attach generation we last opened */
	uint32_t epoch;         /* bumps on every mount; older handles are dead */
	msc_dev_t dev;
	FATFS fs;
	struct slot cache[CACHE_SLOTS];
	uint32_t clock, hits, misses;
	char status[96];
	/* Writing. FatFs writes a file a cluster at a time (4 KB on most
	 * drives) and each USB command costs about the same whatever its size:
	 * blocks that follow each other wait here and go out as one WRITE(10)
	 * of up to CACHE_BYTES, in the order FatFs wrote them (the drive gets
	 * every block in that order, as without this). Sent before any block
	 * that does not follow them, before a read of them, and at every sync
	 * (each writing call of usbms.h ends in one): nothing stays here once
	 * a call returns. */
	uint8_t *wbuf;
	uint32_t wlba, wblocks;
	int unsynced;           /* something went to the drive since its last SYNCHRONIZE CACHE */
	int werr;               /* the first MSC_* error of a write since the writing call began */
	int last_error;         /* usbms_error() */
	size_t handle_bytes;    /* the open files' and folders' memory (usbms_mem_held) */
	time_t wbuf_used;       /* when a writing call last ended (the write buffer's idle time: usbms_tick) */
	uint32_t unbuffered;    /* writes that went out unbuffered: no memory for the write buffer */
	int no_memory;          /* the drive in could not be opened: not enough memory (usbms_no_memory) */
} g;

struct usbms_file { FIL fil; uint32_t epoch; DWORD *clmt; int writing, failed; size_t bytes; };
struct usbms_dir { DIR dir; uint32_t epoch; };

static const char *const PLUG_IN = "Plug in the USB drive (if it's in, unplug it and plug it back in)";

static void set_status(const char *s) { snprintf(g.status, sizeof g.status, "%s", s); }

static void cache_clear(void)
{
	for (int i = 0; i < CACHE_SLOTS; i++)
		g.cache[i].valid = 0;
}

/* ---- memory (2026-11-18) ----
 * Nothing at usbms_start: the read cache and the transport's memory are
 * taken when a drive is attached (mem_take, from usbms_poll) and given back
 * when it is gone or can't be used (mem_give_back): 0 bytes while no drive is
 * in (on the calculator, the transport's slots: a few words, and memory the
 * OS may still write into, kept for good). The write buffer is taken at a
 * write and kept through a burst of writing calls (a save is several): given
 * back by usbms_tick once none came for USBMS_WBUF_IDLE_S seconds, by
 * usbms_trim, and when the drive is unmounted; never while blocks wait in it. */
#define USBMS_WBUF_IDLE_S 3

static void wb_release(void)
{
	if (g.wblocks)
		return;
	free(g.wbuf);
	g.wbuf = NULL;
}

void usbms_tick(void)
{
	time_t now;
	if (!g.wbuf || g.wblocks)
		return;
	now = time(NULL);
	if (now - g.wbuf_used >= USBMS_WBUF_IDLE_S || now < g.wbuf_used)
		wb_release();
}

void usbms_trim(void) { wb_release(); }

static void mem_give_back(void)
{
	for (int i = 0; i < CACHE_SLOTS; i++) {
		free(g.cache[i].buf);
		g.cache[i].buf = NULL;
		g.cache[i].valid = 0;
	}
	wb_release();
	usbms_platform_mem_give_back();
}

/* 0, or -1 with nothing kept: not enough memory for the drive */
static int mem_take(void)
{
	if (usbms_platform_mem_take() != 0)
		return -1;
	for (int i = 0; i < CACHE_SLOTS; i++) {
		if (!g.cache[i].buf && !(g.cache[i].buf = malloc(CACHE_BYTES))) {
			mem_give_back();
			return -1;
		}
		g.cache[i].valid = 0;
	}
	return 0;
}

size_t usbms_mem_held(void)
{
	size_t n = g.handle_bytes + usbms_platform_mem_held();
	for (int i = 0; i < CACHE_SLOTS; i++)
		if (g.cache[i].buf)
			n += CACHE_BYTES;
	return n + (g.wbuf ? CACHE_BYTES : 0);
}

/* The blocks waiting to be written, written. */
static int wb_flush(void)
{
	if (!g.wblocks)
		return MSC_OK;
	uint32_t n = g.wblocks;
	g.wblocks = 0;
	g.unsynced = 1;
	int r = msc_write(&g.dev, g.wlba, n, g.wbuf);
	if (r != MSC_OK && !g.werr)
		g.werr = r;
	return r;
}

/* Before the drive is read: what waits for these blocks goes out first. */
static int wb_before_read(uint32_t lba, uint32_t count)
{
	if (g.wblocks && lba < g.wlba + g.wblocks && g.wlba < lba + count)
		return wb_flush();
	return MSC_OK;
}

/* Blocks FatFs writes: the read cache holds them as written. */
static void cache_written(uint32_t lba, uint32_t count, const uint8_t *data)
{
	uint32_t bs = g.dev.block_size;
	for (int i = 0; i < CACHE_SLOTS; i++) {
		struct slot *c = &g.cache[i];
		if (!c->valid || lba >= c->base + c->blocks || c->base >= lba + count)
			continue;
		uint32_t from = lba > c->base ? lba : c->base;
		uint32_t to = lba + count < c->base + c->blocks ? lba + count : c->base + c->blocks;
		memcpy(c->buf + (from - c->base) * bs, data + (from - lba) * bs, (to - from) * bs);
	}
}

static int cached_write(uint32_t lba, uint32_t count, const uint8_t *data)
{
	msc_dev_t *d = &g.dev;
	uint32_t bs = d->block_size, per = CACHE_BYTES / bs;
	if (!g.attach_seen || usbms_platform_attached() != g.attach_seen)
		return MSC_GONE;
	if (g.werr)
		return g.werr;         /* a write failed: nothing more until the drive is read again (remount) */
	cache_written(lba, count, data);
	/* (Only blocks that follow the ones waiting join them. A block that waits and is written again,
	 * a folder's sector, goes out a second time, after the first: put into its place among the
	 * waiting ones it would reach the drive before blocks FatFs wrote earlier, and a drive pulled
	 * out then had a file's old name removed and its new name not yet whole.) */
	if (g.wblocks && lba == g.wlba + g.wblocks && g.wblocks + count <= per) {
		memcpy(g.wbuf + g.wblocks * bs, data, count * bs);
		g.wblocks += count;
		return MSC_OK;
	}
	int r = wb_flush();
	if (r != MSC_OK)
		return r;
	if (!g.wbuf && count < per && !(g.wbuf = malloc(CACHE_BYTES)))
		g.unbuffered++;            /* (counted for the program's log: usbms_info) */
	/* (no memory for it: each of FatFs's writes goes out by itself, slower, the same bytes) */
	if (count >= per || !g.wbuf) {
		g.unsynced = 1;
		r = msc_write(d, lba, count, data);
		if (r != MSC_OK && !g.werr)
			g.werr = r;
		return r;
	}
	memcpy(g.wbuf, data, count * bs);
	g.wlba = lba;
	g.wblocks = count;
	return MSC_OK;
}

static int cached_read(uint32_t lba, uint32_t count, uint8_t *out)
{
	msc_dev_t *d = &g.dev;
	if (!out || !count || !d->blocks || lba >= d->blocks || count > d->blocks - lba)
		return MSC_EIO;
	if (!g.attach_seen || usbms_platform_attached() != g.attach_seen)
		return MSC_GONE;
	uint32_t per = CACHE_BYTES / d->block_size;
	if (count < per && !g.cache[0].buf)
		return MSC_EIO;           /* (never: a drive is mounted with its cache) */
	if (count >= per) {
		int w = wb_before_read(lba, count);
		return w != MSC_OK ? w : msc_read(d, lba, count, out);
	}
	while (count) {
		uint32_t base = lba - lba % per;
		struct slot *s = NULL, *oldest = &g.cache[0];
		for (int i = 0; i < CACHE_SLOTS; i++) {
			struct slot *c = &g.cache[i];
			if (c->valid && c->base == base) { s = c; break; }
			if (!c->valid || (oldest->valid && c->age < oldest->age))
				oldest = c;
		}
		if (s)
			g.hits++;
		else {
			g.misses++;
			s = oldest;
			s->valid = 0;
			s->base = base;
			s->blocks = d->blocks - base < per ? d->blocks - base : per;
			int r = wb_before_read(base, s->blocks);
			if (r == MSC_OK)
				r = msc_read(d, base, s->blocks, s->buf);
			if (r != MSC_OK)
				return r;
			s->valid = 1;
		}
		s->age = ++g.clock;
		uint32_t n = s->base + s->blocks - lba;
		if (n > count)
			n = count;
		memcpy(out, s->buf + (lba - base) * d->block_size, n * d->block_size);
		out += n * d->block_size;
		lba += n;
		count -= n;
	}
	return MSC_OK;
}

/* ---- FatFs disk interface (one drive) ---- */

DSTATUS disk_status(BYTE pdrv)
{
	if (!(pdrv == 0 && g.dev.blocks && g.attach_seen &&
	      usbms_platform_attached() == g.attach_seen))
		return STA_NOINIT;
	return g.dev.write_protected ? STA_PROTECT : 0;
}

DSTATUS disk_initialize(BYTE pdrv)
{
	return disk_status(pdrv);
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
	if (disk_status(pdrv) & STA_NOINIT)
		return RES_NOTRDY;
	if (!buff || !count || sector > 0xffffffffu || sector >= g.dev.blocks ||
	    count > g.dev.blocks - (uint32_t)sector)
		return RES_PARERR;
	return cached_read((uint32_t)sector, count, buff) == MSC_OK ? RES_OK : RES_ERROR;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
	if (disk_status(pdrv) & STA_NOINIT)
		return RES_NOTRDY;
	if (!buff || !count || sector > 0xffffffffu || sector >= g.dev.blocks ||
	    count > g.dev.blocks - (uint32_t)sector)
		return RES_PARERR;
	if (g.dev.write_protected)
		return RES_WRPRT;
	return cached_write((uint32_t)sector, count, buff) == MSC_OK ? RES_OK : RES_ERROR;
}

/* The time FatFs stamps what it writes with: the clock as it reads (no
 * time zone on a calculator); a clock that was never set gives 2025. */
DWORD get_fattime(void)
{
	time_t now = time(NULL);
	struct tm *t = now > 315532800 ? gmtime(&now) : NULL;   /* (1980: FAT's first year) */
	if (!t || t->tm_year < 80 || t->tm_year > 207)
		return (DWORD)(2025 - 1980) << 25 | (DWORD)1 << 21 | (DWORD)1 << 16;
	return (DWORD)(t->tm_year - 80) << 25 | (DWORD)(t->tm_mon + 1) << 21 | (DWORD)t->tm_mday << 16 |
	       (DWORD)t->tm_hour << 11 | (DWORD)t->tm_min << 5 | (DWORD)(t->tm_sec / 2);
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
	if (disk_status(pdrv) & STA_NOINIT)
		return RES_NOTRDY;
	if (!buff && cmd != CTRL_SYNC)
		return RES_PARERR;
	switch (cmd) {
	case CTRL_SYNC: {
		/* (FatFs asks only after it wrote: a drive that is only read never gets the command) */
		int r = g.werr ? g.werr : wb_flush();
		if (r == MSC_OK && g.unsynced) {
			r = msc_sync(&g.dev);
			if (r == MSC_OK)
				g.unsynced = 0;
			else if (!g.werr)
				g.werr = r;
		}
		return r == MSC_OK ? RES_OK : RES_ERROR;
	}
	case GET_SECTOR_COUNT: *(LBA_t *)buff = g.dev.blocks; return RES_OK;
	case GET_SECTOR_SIZE: *(WORD *)buff = (WORD)g.dev.block_size; return RES_OK;
	case GET_BLOCK_SIZE: *(DWORD *)buff = 1; return RES_OK;
	default: return RES_PARERR;
	}
}

/* ---- drive state ---- */

static void unmount(void)
{
	if (g.mounted)
		f_mount(NULL, "", 0);
	g.mounted = 0;
	g.dev.blocks = 0;
	g.wblocks = 0;
	g.unsynced = g.werr = 0;
	cache_clear();
	wb_release();
}

int usbms_start(void)
{
	if (g.started)
		return 0;
	g.wblocks = 0;                /* (no memory yet: mem_take, when a drive is attached) */
	if (usbms_platform_start() != 0) {
		set_status("USB driver could not be installed");
		return -1;
	}
	g.started = 1;
	g.state = USBMS_NONE;
	g.attach_seen = 0;
	set_status(PLUG_IN);
	return 0;
}

void usbms_stop(void)
{
	if (!g.started)
		return;
	unmount();
	g.epoch++;
	usbms_platform_stop();
	mem_give_back();
	g.started = 0;
	g.state = USBMS_NONE;
}

static const char *fs_error(FRESULT fr)
{
	switch (fr) {
	case FR_NO_FILESYSTEM: return "Format the USB drive as exFAT or FAT32 to use it";
	case FR_DISK_ERR: case FR_NOT_READY: return "Can't read the USB drive";
	default: return "Can't open the USB drive's files";
	}
}

int usbms_poll(void)
{
	if (!g.started)
		return USBMS_NONE;
	uint32_t a = usbms_platform_attached();
	if (a == 0) {
		if (g.attach_seen) {
			unmount();
			g.epoch++;
			set_status(g.state == USBMS_READY ? "USB drive removed" : PLUG_IN);
			g.attach_seen = 0;
		}
		mem_give_back();              /* (each poll: the transport's comes free once its detach is done) */
		g.no_memory = 0;
		g.state = USBMS_NONE;
		return g.state;
	}
	if (a == g.attach_seen)
		return g.state;

	unmount();                    /* a newly attached drive */
	g.epoch++;
	g.attach_seen = a;
	g.no_memory = 0;
	if (mem_take() != 0) {
		/* (usbms_retry or a replug tries again) */
		g.dev.blocks = 0;
		g.state = USBMS_ERROR;
		g.no_memory = 1;
		set_status("Not enough memory for the USB drive");
		return g.state;
	}
	int r = msc_init(&g.dev, usbms_platform_transport());
	if (r != MSC_OK) {
		mem_give_back();
		g.dev.blocks = 0;
		g.state = r == MSC_GONE ? USBMS_NONE : USBMS_ERROR;
		set_status(r == MSC_GONE ? PLUG_IN : msc_strerror(r));
		return g.state;
	}
	cache_clear();
	FRESULT fr = f_mount(&g.fs, "", 1);
	if (fr != FR_OK) {
		mem_give_back();
		g.dev.blocks = 0;
		g.state = USBMS_ERROR;
		set_status(fs_error(fr));
		return g.state;
	}
	g.mounted = 1;
	g.state = USBMS_READY;
	uint64_t mb = (uint64_t)g.dev.blocks * g.dev.block_size / 1000000u;
	char size[24];
	if (mb >= 1000)
		snprintf(size, sizeof size, "%u.%u GB", (unsigned)(mb / 1000), (unsigned)(mb % 1000 / 100));
	else
		snprintf(size, sizeof size, "%u MB", (unsigned)mb);
	snprintf(g.status, sizeof g.status, "USB drive: %s %s, %s%s", g.dev.vendor, g.dev.product, size,
	         g.fs.fs_type == FS_EXFAT ? " exFAT" : g.fs.fs_type == FS_FAT32 ? " FAT32" : " FAT");
	return g.state;
}

void usbms_retry(void)
{
	if (g.started && g.state == USBMS_ERROR && g.attach_seen)
		g.attach_seen = 0;        /* usbms_poll() takes the drive as newly attached */
}

int usbms_no_memory(void) { return g.started && g.state == USBMS_ERROR && g.no_memory; }

const char *usbms_status(void)
{
	return g.status[0] ? g.status : PLUG_IN;
}

void usbms_info(usbms_info_t *info)
{
	memset(info, 0, sizeof *info);
	memcpy(info->vendor, g.dev.vendor, sizeof info->vendor);
	memcpy(info->product, g.dev.product, sizeof info->product);
	info->bytes = (uint64_t)g.dev.blocks * g.dev.block_size;
	info->block_size = g.dev.block_size;
	info->commands = g.dev.commands;
	info->resets = g.dev.resets;
	info->cache_hits = g.hits;
	info->cache_misses = g.misses;
	info->filesystem = g.mounted ? g.fs.fs_type : 0;
	info->unbuffered = g.unbuffered;
}

/* ---- files ---- */

static int alive(uint32_t epoch)
{
	return g.state == USBMS_READY && epoch == g.epoch && g.attach_seen &&
	       usbms_platform_attached() == g.attach_seen;
}

usbms_file_t *usbms_open(const char *path)
{
	if (!alive(g.epoch) || !path)
		return NULL;
	usbms_file_t *f = calloc(1, sizeof *f);
	if (!f)
		return NULL;
	if (f_open(&f->fil, path, FA_READ) != FR_OK) {
		free(f);
		return NULL;
	}
	f->epoch = g.epoch;
	/* Fast seek: a map of the file's cluster runs, so seeking in a big CHD
	 * never walks the FAT. This walk also rejects cyclic chains. Refuse
	 * an open if its map cannot be allocated, rather than bypassing that
	 * validation under memory pressure. */
	DWORD n = 64;
	for (int tries = 0; tries < 2; tries++) {
		DWORD *map = malloc(n * sizeof *map);
		if (!map) {
			f_close(&f->fil);
			free(f);
			return NULL;
		}
		map[0] = n;
		f->fil.cltbl = map;
		FRESULT fr = f_lseek(&f->fil, CREATE_LINKMAP);
		if (fr == FR_OK) {
			f->clmt = map;
			f->bytes = sizeof *f + n * sizeof *map;
			break;
		}
		f->fil.cltbl = NULL;
		DWORD need = map[0];
		free(map);
		if (fr != FR_NOT_ENOUGH_CORE || need <= n || need > 1u << 20)
		{
			/* A malformed chain is a failed open, not a handle whose
			 * later reads may follow that same bad chain. */
			f_close(&f->fil);
			free(f);
			return NULL;
		}
		n = need;
	}
	if (!f->clmt) {
		/* (both tries short: the chain grew between them; no map, no handle, as the comment says) */
		f_close(&f->fil);
		free(f);
		return NULL;
	}
	g.handle_bytes += f->bytes;
	return f;
}

long usbms_read(usbms_file_t *f, void *buf, unsigned long len)
{
	if (!f || !alive(f->epoch) || (!buf && len) || len > 0x7FFFFFFFul)
		return -1;
	UINT got = 0;
	if (f_read(&f->fil, buf, (UINT)len, &got) != FR_OK || !alive(f->epoch))
		return -1;
	return (long)got;
}

int usbms_seek(usbms_file_t *f, uint64_t pos)
{
	if (!f || !alive(f->epoch))
		return -1;
	if (pos > f_size(&f->fil))
		pos = f_size(&f->fil);
	return f_lseek(&f->fil, (FSIZE_t)pos) == FR_OK ? 0 : -1;
}

uint64_t usbms_tell(usbms_file_t *f) { return f ? (uint64_t)f_tell(&f->fil) : 0; }
uint64_t usbms_size(usbms_file_t *f) { return f ? (uint64_t)f_size(&f->fil) : 0; }

void usbms_close(usbms_file_t *f)
{
	if (!f)
		return;
	if (alive(f->epoch))
		f_close(&f->fil);
	g.handle_bytes -= f->bytes;
	free(f->clmt);
	free(f);
}

/* ---- writing ---- */

static int attached(void)
{
	return g.attach_seen && usbms_platform_attached() == g.attach_seen;
}

/* After a write the drive failed, FatFs's picture of the drive (its FAT
 * window, the cached blocks, the blocks that waited) is not the drive's:
 * all of it is dropped and the file system read from the drive again. */
static void remount(void)
{
	if (g.mounted)
		f_mount(NULL, "", 0);
	g.mounted = 0;
	g.wblocks = 0;
	g.unsynced = g.werr = 0;
	cache_clear();
	g.epoch++;
	if (!attached() || !g.dev.blocks)
		return;                   /* usbms_poll() finds it gone */
	FRESULT fr = f_mount(&g.fs, "", 1);
	if (fr == FR_OK)
		g.mounted = 1;
	else {
		mem_give_back();
		g.dev.blocks = 0;
		g.state = USBMS_ERROR;
		set_status(fs_error(fr));
	}
}

/* A writing call begins: 0, or why it can't. */
static int write_begin(void)
{
	if (!alive(g.epoch))
		return g.last_error = USBMS_E_GONE;
	g.werr = 0;
	int p = msc_write_protected(&g.dev);
	if (p < 0 || !attached())
		return g.last_error = USBMS_E_GONE;
	if (p)
		return g.last_error = USBMS_E_PROTECTED;
	return 0;
}

/* A writing call ends with FatFs's result: what to tell the caller. where:
 * 'c' creating or writing (FatFs's "denied" is a full folder), 'r' removing
 * or renaming (a read-only file, a folder with files in it). */
static int write_end(FRESULT fr, int full, int where)
{
	int e;
	/* Nothing may wait once the call returns, whatever FatFs said: a call
	 * that failed halfway (f_mkdir finding no room for the folder's entry
	 * after it took and cleared its cluster) left without its sync, a FAT or
	 * folder sector maybe still in FatFs's window, blocks here, the drive's
	 * cache unsynced. f_flushvol writes them out (nothing when nothing waits);
	 * a failure there sets werr: remounted below, the blocks dropped. */
	if (!g.werr && g.mounted && attached() && f_flushvol("") != FR_OK && fr == FR_OK)
		fr = FR_DISK_ERR;
	if (g.werr == MSC_PROTECTED || fr == FR_WRITE_PROTECTED || (attached() && g.dev.write_protected))
		e = USBMS_E_PROTECTED;
	else if (!attached())
		e = USBMS_E_GONE;
	else if (g.werr)
		e = USBMS_E_IO;
	else
		switch (fr) {
		case FR_OK: e = full ? USBMS_E_FULL : USBMS_OK; break;
		case FR_NO_FILE: e = USBMS_E_NOENT; break;
		case FR_NO_PATH: case FR_INVALID_NAME: e = USBMS_E_NAME; break;
		case FR_EXIST: e = USBMS_E_EXIST; break;
		case FR_DENIED: e = where == 'c' ? USBMS_E_FULL : USBMS_E_PROTECTED; break;
		case FR_NOT_ENOUGH_CORE: e = USBMS_E_MEMORY; break;
		default: e = USBMS_E_IO; break;
		}
	if (g.werr || fr == FR_DISK_ERR || fr == FR_INT_ERR || fr == FR_NOT_READY || fr == FR_INVALID_OBJECT ||
	    fr == FR_WRITE_PROTECTED)
		remount();
	/* (synced, or dropped by the remount: nothing waits in the write buffer; kept for the burst) */
	g.wbuf_used = time(NULL);
	return g.last_error = e;
}

int usbms_error(void) { return g.last_error; }

const char *usbms_strerror(int error)
{
	switch (error) {
	case USBMS_OK: return "ok";
	case USBMS_E_GONE: return "USB drive not in";
	case USBMS_E_PROTECTED: return "USB drive is write-protected";
	case USBMS_E_FULL: return "USB drive is full";
	case USBMS_E_NAME: return "USB drive can't hold that name";
	case USBMS_E_NOENT: return "no such file on the USB drive";
	case USBMS_E_EXIST: return "that name is taken on the USB drive";
	case USBMS_E_MEMORY: return "not enough memory";
	default: return "USB drive write error";
	}
}

int usbms_writable(void)
{
	return alive(g.epoch) && msc_write_protected(&g.dev) == 0 && attached();
}

/* 1 when the two names start on one cluster chain (a rename cut short
 * between the new name's entry and the old one's removal); 0 when they do
 * not, or one of them is not there; -1 when that is not known (no memory
 * for the two handles, a read that failed: *why). f_unlink on either name
 * of one chain frees the clusters under the other, so -1 must stop the
 * caller from removing anything (2026-11-18: it was taken for "two files"). */
static int same_file(const char *a, const char *b, FRESULT *why)
{
	FIL *fa = malloc(sizeof *fa), *fb = malloc(sizeof *fb);
	FRESULT fr = FR_NOT_ENOUGH_CORE;
	int same = -1;
	if (fa && fb) {
		fr = f_open(fa, a, FA_READ);
		if (fr == FR_OK) {
			fr = f_open(fb, b, FA_READ);
			if (fr == FR_OK) {
				same = fa->obj.sclust != 0 && fa->obj.sclust == fb->obj.sclust;
				f_close(fb);
			}
			f_close(fa);
		}
		if (fr == FR_NO_FILE)
			same = 0;
	}
	free(fa);
	free(fb);
	if (same < 0)
		*why = fr;
	return same;
}

/* <path> and <path>.tmp as a usbms_put that was cut short left them, made
 * one file again. A .tmp gets its size when it is closed, whole and synced
 * (FatFs writes a file's entry then): so one with a size is the whole new
 * file, and one without is a write that did not finish.
 *  - no .tmp: nothing was cut;
 *  - an empty .tmp: removed (the old file, if any, is as it was);
 *  - a .tmp with a size and no file of the name: it takes the name (the cut
 *    came between the old file's removal and the rename);
 *  - both, and they are one cluster chain (the rename wrote the new name and
 *    did not get to remove the old one): the .tmp's name alone goes
 *    (f_forget: f_unlink would free the chain under the other);
 *  - both, two files: the name's is the old one (or, on exFAT, the empty
 *    entry a rename starts with): removed, and the .tmp takes the name.
 * Whether two names share a chain is asked before either is removed (an
 * empty .tmp too); when that can't be told nothing is removed: the error is
 * returned and the next call tries again. (One chain under two sizes is no
 * cut usbms_put leaves; the .tmp's, written at its close, is taken: the
 * name's entry goes with f_forget, its clusters stay the .tmp's.) */
static FRESULT settle(const char *path, const char *tmp)
{
	FILINFO ft, fp;
	FRESULT fr = f_stat(tmp, &ft), why = FR_OK;
	int same;
	if (fr == FR_NO_FILE || fr == FR_NO_PATH)
		return FR_OK;
	if (fr != FR_OK || (ft.fattrib & AM_DIR))
		return fr;
	fr = f_stat(path, &fp);
	if (fr == FR_OK && (fp.fattrib & AM_DIR))
		return FR_OK;                  /* (a folder of that name: the caller's put is refused) */
	if (fr != FR_OK && fr != FR_NO_FILE)
		return fr;
	same = fr == FR_OK ? same_file(path, tmp, &why) : 0;
	if (same < 0)
		return why;
	if (ft.fsize == 0)
		return same ? f_forget(tmp) : f_unlink(tmp);
	if (fr == FR_OK) {
		if (same && fp.fsize == ft.fsize)
			return f_forget(tmp);
		fr = same ? f_forget(path) : f_unlink(path);
		if (fr != FR_OK)
			return fr;
	}
	return f_rename(tmp, path);
}

int usbms_settle(const char *path)
{
	char tmp[300];
	if (write_begin())
		return g.last_error;
	if (!path || snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp)
		return g.last_error = USBMS_E_NAME;
	return write_end(settle(path, tmp), 0, 'r');
}

int usbms_discard(const char *path)
{
	char tmp[300];
	FILINFO ft;
	FRESULT fr;
	if (write_begin())
		return g.last_error;
	if (!path || snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp)
		return g.last_error = USBMS_E_NAME;
	fr = f_stat(tmp, &ft);
	if (fr == FR_NO_FILE || fr == FR_NO_PATH)
		fr = FR_OK;
	else if (fr == FR_OK && !(ft.fattrib & AM_DIR)) {
		/* (its name alone when the file of the name has its clusters; nothing when that can't be told) */
		int same = same_file(path, tmp, &fr);
		if (same >= 0)
			fr = same ? f_forget(tmp) : f_unlink(tmp);
	}
	return write_end(fr, 0, 'r');
}

int usbms_put(const char *path, const void *data, unsigned long len)
{
	char tmp[300];
	FILINFO fi;
	FRESULT fr;
	UINT put = 0;
	int full = 0, where = 'c';
	if (write_begin())
		return g.last_error;
	if (!path || (!data && len) || len > 0x7ffffffful ||
	    snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp)
		return g.last_error = USBMS_E_NAME;
	if (f_stat(path, &fi) == FR_OK && (fi.fattrib & AM_DIR))
		return g.last_error = USBMS_E_EXIST;   /* (never a folder removed for a file) */
	/* what an earlier put that was cut short left of this file, first: a .tmp
	 * that shares its clusters with the file must not be written over */
	FIL *fil = malloc(sizeof *fil);       /* (before anything is written: no memory changes nothing) */
	if (!fil)
		return write_end(FR_NOT_ENOUGH_CORE, 0, 'c');
	fr = settle(path, tmp);
	if (fr != FR_OK) {
		free(fil);
		return write_end(fr, 0, 'r');
	}
	fr = f_open(fil, tmp, FA_WRITE | FA_CREATE_ALWAYS);
	if (fr == FR_OK) {
		fr = f_write(fil, data, (UINT)len, &put);
		if (fr == FR_OK && put != len)
			full = 1;
		FRESULT closed = f_close(fil);   /* (its sync: the data and its folder entry are on the drive) */
		if (fr == FR_OK)
			fr = closed;
		if (fr == FR_OK && !full) {
			where = 'r';
			fr = f_unlink(path);
			if (fr == FR_NO_FILE)
				fr = FR_OK;
			if (fr == FR_OK)
				fr = f_rename(tmp, path);
			else if (!g.werr && attached())
				f_unlink(tmp);           /* the old file stays (read-only): no .tmp beside it */
		} else if (!g.werr && attached() && (full || fr != FR_DISK_ERR))
			f_unlink(tmp);               /* the part that fitted */
	}
	free(fil);
	return write_end(fr, full, where);
}

usbms_file_t *usbms_create(const char *path)
{
	if (write_begin())
		return NULL;
	if (!path) {
		g.last_error = USBMS_E_NAME;
		return NULL;
	}
	usbms_file_t *f = calloc(1, sizeof *f);
	if (!f) {
		g.last_error = USBMS_E_MEMORY;
		return NULL;
	}
	FRESULT fr = f_open(&f->fil, path, FA_WRITE | FA_CREATE_ALWAYS);
	if (fr != FR_OK) {
		free(f);
		write_end(fr, 0, 'c');
		return NULL;
	}
	f->epoch = g.epoch;
	f->writing = 1;
	f->bytes = sizeof *f;
	g.handle_bytes += f->bytes;
	g.last_error = USBMS_OK;
	return f;
}

long usbms_write(usbms_file_t *f, const void *buf, unsigned long len)
{
	if (!f || !f->writing || (!buf && len) || len > 0x7ffffffful)
		return g.last_error = USBMS_E_IO;
	if (!alive(f->epoch))
		return g.last_error = attached() ? USBMS_E_IO : USBMS_E_GONE;
	if (f->failed)
		return g.last_error = f->failed;
	UINT put = 0;
	FRESULT fr = f_write(&f->fil, buf, (UINT)len, &put);
	if (fr == FR_OK && put == len)
		return (long)len;
	uint32_t was = g.epoch;
	f->failed = write_end(fr, fr == FR_OK, 'c');
	if (g.epoch != was)
		f->writing = 0;                  /* (remounted: the handle is dead) */
	return f->failed;
}

int usbms_commit(usbms_file_t *f)
{
	if (!f)
		return g.last_error = USBMS_E_IO;
	int e = f->failed;
	if (!f->writing && !e)
		e = USBMS_E_IO;
	if (alive(f->epoch)) {
		FRESULT fr = f_close(&f->fil);
		if (!e)
			e = write_end(fr, 0, 'c');
	} else if (!e)
		e = attached() ? USBMS_E_IO : USBMS_E_GONE;
	g.handle_bytes -= f->bytes;
	free(f->clmt);
	free(f);
	return g.last_error = e;
}

int usbms_remove(const char *path)
{
	char tmp[300];
	FRESULT fr = FR_OK;
	size_t n = path ? strlen(path) : 0;
	if (write_begin())
		return g.last_error;
	if (!path)
		return g.last_error = USBMS_E_NAME;
	/* (a file a put was cut short on: made one first, so that its .tmp, which
	 * may share its clusters, does not outlive it; not for a .tmp itself) */
	if (!(n > 4 && !strcmp(path + n - 4, ".tmp")) && snprintf(tmp, sizeof tmp, "%s.tmp", path) < (int)sizeof tmp)
		fr = settle(path, tmp);
	if (fr == FR_OK)
		fr = f_unlink(path);
	return write_end(fr, 0, 'r');
}

int usbms_rename(const char *from, const char *to)
{
	if (write_begin())
		return g.last_error;
	if (!from || !to)
		return g.last_error = USBMS_E_NAME;
	return write_end(f_rename(from, to), 0, 'r');
}

int usbms_mkdir(const char *path)
{
	char part[300];
	FILINFO fi;
	FRESULT fr = FR_OK;
	if (write_begin())
		return g.last_error;
	size_t n = path ? strlen(path) : 0;
	if (!n || n >= sizeof part)
		return g.last_error = USBMS_E_NAME;
	for (size_t i = 1; i <= n && (fr == FR_OK || fr == FR_EXIST); i++) {
		if (path[i] != '/' && path[i] != '\0')
			continue;
		if (path[i - 1] == '/')
			continue;                    /* ("/", "a//b", a slash at the end) */
		memcpy(part, path, i);
		part[i] = '\0';
		fr = f_mkdir(part);
	}
	if (fr == FR_EXIST)                  /* there already: fine when it is a folder */
		fr = f_stat(path, &fi) == FR_OK && !(fi.fattrib & AM_DIR) ? FR_EXIST : FR_OK;
	return write_end(fr, 0, 'c');
}

/* FAT's date and time as seconds since 1970, read as the clock that wrote
 * them (get_fattime: no time zone). */
static uint32_t fat_seconds(WORD fdate, WORD ftime)
{
	int y = 1980 + (fdate >> 9), m = (fdate >> 5) & 15, d = fdate & 31;
	if (!fdate || m < 1 || m > 12 || d < 1)
		return 0;
	y -= m <= 2;
	long era = y / 400, yoe = y - era * 400;
	long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	long days = era * 146097L + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468L;
	return (uint32_t)(days * 86400L + (ftime >> 11) * 3600L + ((ftime >> 5) & 63) * 60L + (ftime & 31) * 2L);
}

int usbms_stat(const char *path, usbms_entry_t *e)
{
	FILINFO fi;
	if (!alive(g.epoch) || !path || !e)
		return USBMS_E_GONE;
	FRESULT fr = f_stat(path, &fi);
	if (fr != FR_OK)
		return alive(g.epoch) && fr != FR_DISK_ERR && fr != FR_NOT_READY ? USBMS_E_NOENT : USBMS_E_GONE;
	snprintf(e->name, sizeof e->name, "%s", fi.fname);
	e->size = fi.fsize;
	e->is_dir = (fi.fattrib & AM_DIR) != 0;
	e->mtime = fat_seconds(fi.fdate, fi.ftime);
	return USBMS_OK;
}

/* ---- folders ---- */

usbms_dir_t *usbms_opendir(const char *path)
{
	if (!alive(g.epoch) || !path)
		return NULL;
	usbms_dir_t *d = calloc(1, sizeof *d);
	if (!d)
		return NULL;
	if (f_opendir(&d->dir, path) != FR_OK) {
		free(d);
		return NULL;
	}
	d->epoch = g.epoch;
	g.handle_bytes += sizeof *d;
	return d;
}

int usbms_readdir(usbms_dir_t *d, usbms_entry_t *e)
{
	if (!d || !e || !alive(d->epoch))
		return -1;
	FILINFO fi;
	if (f_readdir(&d->dir, &fi) != FR_OK)
		return -1;
	if (!fi.fname[0])
		return 0;
	snprintf(e->name, sizeof e->name, "%s", fi.fname);
	e->size = fi.fsize;
	e->is_dir = (fi.fattrib & AM_DIR) != 0;
	e->mtime = fat_seconds(fi.fdate, fi.ftime);
	return 1;
}

void usbms_closedir(usbms_dir_t *d)
{
	if (!d)
		return;
	if (alive(d->epoch))
		f_closedir(&d->dir);
	g.handle_bytes -= sizeof *d;
	free(d);
}
