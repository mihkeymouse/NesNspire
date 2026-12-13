/* nspire-bt: the Realtek chipset's files, heap and printf (see
 * bt_port_realtek_glue.h). MAIN only (BTstack's run loop, the port's poll).
 *
 * The calculator port reads the firmware and config files into RAM in a
 * poll of their own, when a Realtek dongle is ready and before its
 * power-on (btp_fw_load), so the upload itself does no file I/O; the copies
 * go when the chipset is done with them (BTstack frees its file buffer
 * after building the patch: that IS the copy) or at btp_fw_unload(). Names
 * not loaded that way (a Realtek dongle the port's table does not know,
 * or the PC's host port, which never loads) are read from the file system
 * as before. */
#include "bt_port.h"
#include "bt_port_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the ones BTstack's own definitions in the glue make ours */
FILE *bt_port_fw_fopen(const char *name, const char *mode);
int bt_port_fw_fclose(FILE *f);
int bt_port_fw_fseek(FILE *f, long off, int whence);
long bt_port_fw_ftell(FILE *f);
size_t bt_port_fw_fread(void *buf, size_t size, size_t n, FILE *f);
void *bt_port_fw_malloc(size_t n);
void bt_port_fw_free(void *p);
int bt_port_printf(const char *fmt, ...);
uint8_t **bt_port_rtk_patch_buffer(void) __attribute__((weak));

static struct btp_fw_note notes[2];
static unsigned opens;

/* a file in RAM: name as BTstack asks for it ("<dir>/rtl8761bu_fw") */
static struct mfile {
    char name[sizeof notes[0].path];
    uint8_t *data;                  /* NULL: missing or empty (no file I/O for it either) */
    long size, pos;
    uint8_t used, open, lent;
} mf[2];
static unsigned heap_n;             /* the chipset's blocks still allocated */
static uint32_t heap_bytes;

void btp_fw_reset(void)
{
    memset(notes, 0, sizeof notes);
    notes[0].size = notes[1].size = -1;
    opens = 0;
}

const struct btp_fw_note *btp_fw_last(int config)
{
    return &notes[config ? 1 : 0];
}

unsigned btp_fw_opens(void)
{
    return opens;
}

static unsigned file_opens;          /* fopen calls on the file system (btp_fw_file_opens) */
static int kept;                     /* btp_fw_keep: the copies outlive an upload */
void btp_fw_keep(int on) { kept = on; }
unsigned btp_fw_file_opens(void) { return file_opens; }

static FILE *open_any(const char *name, const char *mode, char *path, size_t size)
{
    static const char *const ext[] = { ".bin.tns", ".tns", ".bin", "" };
    unsigned i;
    file_opens++;
    for (i = 0; i < sizeof ext / sizeof ext[0]; i++) {
        FILE *f;
        snprintf(path, size, "%s%s", name, ext[i]);
        f = fopen(path, mode);
        if (f)
            return f;
    }
    return NULL;
}

static long file_size(FILE *f)
{
    long n;
    if (fseek(f, 0, SEEK_END) != 0)
        return -1;
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    return n;
}

/* The port's: both files of a Realtek dongle into RAM (the names BTstack
 * will ask for: "<dir>/<fw>", "<dir>/<config>"), a step a poll: a step
 * opens a file (its size, its buffer) or reads up to max bytes of it, the
 * file kept open between steps. Missing, empty or unreadable: kept as
 * "missing" (the chipset finds no file, with no file I/O then either). */
static struct {
    unsigned k;                     /* the file being read: 0 firmware, 1 config, 2 done */
    FILE *f;
    long pos;
    uint32_t max_step;
    char path[sizeof mf[0].name];
} ld;

void btp_fw_load_begin(const char *dir, const char *fw, const char *config)
{
    btp_fw_unload();
    snprintf(mf[0].name, sizeof mf[0].name, "%s/%s", dir, fw);
    snprintf(mf[1].name, sizeof mf[1].name, "%s/%s", dir, config);
    mf[0].used = mf[1].used = 1;
    ld.k = 0;
    ld.max_step = 0;
}

