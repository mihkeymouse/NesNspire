/* PC tests for nspire-usbms: the real msc.c + usbms.c + FatFs, over the fake
 * drive (fake_drive.c), on images made by tests/make_images.sh with the
 * system's own mkfs/mtools/kernel, compared with the files they were made
 * from.  usage: usbms_test FILES_DIR IMAGE BLOCK_SIZE [IMAGE BLOCK_SIZE ...] */
#include "../usbms.h"
#include "fake_drive.h"
#include "../fatfs/ff.h"
#include "../fatfs/diskio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const char *files_dir;

/* (tests/run.sh links this with -Wl,--wrap=malloc) While set, a FatFs file handle's malloc fails:
 * usbms.c's same_file can't tell then whether a name and its .tmp share their clusters. */
static int fail_fil_malloc, fil_mallocs_failed;
/* While > 0: the fail_big_at-th 64 KB malloc from now fails (a read cache window, the transport's memory). */
static int fail_big_at, fail_big_all;
/* (linked with -Wl,--wrap=time) seconds added to the clock: usbms_tick's idle time */
static long time_shift;
time_t __real_time(time_t *t);
time_t __wrap_time(time_t *t)
{
	time_t now = __real_time(NULL) + time_shift;
	if (t)
		*t = now;
	return now;
}
void *__real_malloc(size_t n);
void *__wrap_malloc(size_t n)
{
	if (fail_fil_malloc && n == sizeof(FIL)) {
		fil_mallocs_failed++;
		return NULL;
	}
	if (fail_big_at > 0 && n == 65536 && --fail_big_at == 0)
		return NULL;
	if (fail_big_all && n == 65536)
		return NULL;
	return __real_malloc(n);
}

static unsigned char *host_file(const char *rel, long *len)
{
	char path[1024];
	snprintf(path, sizeof path, "%s%s", files_dir, rel);
	FILE *fp = fopen(path, "rb");
	if (!fp) { printf("  missing host file %s\n", path); exit(2); }
	fseek(fp, 0, SEEK_END);
	*len = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	unsigned char *b = malloc(*len ? *len : 1);
	if (fread(b, 1, *len, fp) != (size_t)*len) exit(2);
	fclose(fp);
	return b;
}

static uint32_t lcg(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return *s; }

static void ready(const char *image)
{
	CHECK(fake_plug(image) == 0);
	CHECK(usbms_poll() == USBMS_READY);
}

/* the whole file, read in pieces of `chunk`, then random 2352-byte reads */
static void compare_file(const char *rel, unsigned chunk, int random_reads)
{
	long len;
	unsigned char *want = host_file(rel, &len);
	usbms_file_t *f = usbms_open(rel);
	CHECK(f != NULL);
	if (!f) { free(want); return; }
	CHECK(usbms_size(f) == (uint64_t)len);
	unsigned char *buf = malloc(chunk > 4096 ? chunk : 4096);
	long pos = 0, bad = 0;
	while (pos < len) {
		long n = usbms_read(f, buf, chunk);
		if (n <= 0) { bad++; break; }
		if (memcmp(buf, want + pos, n)) bad++;
		pos += n;
	}
	CHECK(bad == 0 && pos == len);
	CHECK(usbms_read(f, buf, chunk) == 0);       /* at the end */
	uint32_t s = 12345;
	bad = 0;
	for (int i = 0; i < random_reads && len > 2352; i++) {
		long at = lcg(&s) % (len - 2352);
		if (usbms_seek(f, at) || usbms_tell(f) != (uint64_t)at) { bad++; continue; }
		if (usbms_read(f, buf, 2352) != 2352 || memcmp(buf, want + at, 2352)) bad++;
	}
	CHECK(bad == 0);
	usbms_close(f);
	free(buf);
	free(want);
}

static int count_dir(const char *path, const char *want_name, int *found)
{
	usbms_dir_t *d = usbms_opendir(path);
	if (!d) return -1;
	usbms_entry_t e;
	int n = 0, r;
	while ((r = usbms_readdir(d, &e)) == 1) {
		n++;
		if (want_name && !strcmp(e.name, want_name)) *found = 1;
	}
	usbms_closedir(d);
	return r < 0 ? -1 : n;
}

static const char *BIG = "/GAMES/Final Fantasy VII (USA) (Disc 1).chd";

static void test_image(const char *image, uint32_t bs)
{
	printf("image %s, %u-byte blocks\n", image, bs);
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;

	/* plugged in before the driver: not offered, the user is told to replug */
	CHECK(fake_plug(image) == 0);
	CHECK(usbms_start() == 0);
	CHECK(usbms_poll() == USBMS_NONE);
	CHECK(strstr(usbms_status(), "unplug") != NULL);
	ready(image);
	CHECK(strstr(usbms_status(), "USB drive: FakeCo Pretend Drive") != NULL);
	printf("  %s\n", usbms_status());

	int found = 0;
	CHECK(count_dir("/", "GAMES", &found) >= 3 && found);
	CHECK(count_dir("/MANY", NULL, NULL) == 300);
	found = 0;
	CHECK(count_dir("/GAMES", "Crème brûlée.exe", &found) >= 2 && found);
	CHECK(usbms_opendir("/nope") == NULL);
	CHECK(usbms_open("/GAMES/missing.chd") == NULL);

	uint32_t c0 = fake_commands();
	compare_file(BIG, 64 * 1024, 0);
	long len;
	free(host_file(BIG, &len));
	uint32_t seq = fake_commands() - c0;
	printf("  sequential 64 KB reads: %.1f commands per MB\n", seq / (len / 1048576.0));
	CHECK(seq / (len / 1048576.0) < 20);         /* one READ(10) per 64 KB, no FAT walking */

	c0 = fake_commands();
	compare_file(BIG, 2352, 1000);               /* the CD-sector pattern */
	printf("  2352-byte reads + 1000 random: %u commands\n", fake_commands() - c0);
	compare_file(BIG, 777, 0);                   /* odd sizes across block edges */
	compare_file("/FRAG.bin", 100000, 300);      /* a fragmented file */
	compare_file("/GAMES/Crème brûlée.exe", 1000, 50);
	compare_file("/deep/a/b/c/d/e/file.txt", 10, 0);

	/* No main-loop poll is needed to invalidate cached files/directories. */
	usbms_file_t *cached = usbms_open("/deep/a/b/c/d/e/file.txt");
	usbms_dir_t *cached_dir = usbms_opendir("/");
	unsigned char sector[4096];
	usbms_entry_t ent;
	CHECK(cached && cached_dir && usbms_read(cached, sector, 1) == 1);
	CHECK(usbms_seek(cached, 0) == 0);
	CHECK(disk_read(0, sector, 0, 1) == RES_OK);
	CHECK(disk_read(0, sector, 0, 0) == RES_PARERR);
	CHECK(disk_read(0, NULL, 0, 1) == RES_PARERR);
	CHECK(disk_read(0, sector, UINT32_MAX, 2) == RES_PARERR);
	fake_unplug();
	CHECK(usbms_read(cached, sector, 1) < 0);
	CHECK(usbms_readdir(cached_dir, &ent) < 0);
	CHECK(usbms_open(BIG) == NULL);
	CHECK(usbms_opendir("/") == NULL);
	CHECK(disk_read(0, sector, 0, 1) == RES_NOTRDY);
	CHECK(fake_plug(image) == 0);
	CHECK(usbms_read(cached, sector, 1) < 0); /* even before remount */
	CHECK(usbms_poll() == USBMS_READY);
	CHECK(usbms_read(cached, sector, 1) < 0);
	usbms_close(cached);
	usbms_closedir(cached_dir);

	/* pulled out in the middle of a read, then plugged back in */
	usbms_file_t *f = usbms_open(BIG);
	unsigned char buf[4096];
	CHECK(f && usbms_read(f, buf, sizeof buf) == sizeof buf);
	fake.gone_after = fake_commands() + 2;
	long r = 0;
	for (int i = 0; i < 64 && r >= 0; i++)
		r = usbms_read(f, buf, sizeof buf);
	CHECK(r < 0);
	CHECK(usbms_poll() == USBMS_NONE);
	CHECK(strcmp(usbms_status(), "USB drive removed") == 0);
	fake.gone_after = 0;
	ready(image);
	CHECK(usbms_read(f, buf, sizeof buf) < 0);    /* old handles stay dead */
	usbms_close(f);
	compare_file("/deep/a/b/c/d/e/file.txt", 3, 0);

	/* stop and start again (a second program run) */
	usbms_stop();
	CHECK(usbms_poll() == USBMS_NONE);
	CHECK(usbms_start() == 0);
	CHECK(usbms_poll() == USBMS_NONE);           /* still attached to the old run */
	ready(image);
	compare_file("/GAMES/Crème brûlée.exe", 333, 10);
	usbms_stop();
	fake_unplug();
}

