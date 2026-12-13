/* nspire-bt: BTstack's TLV store kept in RAM; its file is written only by
 * btp_tlv_save() (bt_port_flush, the stop), never in the middle of a game's
 * frame. Link keys (btstack_link_key_db_tlv), the profiles' own records.
 *
 * RAM: one arena of entries {tag u32, len u16, 2 spare, value, padded to 4}.
 * File: "NBTK", version u16, 0 u16, bytes u32, the arena's bytes, CRC-32 of
 * all before it (little endian). A file that does not check out is ignored
 * (logged).
 *
 * The save, safe at every step against a reset (the calculator's file
 * system renames onto no existing name, so the old file goes first): the
 * store is written whole to <name>.new.tns and closed, the old file
 * removed, the new one renamed in place. A rename that fails: the file is
 * written in place while the whole .new.tns stays beside it, removed only
 * once that write is closed. The load reads both: a whole .new.tns is the
 * newer and wins (a save cut after its write: the old file still there, or
 * removed, or damaged) and is put in place; a .new.tns that does not check
 * out (a save cut in its write) is removed and the file read. */
#include "bt_port_internal.h"

#include <stdio.h>
#include <string.h>

#include "btstack_tlv.h"

#ifndef BTP_TLV_ARENA
#define BTP_TLV_ARENA 8192u
#endif
#define BTP_TLV_VALUE_MAX 1024u
#define ENTRY_HDR 8u

static uint8_t arena[BTP_TLV_ARENA] __attribute__((aligned(4)));
static uint32_t used;
static int dirty;

static uint32_t rd32(const uint8_t *p) { return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t) v; p[1] = (uint8_t) (v >> 8); p[2] = (uint8_t) (v >> 16); p[3] = (uint8_t) (v >> 24); }
static uint32_t entry_size(uint32_t len) { return (ENTRY_HDR + len + 3u) & ~3u; }