int btp_fw_load_step(uint32_t max)
{
    struct mfile *m;
    size_t n;
    if (ld.k >= 2)
        return 1;
    m = &mf[ld.k];
    if (!ld.f) {
        long size;
        ld.f = open_any(m->name, "rb", ld.path, sizeof ld.path);
        if (!ld.f) {
            bt_port_log("firmware: %s.bin.tns not found (also tried .tns, .bin, no extension)", m->name);
            ld.k++;
            return ld.k >= 2;
        }
        size = file_size(ld.f);
        m->data = size > 0 ? BTP_MALLOC((size_t) size) : NULL;
        if (m->data)
            btp_mem_note();
        else if (size > 0)
            btp_mem_failed(BTP_MEM_FIRMWARE, (uint32_t) size);
        if (!m->data) {
            bt_port_log(size > 0 ? "firmware: %s (%ld bytes): no memory for it" : "firmware: %s is empty: taken as missing",
                        ld.path, size);
            fclose(ld.f);
            ld.f = NULL;
            ld.k++;
            return ld.k >= 2;
        }
        m->size = size;
        ld.pos = 0;
        return 0;
    }
    n = (size_t) (m->size - ld.pos) < max ? (size_t) (m->size - ld.pos) : max;
    if (fread(m->data + ld.pos, 1, n, ld.f) != n) {
        bt_port_log("firmware: %s could not be read (at %ld of %ld bytes)", ld.path, ld.pos, m->size);
        free(m->data);
        m->data = NULL;
        n = 0;
        ld.pos = m->size;
    }
    if (n > ld.max_step)
        ld.max_step = (uint32_t) n;
    ld.pos += (long) n;
    if (ld.pos >= m->size) {
        fclose(ld.f);
        ld.f = NULL;
        if (m->data)
            bt_port_log("firmware: read %s: %ld bytes", ld.path, m->size);
        ld.k++;
    }
    return ld.k >= 2;
}

uint32_t btp_fw_max_step(void)
{
    return ld.max_step;
}

/* The copies freed (the upload is over, or never needed them). */
void btp_fw_unload(void)
{
    unsigned k;
    if (ld.f) {                     /* a read under way: given up */
        fclose(ld.f);
        ld.f = NULL;
    }
    ld.k = 2;
    for (k = 0; k < 2; k++) {
        free(mf[k].data);
        memset(&mf[k], 0, sizeof mf[k]);
    }
}

uint32_t btp_fw_ram(void)
{
    return (uint32_t) ((mf[0].data ? mf[0].size : 0) + (mf[1].data ? mf[1].size : 0));
}

/* What an upload cut short left (its patch buffer): freed and cleared
 * (BTstack asserts it is NULL at the next upload). Bytes freed. */
uint32_t btp_fw_drop_leftover(void)
{
    uint8_t **pb = bt_port_rtk_patch_buffer ? bt_port_rtk_patch_buffer() : NULL;
    uint32_t n = heap_bytes;
    if (!pb || !*pb)
        return 0;
    bt_port_fw_free(*pb);
    *pb = NULL;
    return n - heap_bytes;
}

unsigned btp_fw_heap_blocks(void)
{
    return heap_n;
}

uint32_t btp_fw_heap_bytes(void)
{
    return heap_bytes;
}

static struct mfile *ours(FILE *f)
{
    struct mfile *m = (struct mfile *) (void *) f;
    return m >= mf && m < mf + 2 ? m : NULL;
}

FILE *bt_port_fw_fopen(const char *name, const char *mode)
{
    char path[sizeof notes[0].path];
    struct btp_fw_note *n;
    unsigned k;
    FILE *f;
    if (!name)
        return NULL;
    n = strstr(name, "_config") ? &notes[1] : &notes[0];
    opens++;
    for (k = 0; k < 2; k++)
        if (mf[k].used && !strcmp(mf[k].name, name)) {
            struct mfile *m = &mf[k];
            snprintf(n->path, sizeof n->path, "%s.bin.tns", name);
            n->size = m->data ? m->size : -1;
            if (!m->data)
                return NULL;        /* missing or empty: no file I/O now */
            m->pos = 0;
            m->open = 1;
            m->lent = 0;
            bt_port_log("firmware: %s from RAM (%ld bytes)", name, m->size);
            return (FILE *) (void *) m;
        }
    /* not read before the power-on: from the file system (the PC; a
     * Realtek dongle the port's table does not know) */
    f = open_any(name, mode, path, sizeof path);
    if (!f) {
        snprintf(n->path, sizeof n->path, "%s.bin.tns", name);
        n->size = -1;
        bt_port_log("firmware: %s not found (also tried .tns, .bin, no extension)", n->path);
        return NULL;
    }
    snprintf(n->path, sizeof n->path, "%s", path);
    n->size = file_size(f);
    if (n->size <= 0) {
        bt_port_log("firmware: %s is empty: taken as missing", path);
        fclose(f);                  /* (BTstack would leave a 0-byte file open) */
        n->size = -1;
        return NULL;
    }
    bt_port_log("firmware: reading %s (%ld bytes)", n->path, n->size);
    return f;
}