static void test_faults(const char *image, uint32_t bs)
{
	printf("faults on %s\n", image);
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;
	fake.unit_attention = 1;
	fake.not_ready = 5;
	fake.stall_max_lun = 1;
	fake.medium_error_every = 7;
	fake.phase_error_on = 12;
	fake.bad_tag_on = 15;
	CHECK(usbms_start() == 0);
	ready(image);
	CHECK(fake.slept_ms > 0 && fake.slept_ms < 5000);
	compare_file(BIG, 64 * 1024, 200);
	compare_file("/FRAG.bin", 2352, 100);
	usbms_info_t info;
	usbms_info(&info);
	CHECK(info.resets >= 2);
	printf("  recovered: %u resets, %u commands, cache %u hits / %u misses\n",
	       info.resets, info.commands, info.cache_hits, info.cache_misses);
	usbms_stop();

	printf("card reader, card in slot 2\n");
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;
	fake.no_media_lun0 = 1;
	CHECK(usbms_start() == 0);
	ready(image);
	compare_file("/deep/a/b/c/d/e/file.txt", 7, 0);
	usbms_stop();

	printf("not a disk / too big / not FAT\n");
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;
	fake.device_type = 5;                        /* a CD drive */
	CHECK(usbms_start() == 0);
	CHECK(fake_plug(image) == 0);
	CHECK(usbms_poll() == USBMS_ERROR);
	CHECK(strcmp(usbms_status(), "not a supported USB drive") == 0);
	fake.device_type = 0;
	fake.report_huge = 1;
	CHECK(fake_plug(image) == 0);
	CHECK(usbms_poll() == USBMS_ERROR);
	fake.report_huge = 0;
	/* The error stays without a new plug (no commands sent again)... */
	{
		uint32_t n = fake_commands();
		CHECK(usbms_poll() == USBMS_ERROR);
		CHECK(fake_commands() == n);
		/* ...until a retry is asked for: the same plug, the drive opened
		 * again, and now it reads (as a card put into its reader later). */
		usbms_retry();
		CHECK(usbms_poll() == USBMS_READY);
		CHECK(fake_commands() > n);
		compare_file("/deep/a/b/c/d/e/file.txt", 7, 0);
		/* A retry of a drive that works, or of none, changes nothing. */
		n = fake_commands();
		usbms_retry();
		CHECK(usbms_poll() == USBMS_READY);
		CHECK(fake_commands() == n);
		fake_unplug();
		CHECK(usbms_poll() == USBMS_NONE);
		usbms_retry();
		CHECK(usbms_poll() == USBMS_NONE);
	}
	usbms_stop();
	fake_unplug();
}

/* ---- writing (2026-11-17) ---- */

static unsigned char *pattern(unsigned long n, uint32_t seed)
{
	unsigned char *b = malloc(n ? n : 1);
	for (unsigned long i = 0; i < n; i++)
		b[i] = (unsigned char)(lcg(&seed) >> 24);
	return b;
}

/* 1 when the drive's file is exactly these bytes, 0 when it is something
 * else, -1 when there is no such file */
static int on_drive(const char *path, const unsigned char *want, unsigned long len)
{
	usbms_file_t *f = usbms_open(path);
	if (!f)
		return -1;
	int same = usbms_size(f) == len;
	unsigned char *buf = malloc(65536);
	unsigned long pos = 0;
	while (same && pos < len) {
		long n = usbms_read(f, buf, 65536);
		if (n <= 0 || (unsigned long)n > len - pos || memcmp(buf, want + pos, n))
			same = 0;
		else
			pos += n;
	}
	free(buf);
	usbms_close(f);
	return same;
}

static int has_name(const char *dir, const char *part)
{
	usbms_dir_t *d = usbms_opendir(dir);
	usbms_entry_t e;
	int found = 0;
	while (d && usbms_readdir(d, &e) == 1)
		if (strstr(e.name, part))
			found = 1;
	usbms_closedir(d);
	return found;
}

/* A copy of the image the write tests may change: build/w/<its name>, kept
 * for tests/run.sh's fsck. */
static void scratch_copy(const char *image, char *out, size_t size)
{
	const char *slash = strrchr(image, '/');
	char cmd[1200];
	snprintf(out, size, "%.*sw/%s", slash ? (int)(slash - image + 1) : 0, image, slash ? slash + 1 : image);
	snprintf(cmd, sizeof cmd, "mkdir -p '%.*sw' && cp --sparse=always '%s' '%s'",
	         slash ? (int)(slash - image + 1) : 0, image, image, out);
	if (system(cmd) != 0) { printf("  could not copy %s\n", image); exit(2); }
}

static const char *SAVE = "/gpsp/saves/Pok\xc3\xa9mon - Emerald Version (USA, Europe).gba.sav";
static const char *STATE = "/gpsp/states/Pok\xc3\xa9mon - Emerald Version (USA, Europe).gba12.svs";

