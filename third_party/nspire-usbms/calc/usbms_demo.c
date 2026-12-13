/* usbms_demo.tns: the hardware test for nspire-usbms. It installs the driver,
 * waits for a USB drive, lists it, times reading its biggest file
 * sequentially and in CD-sized random reads, and writes everything to
 * usbms_results.txt.tns next to itself. Read-only on the drive. */
#include <os.h>
#include <libndls.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "usbms.h"

#define RTC_SECONDS ((volatile uint32_t *)0x90090000)   /* CX and CX II */

static FILE *out;
static char summary[512];

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
	if (!out)
		return;
	va_list ap;
	va_start(ap, fmt);
	vfprintf(out, fmt, ap);
	va_end(ap);
	fflush(out);   /* keep what we have if the calculator crashes */
}

static void results_path(const char *argv0, char *path, size_t n)
{
	snprintf(path, n, "%s", argv0);
	char *slash = strrchr(path, '/');
	snprintf(slash ? slash + 1 : path, n - (slash ? (size_t)(slash + 1 - path) : 0),
	         "usbms_results.txt.tns");
}

/* the biggest file in the root and the folders right under it */
static uint64_t find_biggest(const char *dir, char *best, size_t n, uint64_t best_size, int depth)
{
	usbms_dir_t *d = usbms_opendir(dir);
	if (!d)
		return best_size;
	usbms_entry_t e;
	while (usbms_readdir(d, &e) == 1) {
		char path[512];
		snprintf(path, sizeof path, "%s%s%s", dir, strcmp(dir, "/") ? "/" : "", e.name);
		if (depth == 0)
			say("  %s%s  %lu bytes\n", path, e.is_dir ? "/" : "", (unsigned long)e.size);
		if (e.is_dir && depth == 0)
			best_size = find_biggest(path, best, n, best_size, 1);
		else if (!e.is_dir && e.size > best_size) {
			best_size = e.size;
			snprintf(best, n, "%s", path);
		}
	}
	usbms_closedir(d);
	return best_size;
}

static void timed_reads(const char *path)
{
	static uint8_t buf[64 * 1024];
	usbms_file_t *f = usbms_open(path);
	if (!f) {
		say("could not open %s\n", path);
		return;
	}
	uint64_t size = usbms_size(f), done = 0;
	uint32_t t0 = *RTC_SECONDS, seconds;
	while (done < size && (*RTC_SECONDS - t0) < 8) {
		long n = usbms_read(f, buf, sizeof buf);
		if (n <= 0) { say("read error after %lu bytes\n", (unsigned long)done); break; }
		done += (uint64_t)n;
	}
	seconds = *RTC_SECONDS - t0;
	uint32_t kbs = seconds ? (uint32_t)(done / 1024 / seconds) : 0;
	say("sequential: %lu KB/s (%lu KB in %lu s)\n", (unsigned long)kbs,
	    (unsigned long)(done / 1024), (unsigned long)seconds);

	uint32_t s = 1, reads = 0;
	t0 = *RTC_SECONDS;
	while ((*RTC_SECONDS - t0) < 5 && size > 2352) {
		s = s * 1664525u + 1013904223u;
		if (usbms_seek(f, (uint64_t)s % (size - 2352)) || usbms_read(f, buf, 2352) != 2352) {
			say("random read error after %lu reads\n", (unsigned long)reads);
			break;
		}
		reads++;
	}
	seconds = *RTC_SECONDS - t0;
	uint32_t rps = seconds ? reads / seconds : 0;
	say("random 2352-byte reads: %lu per second\n", (unsigned long)rps);
	snprintf(summary + strlen(summary), sizeof summary - strlen(summary),
	         "\nRead %lu KB/s, %lu random CD sectors/s", (unsigned long)kbs, (unsigned long)rps);
	usbms_close(f);
}

int main(int argc, char **argv)
{
	char path[256];
	results_path(argc > 0 ? argv[0] : "/documents/usbms_demo.tns", path, sizeof path);
	out = fopen(path, "w");
	say("nspire-usbms test\n");

	if (usbms_start() != 0) {
		say("start failed: %s\n", usbms_status());
		show_msgbox("USB drive test", usbms_status());
		if (out) fclose(out);
		return 0;
	}
	show_msgbox("USB drive test",
	            "Plug the USB drive into the adapter now. If it is already in, unplug it and "
	            "plug it back in. Then press Enter and wait up to 20 seconds (Esc stops).");

	int state = USBMS_NONE;
	for (int i = 0; i < 200 && state == USBMS_NONE; i++) {   /* 20 s */
		if (isKeyPressed(KEY_NSPIRE_ESC))
			break;
		state = usbms_poll();
		if (state == USBMS_NONE)
			msleep(100);
	}
	say("status: %s (state %d)\n", usbms_status(), state);
	snprintf(summary, sizeof summary, "%s", usbms_status());

	if (state == USBMS_READY) {
		usbms_info_t info;
		usbms_info(&info);
		say("block size %lu, %lu MB\n", (unsigned long)info.block_size, (unsigned long)(info.bytes / 1000000));
		say("files:\n");
		char best[512] = "";
		find_biggest("/", best, sizeof best, 0, 0);
		if (best[0]) {
			say("timing %s\n", best);
			timed_reads(best);
		}
		usbms_info(&info);
		say("commands %lu, resets %lu, cache hits %lu, misses %lu\n",
		    (unsigned long)info.commands, (unsigned long)info.resets,
		    (unsigned long)info.cache_hits, (unsigned long)info.cache_misses);
	}
	usbms_stop();
	say("done\n");
	if (out) fclose(out);
	snprintf(summary + strlen(summary), sizeof summary - strlen(summary),
	         "\n\nDetails: usbms_results.txt next to this program.");
	show_msgbox("USB drive test", summary);
	return 0;
}