int bt_port_fw_fclose(FILE *f)
{
    struct mfile *m = ours(f);
    if (m) {
        m->open = 0;
        return 0;
    }
    return f ? fclose(f) : 0;       /* BTstack closes a file it never opened */
}

int bt_port_fw_fseek(FILE *f, long off, int whence)
{
    struct mfile *m = ours(f);
    long at;
    if (!m)
        return fseek(f, off, whence);
    at = whence == SEEK_SET ? off : whence == SEEK_CUR ? m->pos + off : m->size + off;
    if (at < 0 || at > m->size)
        return -1;
    m->pos = at;
    return 0;
}

long bt_port_fw_ftell(FILE *f)
{
    struct mfile *m = ours(f);
    return m ? m->pos : ftell(f);
}

size_t bt_port_fw_fread(void *buf, size_t size, size_t n, FILE *f)
{
    struct mfile *m = ours(f);
    size_t want, have;
    if (!m)
        return fread(buf, size, n, f);
    if (!size || !n || !m->data)
        return 0;
    have = (size_t) (m->size - m->pos);
    want = size * n <= have ? size * n : have - have % size;
    if (buf != m->data + m->pos)    /* (the buffer lent is the copy itself) */
        memcpy(buf, m->data + m->pos, want);
    m->pos += (long) want;
    return want / size;
}

/* A few small blocks for when the heap says no: BTstack's Realtek code
 * writes through its patch_node malloc (16 bytes) without a NULL check
 * (btstack_chipset_realtek.c:635, the new firmware format's path): such a
 * small request never gets NULL (the failure is still counted, and the port
 * gives the dongle up at its next poll). */
#define RESERVE_N    8
#define RESERVE_SIZE 48
static union { uint8_t b[RESERVE_SIZE]; size_t align; } reserve[RESERVE_N];
static uint8_t reserve_used[RESERVE_N];

static void *reserve_take(void)
{
    unsigned k;
    for (k = 0; k < RESERVE_N; k++)
        if (!reserve_used[k]) {
            reserve_used[k] = 1;
            return reserve[k].b;
        }
    return NULL;
}

static int reserve_give(void *p)
{
    unsigned k;
    for (k = 0; k < RESERVE_N; k++)
        if (p == reserve[k].b) {
            reserve_used[k] = 0;
            return 1;
        }
    return 0;
}

/* The chipset's heap. Its malloc for a whole file it has just opened (from
 * RAM) and will read gets the copy itself. */
void *bt_port_fw_malloc(size_t n)
{
    unsigned k;
    size_t *p;
    for (k = 0; k < 2; k++) {
        struct mfile *m = &mf[k];
        if (m->open && !m->lent && m->data && !m->pos && (size_t) m->size == n) {
            m->lent = 1;
            return m->data;
        }
    }
    p = BTP_MALLOC(n + sizeof(size_t) * 2);  /* (8 bytes in front: its size, aligned) */
    if (!p) {
        btp_mem_failed(BTP_MEM_PATCH, (uint32_t) n);
        return n <= RESERVE_SIZE ? reserve_take() : NULL;
    }
    p[0] = n;
    heap_n++;
    heap_bytes += (uint32_t) n;
    btp_mem_note();
    return p + 2;
}

void bt_port_fw_free(void *p)
{
    unsigned k;
    size_t *q;
    if (!p || reserve_give(p))
        return;
    for (k = 0; k < 2; k++)
        if (mf[k].data == p) {
            /* the chipset is done with the file: the copy goes now, unless it is kept for the next upload
             * (BTstack's Realtek code only reads it: the patch is built in a buffer of its own) */
            if (!kept) {
                free(mf[k].data);
                mf[k].data = NULL;
            }
            mf[k].lent = 0;
            return;
        }
    q = (size_t *) p - 2;
    heap_n--;
    heap_bytes -= (uint32_t) q[0];
    free(q);
}

int bt_port_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    btp_log_v(fmt, ap);
    va_end(ap);
    return 0;
}