static void test_write(uint32_t bs, const char *work)
{
	printf("writing on %s\n", work);
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;
	fake_scratch(0);
	CHECK(usbms_start() == 0);
	ready(work);
	usbms_file_t *there = usbms_open("/FRAG.bin");
	int populated = there != NULL;
	usbms_close(there);
	CHECK(usbms_writable());
	CHECK(fake.mode_senses == 1);                 /* asked once, and only now */

	/* folders: made with the ones above them, fine when there already */
	CHECK(usbms_mkdir("/gpsp/saves") == USBMS_OK);
	CHECK(usbms_mkdir("/gpsp/states") == USBMS_OK);
	CHECK(usbms_mkdir("/gpsp/saves") == USBMS_OK && usbms_mkdir("/gpsp/") == USBMS_OK);
	usbms_entry_t e;
	CHECK(usbms_stat("/gpsp/states", &e) == USBMS_OK && e.is_dir);
	CHECK(usbms_stat("/gpsp/nope", &e) == USBMS_E_NOENT);

	/* files written whole read back the same: 4 bytes, a 128 KB save, a state of an odd size */
	unsigned char *id = pattern(4, 1), *sav = pattern(131072, 2), *state = pattern(431007, 3);
	uint32_t c0 = fake_commands(), w0 = fake.writes;
	CHECK(usbms_put("/gpsp/saves/game.id", id, 4) == USBMS_OK && usbms_error() == USBMS_OK);
	CHECK(usbms_put(SAVE, sav, 131072) == USBMS_OK);
	uint32_t c1 = fake_commands(), w1 = fake.writes;
	CHECK(usbms_put(STATE, state, 431007) == USBMS_OK);
	printf("  a 431 KB file: %u commands, %u of them WRITE(10); the 128 KB one and a 4-byte one: %u, %u\n",
	       fake_commands() - c1, fake.writes - w1, c1 - c0, w1 - w0);
	/* blocks that follow each other go out together: 7 commands for the data at 64 KB each, and the
	 * FAT's (the FAT32 test image has one sector a cluster, a FAT sector every 64 KB of file: real
	 * drives have 8 or more) */
	CHECK(fake.writes - w1 < 80);
	CHECK(fake.syncs >= 3 && fake.patience_ms == 0);
	CHECK(on_drive("/gpsp/saves/game.id", id, 4) == 1);
	CHECK(on_drive(SAVE, sav, 131072) == 1);
	CHECK(on_drive(STATE, state, 431007) == 1);
	CHECK(usbms_stat(SAVE, &e) == USBMS_OK && !e.is_dir && e.size == 131072);
	long now = (long)time(NULL);
	CHECK((long)e.mtime >= now - 5 && (long)e.mtime <= now + 5);   /* stamped with the clock */
	CHECK(!has_name("/gpsp/saves", ".tmp") && !has_name("/gpsp/states", ".tmp"));

	/* replaced by a smaller one, then a bigger one */
	unsigned char *small = pattern(513, 4), *big = pattern(700001, 5);
	CHECK(usbms_put(STATE, small, 513) == USBMS_OK && on_drive(STATE, small, 513) == 1);
	CHECK(usbms_put(STATE, big, 700001) == USBMS_OK && on_drive(STATE, big, 700001) == 1);
	CHECK(usbms_put(STATE, state, 431007) == USBMS_OK && on_drive(STATE, state, 431007) == 1);
	CHECK(usbms_put("/gpsp/states/empty.svs", NULL, 0) == USBMS_OK && on_drive("/gpsp/states/empty.svs", id, 0) == 1);
	CHECK(!has_name("/gpsp/states", ".tmp"));
	/* never a folder removed for a file; a folder that is missing is said */
	CHECK(usbms_put("/gpsp/saves", id, 4) == USBMS_E_EXIST);
	CHECK(usbms_put("/gpsp/none/x.sav", id, 4) == USBMS_E_NAME && usbms_error() == USBMS_E_NAME);
	CHECK(usbms_mkdir(SAVE) == USBMS_E_EXIST);

	/* in pieces */
	usbms_file_t *f = usbms_create("/gpsp/saves/pieces.bin");
	CHECK(f != NULL);
	long bad = 0;
	for (unsigned long at = 0, n; f && at < 700001; at += n) {
		n = 700001 - at < 7777 ? 700001 - at : 7777;
		if (usbms_write(f, big + at, n) != (long)n) bad++;
	}
	CHECK(bad == 0 && usbms_commit(f) == USBMS_OK);
	CHECK(on_drive("/gpsp/saves/pieces.bin", big, 700001) == 1);
	CHECK(usbms_write(NULL, big, 1) < 0 && usbms_commit(NULL) < 0);

	/* renamed, removed */
	CHECK(usbms_rename("/gpsp/saves/pieces.bin", SAVE) == USBMS_E_EXIST);
	CHECK(usbms_rename("/gpsp/saves/pieces.bin", "/gpsp/states/moved.bin") == USBMS_OK);
	CHECK(on_drive("/gpsp/states/moved.bin", big, 700001) == 1 && on_drive("/gpsp/saves/pieces.bin", big, 0) == -1);
	CHECK(usbms_remove("/gpsp/states/moved.bin") == USBMS_OK);
	CHECK(usbms_remove("/gpsp/states/moved.bin") == USBMS_E_NOENT);
	CHECK(usbms_rename("/gpsp/states/moved.bin", "/gpsp/states/x") == USBMS_E_NOENT);
	CHECK(usbms_remove("/gpsp/states") == USBMS_E_PROTECTED);   /* a folder with files in it */

	/* the disk interface's own checks */
	unsigned char sector[4096] = { 0 };
	CHECK(disk_write(0, sector, UINT32_MAX, 2) == RES_PARERR);
	CHECK(disk_write(0, NULL, 0, 1) == RES_PARERR && disk_write(0, sector, 0, 0) == RES_PARERR);

	/* what was there before is as it was */
	if (populated) {
		compare_file("/FRAG.bin", 100000, 50);
		compare_file("/GAMES/Cr\xc3\xa8me br\xc3\xbbl\xc3\xa9" "e.exe", 1000, 10);
		compare_file("/deep/a/b/c/d/e/file.txt", 10, 0);
		CHECK(count_dir("/MANY", NULL, NULL) == 300);
	}

	/* on the medium, not only in this run's memory: another run reads them */
	usbms_stop();
	CHECK(usbms_start() == 0);
	ready(work);
	CHECK(on_drive(SAVE, sav, 131072) == 1 && on_drive(STATE, state, 431007) == 1);
	CHECK(on_drive("/gpsp/saves/game.id", id, 4) == 1);

	/* a full drive: said, the file it would have replaced as it was, no .tmp, and room again after */
	unsigned long fill = 24ul * 1024 * 1024;
	unsigned char *filler = pattern(fill, 6);
	int r = USBMS_OK, n = 0;
	char name[64];
	while (r == USBMS_OK && n < 40) {
		snprintf(name, sizeof name, "/gpsp/fill%d.bin", n++);
		r = usbms_put(name, filler, fill);
	}
	CHECK(r == USBMS_E_FULL && usbms_error() == USBMS_E_FULL);
	CHECK(on_drive(name, filler, 0) == -1 && !has_name("/gpsp", ".tmp"));
	/* (what room is left is under 24 MB: small files until none) */
	for (int i = 0; i < 400 && (r = usbms_put("/gpsp/states/last.svs", big, 700001)) == USBMS_OK; i++) {
		snprintf(name, sizeof name, "/gpsp/small%d.bin", i);
		r = usbms_put(name, big, 700001);
		if (r != USBMS_OK) break;
	}
	CHECK(r == USBMS_E_FULL);
	r = usbms_put(STATE, big, 700001);            /* over a state: no room for the new one beside it */
	CHECK(r == USBMS_E_FULL && on_drive(STATE, state, 431007) == 1);
	CHECK(!has_name("/gpsp/states", ".tmp"));
	CHECK(usbms_poll() == USBMS_READY);
	CHECK(usbms_remove("/gpsp/fill0.bin") == USBMS_OK);
	CHECK(usbms_put(STATE, big, 700001) == USBMS_OK && on_drive(STATE, big, 700001) == 1);
	CHECK(usbms_put(STATE, state, 431007) == USBMS_OK);
	for (int i = 1; i < n; i++) {
		snprintf(name, sizeof name, "/gpsp/fill%d.bin", i);
		usbms_remove(name);
	}
	for (int i = 0; i < 400; i++) {
		snprintf(name, sizeof name, "/gpsp/small%d.bin", i);
		if (usbms_remove(name) != USBMS_OK) break;
	}
	CHECK(usbms_put("/gpsp/states/last.svs", small, 513) == USBMS_OK);
	CHECK(on_drive(SAVE, sav, 131072) == 1 && on_drive(STATE, state, 431007) == 1);
	if (populated)
		compare_file("/FRAG.bin", 100000, 20);
	free(filler);
	usbms_stop();
	fake_unplug();

	/* ---- a write-protected drive: refused before anything is written ---- */
	printf("write-protected, drive errors, a drive pulled out in a write\n");
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;
	fake.write_protect = 1;
	fake_scratch(1);                              /* (from here on the copy stays as it is, for fsck) */
	CHECK(usbms_start() == 0);
	ready(work);
	CHECK(!usbms_writable());
	CHECK(usbms_put(SAVE, small, 513) == USBMS_E_PROTECTED && usbms_error() == USBMS_E_PROTECTED);
	CHECK(usbms_mkdir("/new") == USBMS_E_PROTECTED && usbms_remove(SAVE) == USBMS_E_PROTECTED);
	CHECK(usbms_rename(SAVE, "/x") == USBMS_E_PROTECTED && usbms_create("/x") == NULL);
	CHECK(fake.blocks_written == 0 && fake.writes == 0);
	CHECK(usbms_poll() == USBMS_READY && on_drive(SAVE, sav, 131072) == 1);
	CHECK(strcmp(usbms_strerror(USBMS_E_PROTECTED), "USB drive is write-protected") == 0);
	usbms_stop();
	/* a drive that can't say it is (no MODE SENSE): the first WRITE says so; nothing was written, it
	 * still reads, and from then on it is known */
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;
	fake.write_protect = fake.no_mode_sense = 1;
	CHECK(usbms_start() == 0);
	ready(work);
	CHECK(usbms_writable());
	CHECK(usbms_put(SAVE, small, 513) == USBMS_E_PROTECTED);
	CHECK(fake.blocks_written == 0);
	CHECK(usbms_poll() == USBMS_READY && on_drive(SAVE, sav, 131072) == 1);
	CHECK(!usbms_writable() && usbms_put(SAVE, small, 513) == USBMS_E_PROTECTED);
	usbms_stop();

	/* ---- a drive that fails writes ---- */
	/* now and then (a retry cures it) */
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;
	fake.write_error_every = 3;
	fake.no_mode_sense = 1;                       /* (and a drive without that command is written all the same) */
	CHECK(usbms_start() == 0);
	ready(work);
	CHECK(usbms_put(SAVE, big, 700001) == USBMS_OK && on_drive(SAVE, big, 700001) == 1);
	CHECK(usbms_put(SAVE, sav, 131072) == USBMS_OK && on_drive(SAVE, sav, 131072) == 1);
	usbms_stop();
	/* for good, from its third write: said, the old file as it was, the drive still read */
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;
	fake.write_fail_after = 2;
	CHECK(usbms_start() == 0);
	ready(work);
	usbms_file_t *old_handle = usbms_open(SAVE);
	CHECK(usbms_put(SAVE, big, 700001) == USBMS_E_IO && usbms_error() == USBMS_E_IO);
	CHECK(usbms_poll() == USBMS_READY);
	CHECK(on_drive(SAVE, sav, 131072) == 1);
	CHECK(usbms_read(old_handle, sector, 1) < 0); /* (the file system was read again: older handles are dead) */
	usbms_close(old_handle);
	fake.write_fail_after = 0;
	fake_plug(work);                              /* (a new plug: the fake's count of writes starts over) */
	CHECK(usbms_poll() == USBMS_READY);
	CHECK(usbms_put(SAVE, sav, 131072) == USBMS_OK && on_drive(SAVE, sav, 131072) == 1);
	usbms_stop();

	/* without SYNCHRONIZE CACHE: asked once, then never again; the files are written */
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;
	fake.no_sync_cache = 1;
	CHECK(usbms_start() == 0);
	ready(work);
	CHECK(usbms_put(SAVE, big, 700001) == USBMS_OK && usbms_put(STATE, small, 513) == USBMS_OK);
	CHECK(fake.syncs == 0 && fake.syncs_refused == 1);
	CHECK(on_drive(SAVE, big, 700001) == 1 && on_drive(STATE, small, 513) == 1);
	/* a drive that sits on a write for 5 s is waited for (the transport's usual limit is 1.5 s);
	 * one that takes 20 s is a failed write, said */
	fake.slow_write_ms = 5000;
	CHECK(usbms_put(SAVE, sav, 131072) == USBMS_OK && on_drive(SAVE, sav, 131072) == 1);
	CHECK(fake.patience_ms == 0);                 /* (the usual limit is back for what follows) */
	fake.slow_write_ms = 20000;
	CHECK(usbms_put(SAVE, big, 700001) == USBMS_E_IO);
	fake.slow_write_ms = 0;
	CHECK(usbms_poll() == USBMS_READY && on_drive(SAVE, sav, 131072) == 1);
	/* a phase error and a wrong tag on write commands: the reset recovery, then written */
	fake.phase_error_on = fake_commands() + 4;
	fake.bad_tag_on = fake_commands() + 9;
	CHECK(usbms_put(SAVE, big, 700001) == USBMS_OK && on_drive(SAVE, big, 700001) == 1);
	CHECK(fake.phase_error_on == 0 && fake.bad_tag_on == 0);
	CHECK(usbms_put(SAVE, sav, 131072) == USBMS_OK && usbms_put(STATE, state, 431007) == USBMS_OK);
	usbms_stop();
	fake_unplug();

	/* ---- exFAT: a folder entry that is not whole ----
	 * exFAT keeps a file's name, size and place in a block of entries with a checksum; FatFs writes
	 * the block's sectors one after the other, so a drive pulled out between two leaves a block that
	 * does not add up. FatFs took that for a damaged volume: every file after it in the folder was
	 * gone and none could be made. Here: one file's block damaged on the medium (a letter of its
	 * name changed under its checksum); it is passed over, the files after it read, new ones are made. */
	{
		usbms_info_t info;
		memset(&fake, 0, sizeof fake);
		fake.block_size = bs;
		CHECK(usbms_start() == 0);
		ready(work);
		usbms_info(&info);
		if (info.filesystem == 4) {
			static unsigned char span[65536];
			const char *victim = "/gpsp/saves/aaa-victim.bin", *after = "/gpsp/saves/zzz-after.bin";
			unsigned char want[30];
			int found = 0;
			CHECK(usbms_put(victim, small, 513) == USBMS_OK && usbms_put(after, sav, 131072) == USBMS_OK);
			for (int i = 0; i < 15; i++) { want[i * 2] = (unsigned char)"aaa-victim.bin"[i]; want[i * 2 + 1] = 0; }
			uint32_t per = sizeof span / bs, blocks = (uint32_t)(info.bytes / bs);
			for (uint32_t lba = 0; lba + per <= blocks && !found; lba += per) {
				if (disk_read(0, span, lba, per) != RES_OK) break;
				for (uint32_t at = 2; at + 28 <= sizeof span && !found; at += 32)
					if (span[at - 2] == 0xc1 && !memcmp(span + at, want, 28)) {
						span[at] = 'b';   /* "baa-victim.bin" under the block's old checksum */
						uint32_t sec = at / bs;
						CHECK(disk_write(0, span + sec * bs, lba + sec, 1) == RES_OK);
						CHECK(disk_ioctl(0, CTRL_SYNC, NULL) == RES_OK);
						found = 1;
					}
			}
			CHECK(found);
			usbms_stop();
			CHECK(usbms_start() == 0);
			ready(work);
			CHECK(usbms_open(victim) == NULL && usbms_open("/gpsp/saves/baa-victim.bin") == NULL);
			CHECK(on_drive(after, sav, 131072) == 1 && on_drive(SAVE, sav, 131072) == 1);
			CHECK(count_dir("/gpsp/saves", NULL, NULL) >= 2);
			CHECK(usbms_put("/gpsp/saves/new.bin", small, 513) == USBMS_OK);
			CHECK(usbms_put(after, small, 513) == USBMS_OK && on_drive(after, small, 513) == 1);
			CHECK(on_drive("/gpsp/saves/new.bin", small, 513) == 1);
			printf("  exFAT: a folder entry that does not add up is passed over\n");
		}
		usbms_stop();
		fake_unplug();
	}

	/* ---- pulled out at every point of a file's replacement ----
	 * After each: the file is the old one, or the new one, or one of the three half-done forms of
	 * usbms.h (the whole .tmp alone; both names for the new file; on exFAT an empty file of the name
	 * beside the whole .tmp). usbms_settle then makes it the old file or the new one, whole, with no
	 * .tmp left: never anything else. Another file is as it was, and the same write then works.
	 * torn: the WRITE under way reached the medium in part. With more and more long-named files in the
	 * folder before it (pad), so that the file's entries fall across the folder's sectors in every way:
	 * a rename's two names for one cluster chain come from there (f_unlink on the .tmp freed the
	 * file's clusters: f_forget). Then the same for a file that was not there before. */
	{
		int pads = 0, sweeps = 0, total_cuts = 0;
		int olds = 0, news = 0, halves = 0, others = 0, settled_old = 0, settled_new = 0;
		char tmp_name[300], pad_name[300];
		snprintf(tmp_name, sizeof tmp_name, "%s.tmp", SAVE);
		for (pads = 0; pads <= 12; pads++) {
			for (int torn = 0; torn < 2; torn++) {
				int n_cut;
				for (n_cut = 1; n_cut < 400; n_cut++) {
					memset(&fake, 0, sizeof fake);
					fake.block_size = bs;
					fake_scratch(1);
					/* (the copy has SAVE = sav and STATE = state; the scratch starts from it each time) */
					CHECK(usbms_start() == 0);
					if (fake_plug(work) != 0 || usbms_poll() != USBMS_READY) { CHECK(0); break; }
					fake.torn_write = torn;
					fake.gone_after = fake_commands() + n_cut;
					r = usbms_put(SAVE, big, 700001);
					fake.gone_after = 0;
					if (r == USBMS_OK) {
						usbms_stop();
						break;
					}
					CHECK(r == USBMS_E_GONE && usbms_error() == USBMS_E_GONE);
					CHECK(usbms_poll() == USBMS_NONE);
					if (fake_plug(work) != 0 || usbms_poll() != USBMS_READY) { CHECK(0); usbms_stop(); break; }
					int is_old = on_drive(SAVE, sav, 131072), is_new = on_drive(SAVE, big, 700001);
					int tmp_new = on_drive(tmp_name, big, 700001);
					int was = others;
					if (is_old == 1 && tmp_new != 1) olds++;
					else if (is_new == 1 && tmp_new == -1) news++;
					else if (tmp_new == 1) halves++;      /* the whole new file is there, the name not done */
					else others++;
					/* made one: the old file or the new one, whole; no .tmp */
					int st = usbms_settle(SAVE);
					is_old = on_drive(SAVE, sav, 131072);
					is_new = is_old == 1 ? 0 : on_drive(SAVE, big, 700001);
					if (st != USBMS_OK || (is_old != 1 && is_new != 1) || has_name("/gpsp/saves", ".tmp")) others++;
					settled_old += is_old == 1;
					settled_new += is_new == 1;
					if (tmp_new == 1 && is_new != 1) others++;   /* (a whole new file is never dropped) */
					if (on_drive(STATE, state, 431007) != 1) others++;
					r = usbms_put(SAVE, big, 700001);
					if (r != USBMS_OK || on_drive(SAVE, big, 700001) != 1 || has_name("/gpsp/saves", ".tmp")) others++;
					if (on_drive(STATE, state, 431007) != 1) others++;
					if (others != was)
						printf("  pad %d, cut %d%s: old %d new %d, the .tmp %d; settle %d; the write after %d\n",
						       pads, n_cut, torn ? " (torn)" : "", is_old, is_new, tmp_new, st, r);
					usbms_stop();
				}
				CHECK(n_cut > 10 && n_cut < 400);
				total_cuts += n_cut - 1;
				sweeps++;
			}
			/* one more long name in the folder, for the next round (written for good: the copy) */
			memset(&fake, 0, sizeof fake);
			fake.block_size = bs;
			fake_scratch(0);
			CHECK(usbms_start() == 0);
			ready(work);
			snprintf(pad_name, sizeof pad_name, "/gpsp/saves/A game with a long name, number %02d (USA, Europe).gba.sav", pads);
			CHECK(usbms_put(pad_name, small, 513) == USBMS_OK);
			usbms_stop();
		}
		printf("  pulled out at each command of a file's replacement, %d rounds, %d cuts: the old file %d times, "
		       "the new %d, half done %d, anything else %d; after usbms_settle the old file %d, the new %d\n",
		       sweeps, total_cuts, olds, news, halves, others, settled_old, settled_new);
		CHECK(others == 0 && olds > 3 && news > 0 && halves > 0 && settled_old + settled_new == total_cuts);

		/* a file that was not there before: after the cut and usbms_settle, not there or whole */
		const char *fresh = "/gpsp/states/Pok\xc3\xa9mon - Emerald Version (USA, Europe).gba77.svs";
		int none = 0, whole = 0, n_cut;
		others = 0;
		for (n_cut = 1; n_cut < 400; n_cut++) {
			memset(&fake, 0, sizeof fake);
			fake.block_size = bs;
			fake_scratch(1);
			CHECK(usbms_start() == 0);
			if (fake_plug(work) != 0 || usbms_poll() != USBMS_READY) { CHECK(0); break; }
			fake.torn_write = n_cut & 1;
			fake.gone_after = fake_commands() + n_cut;
			r = usbms_put(fresh, state, 431007);
			fake.gone_after = 0;
			if (r == USBMS_OK) {
				usbms_stop();
				break;
			}
			if (fake_plug(work) != 0 || usbms_poll() != USBMS_READY) { CHECK(0); usbms_stop(); break; }
			int st = usbms_settle(fresh), is = on_drive(fresh, state, 431007);
			if (st != USBMS_OK || is == 0 || has_name("/gpsp/states", ".tmp")) others++;
			none += is == -1;
			whole += is == 1;
			if (on_drive(STATE, state, 431007) != 1) others++;
			if (usbms_put(fresh, state, 431007) != USBMS_OK || on_drive(fresh, state, 431007) != 1) others++;
			usbms_stop();
		}
		printf("  a new file, pulled out at each of %d commands: not there %d times, whole %d, anything else %d\n",
		       n_cut - 1, none, whole, others);
		CHECK(others == 0 && none > 3 && n_cut < 400);
	}
	/* ---- a rename's two names for one file ----
	 * A folder of save slots ("Long name with spaces.gba<n>.svs"), slot 4 written with 2 to 8 others
	 * there (made new, or replaced once the folder has it): the new name's entry and the .tmp's fall
	 * into two folder sectors, and a drive pulled out between their writes leaves both names on one
	 * cluster chain. usbms_settle (and the next usbms_put) must leave one whole file: f_unlink on the
	 * .tmp freed the clusters of the file. The same with usbms_discard, which drops the .tmp and
	 * leaves the file of the name what it was. */
	{
		int both = 0, others = 0, cuts = 0, dropped = 0, unknown = 0;
		for (int pass = 0; pass < 8; pass++) {
			int pads = 2 + 2 * (pass / 2);
			char slot[280], slot_tmp[300], pad[300], dir[32];
			snprintf(dir, sizeof dir, "/slots%d", pads);
			snprintf(slot, sizeof slot, "/slots%d/Long name with spaces.gba3.svs", pads);
			snprintf(slot_tmp, sizeof slot_tmp, "%s.tmp", slot);
			for (int n_cut = 1; n_cut < 200; n_cut++) {
				memset(&fake, 0, sizeof fake);
				fake.block_size = bs;
				fake_scratch(1);
				CHECK(usbms_start() == 0);
				if (fake_plug(work) != 0 || usbms_poll() != USBMS_READY) { CHECK(0); break; }
				CHECK(usbms_mkdir(dir) == USBMS_OK);
				for (int i = 0; i < pads; i++) {
					snprintf(pad, sizeof pad, "/slots%d/Long name with spaces.gba%d.svs", pads, i);
					if (usbms_put(pad, small, 513) != USBMS_OK) others++;
				}
				int had = pads > 3;                        /* (slot 4 is one of them then: replaced) */
				fake.gone_after = fake_commands() + n_cut;
				r = usbms_put(slot, state, 431007);
				fake.gone_after = 0;
				if (r == USBMS_OK) {
					usbms_stop();
					break;
				}
				cuts++;
				if (fake_plug(work) != 0 || usbms_poll() != USBMS_READY) { CHECK(0); usbms_stop(); break; }
				int name_new = on_drive(slot, state, 431007), tmp_new = on_drive(slot_tmp, state, 431007);
				both += name_new == 1 && tmp_new == 1;
				if (name_new == 1 && tmp_new == 1) {
					/* not known whether the two names are one file (no memory for the handles that
					 * tell): nothing removed, both names whole, and the call says why (taken for two
					 * files, the name's clusters were freed under the .tmp's) */
					int failed_before = fil_mallocs_failed;
					fail_fil_malloc = 1;
					int st0 = pass & 1 ? usbms_discard(slot) : usbms_settle(slot);
					fail_fil_malloc = 0;
					unknown++;
					if (st0 != USBMS_E_MEMORY || fil_mallocs_failed == failed_before ||
					    on_drive(slot, state, 431007) != 1 || on_drive(slot_tmp, state, 431007) != 1) {
						others++;
						printf("  %d others, cut %d: with no memory to tell, %s said %d\n", pads, n_cut,
						       pass & 1 ? "usbms_discard" : "usbms_settle", st0);
					}
				}
				/* by turns usbms_settle (the new file when it is whole) and usbms_discard (the .tmp
				 * dropped: the file of the name stays what it was, whole when it shared the .tmp's
				 * clusters; on exFAT it may be the empty one a rename starts with) */
				int drop = pass & 1;
				int st = drop ? usbms_discard(slot) : usbms_settle(slot);
				int is_new = on_drive(slot, state, 431007), is_old = on_drive(slot, small, 513);
				int was = others;
				if (st != USBMS_OK || has_name(dir, ".tmp") || on_drive(slot_tmp, state, 0) != -1) others++;
				if (drop) {
					if (name_new == 1 ? is_new != 1 : is_new == 1) others++;
					if (is_new != 1 && is_old != 1 && on_drive(slot, state, 0) == 0) others++;
					dropped += name_new == 1 && tmp_new == 1;
				} else {
					if (!(is_new == 1 || (had ? is_old == 1 : is_new == -1))) others++;
					if (tmp_new == 1 && is_new != 1) others++;
				}
				/* written again, and again: whole each time (clusters freed under a name show here) */
				if (usbms_put(slot, big, 700001) != USBMS_OK || on_drive(slot, big, 700001) != 1) others++;
				if (usbms_put(slot, state, 431007) != USBMS_OK || on_drive(slot, state, 431007) != 1) others++;
				for (int i = 0; i < pads; i++) {
					snprintf(pad, sizeof pad, "/slots%d/Long name with spaces.gba%d.svs", pads, i);
					if (i != 3 && on_drive(pad, small, 513) != 1) others++;
				}
				if (others != was)
					printf("  %d others, cut %d: the name new %d, the .tmp new %d; settle %d: new %d old %d\n",
					       pads, n_cut, name_new, tmp_new, st, is_new, is_old);
				usbms_stop();
			}
		}
		printf("  a slot among others, pulled out at each of %d commands: both names for one file %d times "
		       "(%d of them with usbms_discard; %d first with no memory to tell: nothing removed), anything but "
		       "one whole file after usbms_settle or usbms_discard %d\n",
		       cuts, both, dropped, unknown, others);
		/* (4096-byte sectors hold both names in one: no such cut there) */
		CHECK(others == 0 && ((both > 0 && dropped > 0 && unknown == both) || bs != 512));
	}
	fake_scratch(0);
	fake_unplug();
	free(id); free(sav); free(state); free(small); free(big);
}