static uint32_t crc32_update(uint32_t crc, const uint8_t *p, uint32_t n)
{
    uint32_t i;
    int k;
    crc = ~crc;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* Offset of tag's entry, or -1. */
static int32_t find(uint32_t tag)
{
    uint32_t at = 0;
    while (at + ENTRY_HDR <= used) {
        uint32_t len = (uint32_t) (arena[at + 4] | arena[at + 5] << 8);
        if (rd32(arena + at) == tag)
            return (int32_t) at;
        at += entry_size(len);
    }
    return -1;
}

static void remove_at(uint32_t at)
{
    uint32_t len = (uint32_t) (arena[at + 4] | arena[at + 5] << 8), sz = entry_size(len);
    memmove(arena + at, arena + at + sz, used - at - sz);
    used -= sz;
}

static int t_get(void *context, uint32_t tag, uint8_t *buffer, uint32_t size)
{
    int32_t at = find(tag);
    uint32_t len;
    (void) context;
    if (at < 0)
        return 0;
    len = (uint32_t) (arena[at + 4] | arena[at + 5] << 8);
    if (!buffer)
        return (int) len;
    if (len > size)
        len = size;
    memcpy(buffer, arena + at + ENTRY_HDR, len);
    return (int) len;
}

static int t_store(void *context, uint32_t tag, const uint8_t *data, uint32_t size)
{
    int32_t at = find(tag);
    (void) context;
    if (size > BTP_TLV_VALUE_MAX || (size && !data))
        return 1;
    if (at >= 0) {
        uint32_t len = (uint32_t) (arena[at + 4] | arena[at + 5] << 8);
        if (len == size && !memcmp(arena + at + ENTRY_HDR, data, size))
            return 0;               /* the same: nothing to write later */
        remove_at((uint32_t) at);
    }
    if (used + entry_size(size) > BTP_TLV_ARENA) {
        dirty = 1;                  /* the old value is gone: the file must follow */
        if (btp_tlv_on_dirty)
            btp_tlv_on_dirty();
        return 1;
    }
    wr32(arena + used, tag);
    arena[used + 4] = (uint8_t) size;
    arena[used + 5] = (uint8_t) (size >> 8);
    arena[used + 6] = arena[used + 7] = 0;
    if (size)
        memcpy(arena + used + ENTRY_HDR, data, size);
    used += entry_size(size);
    dirty = 1;
    if (btp_tlv_on_dirty)
        btp_tlv_on_dirty();
    return 0;
}

static void t_delete(void *context, uint32_t tag)
{
    int32_t at = find(tag);
    (void) context;
    if (at < 0)
        return;
    remove_at((uint32_t) at);
    dirty = 1;
    if (btp_tlv_on_dirty)
        btp_tlv_on_dirty();
}

static const btstack_tlv_t tlv = { &t_get, &t_store, &t_delete };

void (*btp_tlv_on_dirty)(void);

void btp_tlv_init(void)
{
    used = 0;
    dirty = 0;
}

int btp_tlv_dirty(void) { return dirty; }
unsigned btp_tlv_entries(void)
{
    uint32_t at = 0;
    unsigned n = 0;
    while (at + ENTRY_HDR <= used) {
        at += entry_size((uint32_t) (arena[at + 4] | arena[at + 5] << 8));
        n++;
    }
    return n;
}
unsigned btp_tlv_bytes(void) { return used; }
const void *btp_tlv_impl(void) { return &tlv; }
void *btp_tlv_context(void) { return NULL; }

static void new_name(char *out, size_t size, const char *path)
{
    size_t pl = strlen(path);
    /* "<name>.new.tns" next to it ("x.dat.tns" -> "x.dat.new.tns") */
    if (pl > 4 && !strcmp(path + pl - 4, ".tns"))
        snprintf(out, size, "%.*s.new.tns", (int) (pl - 4), path);
    else
        snprintf(out, size, "%s.new", path);
}

/* one file read and checked into buf: the arena's length, 0 no file, < 0 damaged */
static int32_t read_checked(const char *path, uint8_t *buf, size_t size)
{
    FILE *f;
    size_t n;
    uint32_t len, at;
    if (!(f = fopen(path, "rb")))
        return 0;
    n = fread(buf, 1, size, f);
    fclose(f);
    if (n < 16 || memcmp(buf, "NBTK", 4) || buf[4] != 1 || buf[5] != 0)
        return -1;
    len = rd32(buf + 8);
    if (len > BTP_TLV_ARENA || n != 12u + len + 4u || rd32(buf + 12 + len) != crc32_update(0, buf, 12 + len))
        return -2;
    /* the entries must walk exactly to the end */
    for (at = 0; at + ENTRY_HDR <= len;)
        at += entry_size((uint32_t) (buf[12 + at + 4] | buf[12 + at + 5] << 8));
    if (at != len)
        return -3;
    return (int32_t) len + 1;               /* (+1: an empty store is a file too) */
}

static int write_file(const char *path, const uint8_t *hdr, const uint8_t *crc)
{
    FILE *f = fopen(path, "wb");
    int bad = 0;
    if (!f)
        return -1;
    if (fwrite(hdr, 1, 12, f) != 12 || (used && fwrite(arena, 1, used, f) != used) || fwrite(crc, 1, 4, f) != 4)
        bad = 1;
    if (fclose(f) != 0)
        bad = 1;
    return bad ? -1 : 0;
}

static void file_parts(uint8_t *hdr, uint8_t *crc)
{
    uint32_t c;
    memcpy(hdr, "NBTK", 4);
    hdr[4] = 1;
    hdr[5] = hdr[6] = hdr[7] = 0;
    wr32(hdr + 8, used);
    c = crc32_update(0, hdr, 12);
    c = crc32_update(c, arena, used);
    wr32(crc, c);
}

/* the whole .new.tns given the file's name: renamed (the old one removed first), or, when the rename
 * fails, the store written in place and the .new.tns removed only after */
static int put_in_place(const char *tmp, const char *path)
{
    uint8_t hdr[12], crc[4];
    remove(path);
    if (btp_tlv_rename(tmp, path) == 0)
        return 0;
    file_parts(hdr, crc);
    if (write_file(path, hdr, crc) != 0)
        return -1;                          /* (the .new.tns kept: the next load takes it) */
    remove(tmp);
    return 0;
}

int btp_tlv_load(const char *path)
{
    static uint8_t buf[BTP_TLV_ARENA + 16];
    char tmp[200];
    int32_t r;
    if (!path)
        return 0;
    new_name(tmp, sizeof tmp, path);
    r = read_checked(tmp, buf, sizeof buf);
    if (r > 0) {                            /* a save cut after its new file was whole: it is the newer */
        memcpy(arena, buf + 12, (size_t) r - 1);
        used = (uint32_t) r - 1;
        dirty = 0;
        if (put_in_place(tmp, path) != 0)
            dirty = 1;                      /* (in place at the next flush) */
        return (int) btp_tlv_entries();
    }
    if (r < 0)
        remove(tmp);                        /* (a save cut in its write: the old file stands) */
    r = read_checked(path, buf, sizeof buf);
    if (r <= 0)
        return (int) r;
    memcpy(arena, buf + 12, (size_t) r - 1);
    used = (uint32_t) r - 1;
    dirty = 0;
    return (int) btp_tlv_entries();
}

/* (tests) a reset at a step of the save: nonzero stops it there, as a reset would (1 the new file
 * closed, 2 the old one removed, 3 renamed, 4 about to write the file in place); the rename used */
int (*btp_tlv_cut_hook)(int step);
int (*btp_tlv_rename)(const char *from, const char *to) = rename;
#define CUT(n) do { if (btp_tlv_cut_hook && btp_tlv_cut_hook(n)) return -9; } while (0)

int btp_tlv_save(const char *path)
{
    char tmp[200];
    uint8_t hdr[12], crc[4];
    if (!path)
        return -1;
    new_name(tmp, sizeof tmp, path);
    file_parts(hdr, crc);
    if (write_file(tmp, hdr, crc) != 0) {
        remove(tmp);                        /* (the old file stands) */
        return -3;
    }
    CUT(1);
    remove(path);
    CUT(2);
    if (btp_tlv_rename(tmp, path) != 0) {
        /* no rename: written in place, the whole new file kept beside it until that write is closed (a
         * reset in it: the load takes the new file) */
        CUT(4);
        if (write_file(path, hdr, crc) != 0)
            return -5;
        remove(tmp);
    } else
        CUT(3);
    dirty = 0;
    return 0;
}
