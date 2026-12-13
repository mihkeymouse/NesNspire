/* nspire-bt: the port's log. The first BTL_FIRST lines are kept for good
 * (the attach, the firmware, the HCI reset: the evidence a long session must
 * not push out, as gpSP's pad log keeps its milestones), then a ring of the
 * latest BTL_RING lines. MAIN only. A Realtek dongle's way from the start
 * to WORKING (attach, firmware read, the first 16 requests, the upload's
 * first and last command, BTstack's init, the versions) takes ~105 lines at
 * log level 1 (~165 with BTstack's log_info lines, bt_demo's build): 200
 * keep it with room for the profiles' lines. 312 lines of 112 bytes:
 * 34.9 KB (it was 256: 28.7 KB).
 * (2026-12-04) The ring 112 -> 600: 800 lines, 89.6 KB. The Dec 4 report
 * lost 412 lines in the middle (the 8BitDo's two rows, the Xbox's LE
 * pairing, why Bluetooth failed at 491 s): a whole session's pairing
 * attempts now fit. Memory only; the file is written at the exit. */
#include "bt_port.h"
#include "bt_port_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define BTL_FIRST 200
#define BTL_RING  600
#define BTL_LINE  112

static char first[BTL_FIRST][BTL_LINE];
static char ring[BTL_RING][BTL_LINE];
static uint32_t count;              /* lines made */
static void (*hook)(const char *line);
static uint32_t (*clock_ms)(void);

void btp_log_setup(uint32_t (*now_ms)(void), void (*line_hook)(const char *))
{
    clock_ms = now_ms;
    hook = line_hook;
}

/* the stop's step markers (bt_port.h bt_port_stop_step) */
static void (*step_hook)(const char *line);
static unsigned step_n;

void btp_log_step_hook(void (*fn)(const char *line))
{
    step_hook = fn;
}

void bt_port_stop_step(const char *what)
{
    if (!what) {
        step_n = 0;
        return;
    }
    bt_port_log("bt stop: step %u: %s", ++step_n, what);
    if (step_hook)
        step_hook(bt_port_log_recent(0));
}

/* the bring-up's markers (r19-bt, the second freeze: a dongle plugged and Bluetooth switched off and on in its
 * start-up): "bt start: step N: <what>", numbered through the run, handed to the same hook */
static unsigned start_n;
void bt_port_start_step(const char *what)
{
    bt_port_log("bt start: step %u: %s", ++start_n, what);
    if (step_hook)
        step_hook(bt_port_log_recent(0));
}

void btp_log_reset(void)
{
    count = 0;
}

void btp_log_line(const char *text)
{
    char *dst = count < BTL_FIRST ? first[count] : ring[(count - BTL_FIRST) % BTL_RING];
    uint32_t t = clock_ms ? clock_ms() : 0;
    size_t n;
    snprintf(dst, BTL_LINE, "[%4lu.%03lu] %s", (unsigned long) (t / 1000), (unsigned long) (t % 1000), text);
    n = strlen(dst);
    while (n && (dst[n - 1] == '\n' || dst[n - 1] == '\r'))
        dst[--n] = 0;
    count++;
    if (hook)
        hook(dst);
}

void btp_log_v(const char *fmt, va_list ap)
{
    char line[BTL_LINE];
    vsnprintf(line, sizeof line, fmt, ap);
    btp_log_line(line);
}

void bt_port_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    btp_log_v(fmt, ap);
    va_end(ap);
}

uint32_t bt_port_log_count(void)
{
    return count;
}

static const char *line_at(uint32_t i)
{
    if (i < BTL_FIRST)
        return first[i];
    return ring[(i - BTL_FIRST) % BTL_RING];
}

/* The oldest line still kept after the first ones. */
static uint32_t ring_start(void)
{
    if (count <= BTL_FIRST + BTL_RING)
        return count < BTL_FIRST ? count : BTL_FIRST;
    return count - BTL_RING;
}

const char *bt_port_log_recent(unsigned back)
{
    uint32_t i;
    if (back >= count)
        return "";
    i = count - 1 - back;
    if (i >= BTL_FIRST && i < ring_start())
        return "";
    return line_at(i);
}

static size_t put(char *buf, size_t size, size_t at, const char *s)
{
    size_t n = strlen(s);
    if (!size || at >= size - 1)
        return at;
    if (n > size - 1 - at)
        n = size - 1 - at;
    memcpy(buf + at, s, n);
    at += n;
    buf[at] = 0;
    return at;
}

size_t bt_port_log_text(char *buf, size_t size)
{
    uint32_t i, start = ring_start(), firsts = count < BTL_FIRST ? count : BTL_FIRST;
    size_t at = 0;
    if (!buf || !size)
        return 0;
    buf[0] = 0;
    for (i = 0; i < firsts; i++) {
        at = put(buf, size, at, first[i]);
        at = put(buf, size, at, "\n");
    }
    if (start > BTL_FIRST) {
        char note[100];
        snprintf(note, sizeof note, "... %lu lines dropped here (only the first %u and the last %u are kept) ...\n",
                 (unsigned long) (start - BTL_FIRST), BTL_FIRST, BTL_RING);
        at = put(buf, size, at, note);
    }
    for (i = start; i < count; i++) {
        at = put(buf, size, at, line_at(i));
        at = put(buf, size, at, "\n");
    }
    return at;
}

int bt_port_log_fwrite(void *file)
{
    FILE *f = file;
    uint32_t i, start = ring_start(), firsts = count < BTL_FIRST ? count : BTL_FIRST;
    int bad = 0;
    if (!f)
        return -1;
    for (i = 0; i < firsts; i++)
        if (fprintf(f, "%s\n", first[i]) < 0)
            bad = 1;
    if (start > BTL_FIRST && fprintf(f, "... %lu lines dropped here (only the first %u and the last %u are kept) ...\n",
                                     (unsigned long) (start - BTL_FIRST), BTL_FIRST, BTL_RING) < 0)
        bad = 1;
    for (i = start; i < count; i++)
        if (fprintf(f, "%s\n", line_at(i)) < 0)
            bad = 1;
    return bad ? -1 : 0;
}

int bt_port_log_save(const char *path)
{
    FILE *f;
    uint32_t i, start = ring_start(), firsts = count < BTL_FIRST ? count : BTL_FIRST;
    int bad = 0;
    if (!path)
        return -1;
    f = fopen(path, "w");
    if (!f)
        return -1;
    for (i = 0; i < firsts; i++)
        if (fprintf(f, "%s\n", first[i]) < 0)
            bad = 1;
    if (start > BTL_FIRST && fprintf(f, "... %lu lines dropped here (only the first %u and the last %u are kept) ...\n",
                                     (unsigned long) (start - BTL_FIRST), BTL_FIRST, BTL_RING) < 0)
        bad = 1;
    for (i = start; i < count; i++)
        if (fprintf(f, "%s\n", line_at(i)) < 0)
            bad = 1;
    if (fclose(f) != 0)
        bad = 1;
    return bad ? -1 : 0;
}