/* ---- memory (2026-11-18) ----
 * Nothing held without a drive; a drive's cache and transport memory from
 * its opening to its removal; the write buffer only during a write; not
 * enough memory at the opening: an error that says so, nothing held, and a
 * retry or a replug that works. */
static void test_memory(const char *image, uint32_t bs)
{
	printf("memory on %s\n", image);
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;
	fake_scratch(1);
	CHECK(usbms_mem_held() == 0);
	CHECK(usbms_start() == 0);
	CHECK(usbms_mem_held() == 0);                 /* started, no drive */
	CHECK(usbms_poll() == USBMS_NONE && usbms_mem_held() == 0);
	size_t idle = 0;
	for (int n = 0; n < 5; n++) {                 /* plugged, used, pulled out: back to 0 */
		ready(image);
		if (!n)
			idle = usbms_mem_held();
		CHECK(idle >= 2 * 65536 && usbms_mem_held() == idle);
		usbms_file_t *f = usbms_open("/FRAG.bin");
		usbms_dir_t *d = usbms_opendir("/MANY");
		size_t open2 = usbms_mem_held();
		CHECK(f && d && open2 > idle + sizeof(FIL) && open2 < idle + 3 * sizeof(FIL));
		if (!n)
			printf("  no drive 0 bytes; a drive opened %zu; with a file and a folder open %zu\n", idle, open2);
		usbms_closedir(d);
		CHECK(usbms_mem_held() > idle);
		usbms_close(f);
		CHECK(usbms_mem_held() == idle);
		if (n == 2) {                         /* a handle left open past the removal: counted until it is closed */
			f = usbms_open("/FRAG.bin");
			fake_unplug();
			CHECK(usbms_poll() == USBMS_NONE && usbms_mem_held() > 0 && usbms_mem_held() < 3 * sizeof(FIL));
			usbms_close(f);
		} else {
			fake_unplug();
			CHECK(usbms_poll() == USBMS_NONE);
		}
		CHECK(usbms_mem_held() == 0);
	}
	/* a write: the write buffer from the first writing call through the burst, given back by
	 * usbms_tick 3 s after the last one (or usbms_trim at once), never with blocks in it */
	ready(image);
	unsigned char *st = pattern(70 * 1024 + 321, 4);
	CHECK(usbms_mkdir("/gpsp/states") == USBMS_OK);
	usbms_trim();                                 /* (at once) */
	CHECK(usbms_mem_held() == idle);
	uint32_t c0 = fake_commands();
	CHECK(usbms_put("/gpsp/states/m.svs", st, 70 * 1024 + 321) == USBMS_OK);
	CHECK(usbms_mem_held() == idle + 65536);      /* kept for the burst: a save is a few calls */
	CHECK(usbms_put("/gpsp/states/m2.svs", st, 70 * 1024 + 321) == USBMS_OK && usbms_mem_held() == idle + 65536);
	printf("  two puts: %u commands, the write buffer kept between them\n", fake_commands() - c0);
	usbms_tick();
	CHECK(usbms_mem_held() == idle + 65536);      /* (not idle long enough) */
	time_shift += 2;
	usbms_tick();
	CHECK(usbms_mem_held() == idle + 65536);
	time_shift += 2;
	usbms_tick();
	CHECK(usbms_mem_held() == idle);              /* 4 s idle: given back */
	usbms_info_t info;
	usbms_info(&info);
	uint32_t unbuffered0 = info.unbuffered;      /* (since the program started) */
	usbms_file_t *w = usbms_create("/gpsp/states/piece.svs");
	CHECK(w && usbms_write(w, st, 8192) == 8192);
	size_t writing = usbms_mem_held();
	CHECK(writing >= idle + 65536 + sizeof(FIL));
	time_shift += 10;
	usbms_tick();
	CHECK(usbms_mem_held() == writing);           /* blocks wait in it: kept */
	printf("  a file written in pieces, between its writes %zu; after its commit and 3 s %zu\n", writing, idle);
	CHECK(usbms_commit(w) == USBMS_OK && usbms_mem_held() == idle + 65536);
	time_shift += 3;
	usbms_tick();
	CHECK(usbms_mem_held() == idle);
	CHECK(on_drive("/gpsp/states/piece.svs", st, 8192) == 1 && usbms_mem_held() == idle);
	CHECK(on_drive("/gpsp/states/m.svs", st, 70 * 1024 + 321) == 1);
	/* no memory for the write buffer: written all the same, unbuffered, counted */
	fail_big_all = 1;
	c0 = fake_commands();
	CHECK(usbms_put("/gpsp/states/m3.svs", st, 70 * 1024 + 321) == USBMS_OK && usbms_mem_held() == idle);
	fail_big_all = 0;
	usbms_info(&info);
	CHECK(info.unbuffered > unbuffered0 && on_drive("/gpsp/states/m3.svs", st, 70 * 1024 + 321) == 1);
	printf("  a put with no memory for the write buffer: %u commands, written whole, counted (%u)\n",
	       fake_commands() - c0, info.unbuffered - unbuffered0);
	CHECK(fake.mem_in_flight == 0);
	w = usbms_create("/gpsp/states/cut.svs");          /* pulled out in the middle */
	CHECK(w && usbms_write(w, st, 8192) == 8192);
	fake_unplug();
	CHECK(usbms_poll() == USBMS_NONE);
	CHECK(usbms_commit(w) == USBMS_E_GONE && usbms_mem_held() == 0);
	/* not enough memory as a drive is opened, at each of its 64 KB pieces */
	int k;
	for (k = 1; k < 16; k++) {
		CHECK(fake_plug(image) == 0);
		uint32_t c0 = fake_commands();
		fail_big_at = k;
		int st1 = usbms_poll();
		int failed = fail_big_at == 0;
		fail_big_at = 0;
		if (!failed) {                        /* (all of them taken: past the last) */
			CHECK(st1 == USBMS_READY && usbms_mem_held() == idle);
			fake_unplug();
			CHECK(usbms_poll() == USBMS_NONE && usbms_mem_held() == 0);
			break;
		}
		CHECK(st1 == USBMS_ERROR && strstr(usbms_status(), "Not enough memory for the USB drive") && usbms_no_memory());
		CHECK(usbms_mem_held() == 0 && fake_commands() == c0);   /* nothing kept, nothing sent */
		CHECK(usbms_open("/FRAG.bin") == NULL && usbms_put("/x", st, 1) == USBMS_E_GONE);
		CHECK(usbms_poll() == USBMS_ERROR && usbms_mem_held() == 0);   /* (no retry by itself) */
		if (k & 1) {
			usbms_retry();                /* tried again: there is memory now */
			CHECK(usbms_poll() == USBMS_READY && usbms_mem_held() == idle);
		} else {
			fake_unplug();                /* or a replug */
			CHECK(usbms_poll() == USBMS_NONE && usbms_mem_held() == 0);
			ready(image);
			CHECK(usbms_mem_held() == idle);
		}
		CHECK(on_drive("/gpsp/states/m.svs", st, 70 * 1024 + 321) == 1);
		fake_unplug();
		CHECK(usbms_poll() == USBMS_NONE && usbms_mem_held() == 0);
	}
	CHECK(k >= 3 && k < 16 && !usbms_no_memory());
	printf("  not enough memory at each of the %d 64 KB pieces of an opening: said so, 0 bytes held\n", k - 1);
	free(st);
	usbms_stop();
	CHECK(usbms_mem_held() == 0);
	fake_scratch(0);
}

/* ---- a writing call that fails halfway (2026-11-18) ----
 * Whatever FatFs returns, nothing waits once the call returns: a folder made
 * in a FAT16 root with no room left takes and clears its cluster, finds no
 * entry, gives the cluster back and returns "denied" without its sync; the
 * blocks and the FAT sector go out and the drive syncs all the same. Then
 * the drive is pulled: tests/run.sh's fsck reads the image as it was left
 * (build/w/fat16-rootfull.img). A put with no memory for its file handle
 * writes nothing at all. */
static void test_fail_halfway(const char *fat16)
{
	char img[] = "build/w/fat16-rootfull.img", cmd[300];
	printf("a writing call that fails halfway, on %s\n", img);
	snprintf(cmd, sizeof cmd, "mkdir -p build/w && cp --sparse=always '%s' '%s'", fat16, img);
	if (system(cmd) != 0) { printf("  could not copy %s\n", fat16); exit(2); }
	memset(&fake, 0, sizeof fake);
	fake.block_size = 512;
	fake_scratch(0);
	CHECK(usbms_start() == 0);
	ready(img);
	int n = 0, r = USBMS_OK;
	char name[32];
	for (; n < 600 && r == USBMS_OK; n++) {       /* the root filled with folders */
		snprintf(name, sizeof name, "/D%03d", n);
		r = usbms_mkdir(name);
	}
	CHECK(r == USBMS_E_FULL && n > 400 && n < 600);
	usbms_trim();
	size_t idle = usbms_mem_held();
	uint32_t syncs = fake.syncs, w = fake.blocks_written;
	snprintf(name, sizeof name, "/X%03d", n);
	CHECK(usbms_mkdir(name) == USBMS_E_FULL);    /* the cluster taken, cleared and given back */
	CHECK(fake.blocks_written > w && fake.syncs > syncs);   /* all of it out, and synced */
	usbms_trim();
	CHECK(usbms_mem_held() == idle);              /* (nothing waited in the buffer: it could go) */
	usbms_entry_t e;
	CHECK(usbms_stat(name, &e) == USBMS_E_NOENT);
	printf("  a folder with no room in the root: E_FULL after %d, %u blocks written, %u syncs\n", n,
	       fake.blocks_written - w, fake.syncs - syncs);
	fake_unplug();                                /* pulled out right after */
	CHECK(usbms_poll() == USBMS_NONE);
	/* a put with no memory for its handle: nothing written, nothing waiting */
	ready(img);
	unsigned char data[100] = { 1 };
	CHECK(usbms_put("/D000.sav", data, sizeof data) == USBMS_E_FULL);   /* (the root: full) */
	snprintf(name, sizeof name, "/D%03d/a.sav", 0);
	CHECK(usbms_put(name, data, sizeof data) == USBMS_OK);
	w = fake.blocks_written;
	fail_fil_malloc = 1;
	CHECK(usbms_put(name, data, sizeof data) == USBMS_E_MEMORY && usbms_error() == USBMS_E_MEMORY);
	fail_fil_malloc = 0;
	CHECK(fake.blocks_written == w);
	usbms_trim();
	CHECK(on_drive(name, data, sizeof data) == 1);
	fake_unplug();
	CHECK(usbms_poll() == USBMS_NONE && usbms_mem_held() == 0);
	usbms_stop();
}

/* ---- what a save, a load and a ROM cost (2026-11-18) ----
 * Each USB command costs about a millisecond on the calculator, and a READ
 * moves its blocks: the commands and the bytes read are the time. Printed
 * for the read cache's size (CACHE_SLOTS) to be judged by. On a copy kept in
 * memory (fake_scratch): the image stays as it is. */
static void bench_step(const char *what, uint32_t *c, uint32_t *r, uint32_t *w)
{
	printf("    %-34s %5u commands, %6u KB read, %5u KB written\n", what, fake_commands() - *c,
	       (unsigned)((uint64_t)(fake.blocks_read - *r) * fake.block_size / 1024),
	       (unsigned)((uint64_t)(fake.blocks_written - *w) * fake.block_size / 1024));
	*c = fake_commands();
	*r = fake.blocks_read;
	*w = fake.blocks_written;
}

static void bench(const char *image, uint32_t bs)
{
	printf("  costs on %s (%u-byte blocks)\n", image, bs);
	memset(&fake, 0, sizeof fake);
	fake.block_size = bs;
	fake_scratch(1);
	CHECK(usbms_start() == 0);
	uint32_t c = 0, r = 0, w = 0;
	ready(image);
	bench_step("mount", &c, &r, &w);
	CHECK(count_dir("/MANY", NULL, NULL) == 300);
	bench_step("list a folder of 300", &c, &r, &w);
	CHECK(usbms_mkdir("/gpsp/states") == USBMS_OK);
	bench_step("make /gpsp/states", &c, &r, &w);
	unsigned char *st = pattern(70 * 1024 + 321, 9), *back = malloc(70 * 1024 + 321);
	char name[64];
	for (int i = 0; i < 4; i++) {
		snprintf(name, sizeof name, "/gpsp/states/game%d.svs", i);
		CHECK(usbms_put(name, st, 70 * 1024 + 321) == USBMS_OK);
	}
	bench_step("4 new 70 KB states", &c, &r, &w);
	for (int i = 0; i < 4; i++) {
		snprintf(name, sizeof name, "/gpsp/states/game%d.svs", i);
		CHECK(usbms_put(name, st, 70 * 1024 + 321) == USBMS_OK);
	}
	bench_step("4 states saved over", &c, &r, &w);
	for (int i = 0; i < 4; i++) {
		snprintf(name, sizeof name, "/gpsp/states/game%d.svs", i);
		usbms_file_t *f = usbms_open(name);
		CHECK(f && usbms_read(f, back, 70 * 1024 + 321) == 70 * 1024 + 321 && !memcmp(back, st, 70 * 1024 + 321));
		usbms_close(f);
	}
	bench_step("4 states loaded", &c, &r, &w);
	usbms_file_t *rom = usbms_open(BIG);
	unsigned char *buf = malloc(16u << 20);
	CHECK(rom && usbms_read(rom, buf, 192) == 192 && usbms_seek(rom, 0) == 0);
	CHECK(usbms_read(rom, buf, 16u << 20) == 16 << 20);
	usbms_close(rom);
	bench_step("a 16 MB ROM loaded (whole)", &c, &r, &w);
	rom = usbms_open(BIG);
	unsigned long at = 0;
	while (rom && at < 16u << 20) {
		unsigned long want = at ? 65536 : 4000;
		if (want > (16u << 20) - at)
			want = (16u << 20) - at;
		long n = usbms_read(rom, buf + at, want);   /* (an odd first piece: unaligned after) */
		if (n <= 0) break;
		at += (unsigned long)n;
	}
	CHECK(at == 16u << 20);
	usbms_close(rom);
	bench_step("a 16 MB ROM loaded (64 KB pieces)", &c, &r, &w);
	usbms_info_t info;
	usbms_info(&info);
	printf("    cache %u hits / %u misses\n", info.cache_hits, info.cache_misses);
	free(buf);
	free(st);
	free(back);
	usbms_stop();
	fake_unplug();
	fake_scratch(0);
}

int main(int argc, char **argv)
{
	if (argc < 4 || (argc - 2) % 2) {
		fprintf(stderr, "usage: %s FILES_DIR IMAGE BLOCK_SIZE [IMAGE BLOCK_SIZE ...]\n", argv[0]);
		return 2;
	}
	files_dir = argv[1];
	for (int i = 2; i + 1 < argc; i += 2) {
		char work[1100];
		/* an image with nothing on it (build/exfat-empty.img: made without sudo) is for the writing alone */
		if (!strstr(argv[i], "empty")) {
			test_image(argv[i], (uint32_t)atoi(argv[i + 1]));
			test_faults(argv[i], (uint32_t)atoi(argv[i + 1]));
			bench(argv[i], (uint32_t)atoi(argv[i + 1]));
			test_memory(argv[i], (uint32_t)atoi(argv[i + 1]));
		}
		scratch_copy(argv[i], work, sizeof work);
		test_write((uint32_t)atoi(argv[i + 1]), work);
	}
	for (int i = 2; i + 1 < argc; i += 2)
		if (strstr(argv[i], "fat16"))
			test_fail_halfway(argv[i]);
	for (int tail = 0; tail < 2; tail++) {
		memset(&fake, 0, sizeof fake);
		CHECK(usbms_start() == 0);
		ready(tail ? "build/cycle-tail.img" : "build/cycle-self.img");
		uint32_t before = fake_commands();
		CHECK(usbms_open("/FRAG.bin") == NULL);
		CHECK(fake_commands() - before < 10);
		usbms_stop();
		fake_unplug();
	}
	/* a drive with no FAT or exFAT on it */
	char zeros[] = "build/zeros.img";
	FILE *z = fopen(zeros, "wb");
	for (int i = 0; i < 2048; i++) { static char blk[512]; fwrite(blk, 1, 512, z); }
	fclose(z);
	memset(&fake, 0, sizeof fake);
	CHECK(usbms_start() == 0);
	CHECK(fake_plug(zeros) == 0);
	CHECK(usbms_poll() == USBMS_ERROR);
	CHECK(strstr(usbms_status(), "exFAT or FAT32") != NULL);
	CHECK(!usbms_no_memory());                /* (an error, not memory) */
	CHECK(usbms_mem_held() == 0);             /* a drive that can't be used holds nothing */
	usbms_stop();
	fake_unplug();

	printf(failures ? "usbms_test: %d of %d checks FAILED\n" : "usbms_test: all %d checks passed\n",
	       failures ? failures : checks, checks);
	return failures != 0;
}
