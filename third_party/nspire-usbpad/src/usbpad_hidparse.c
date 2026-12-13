/* HID report-descriptor parser, see usbpad_hidparse.h for the rules.
 * Item format: HID 1.11 6.2.2.2 (short: prefix bSize = p & 3 with 3 meaning
 * 4 bytes, bType = (p >> 2) & 3, bTag = p >> 4) and 6.2.2.3 (long: 0xFE,
 * bDataSize, bLongItemTag, data). Tag numbers: 6.2.2.4, 6.2.2.7, 6.2.2.8.
 * The error limits and the Logical Maximum sign rule follow Linux
 * drivers/hid/hid-core.c (hid_parser_global/local/main), as recalled; that
 * file is not in the local Linux excerpts, so line numbers are not cited. */
#include <string.h>
#include "usbpad_internal.h"
#include "usbpad_hidparse.h"

USBPAD_STATIC_ASSERT(USBPAD_HID_MAX_BITS >= 8 * USBPAD_REPORT_MAX, hid_max_bits);

enum { TYPE_MAIN = 0, TYPE_GLOBAL = 1, TYPE_LOCAL = 2 };
#define MAX_RSIZE  256u             /* Linux: "invalid report_size" above this */
#define MAX_RCOUNT 12288u           /* Linux HID_MAX_USAGES */
#define OFF_CAP    0x10000000u      /* bit offsets saturate here (never reported) */

uint32_t usbpad_hid_get(const uint8_t *p, unsigned pos, unsigned size)
{
    uint32_t v = 0;
    unsigned got = 0;
    while (got < size) {                    /* at most 5 bytes for 32 bits */
        unsigned b = pos + got, sh = b & 7, take = 8 - sh;
        if (take > size - got)
            take = size - got;
        v |= (uint32_t) ((p[b >> 3] >> sh) & ((1u << take) - 1)) << got;
        got += take;
    }
    return v;
}

int32_t usbpad_hid_sext(uint32_t v, unsigned size)
{
    if (size > 0 && size < 32 && (v & (1u << (size - 1))))
        v |= ~0u << size;
    return (int32_t) v;                     /* gcc: two's complement wrap */
}

static int32_t lmax_of(const struct usbpad_hid_globals *g)
{
    if (g->lmin < 0)
        return usbpad_hid_sext(g->lmax_raw, 8u * g->lmax_size);
    return g->lmax_raw > 0x7FFFFFFFu ? 0x7FFFFFFF : (int32_t) g->lmax_raw;
}

/* Append usages first..(first's page):last, merging with the previous run
 * when it continues it (so "Usage (Button 1), Usage (Button 2), ..." costs
 * one run). */
static void add_run(struct usbpad_hid_parser *w, uint32_t first, unsigned last, int ext)
{
    if (w->delim_sets > 1)                  /* alternative usage sets: ignored */
        return;
    if (w->nrun) {
        unsigned i = w->nrun - 1;
        if (w->run[i].ext == ext && (w->run[i].first >> 16) == (first >> 16) &&
            (first & 0xFFFF) == w->run[i].last + 1u) {
            w->run[i].last = (uint16_t) last;
            return;
        }
    }
    if (w->nrun == USBPAD_HID_RANGES)
        return;
    w->run[w->nrun].first = first;
    w->run[w->nrun].last = (uint16_t) last;
    w->run[w->nrun].ext = (uint8_t) ext;
    w->nrun++;
}

/* Short usages declared before the last Usage Page change take that page
 * (walk back until one already has it), extended ones keep theirs. */
static void fix_pages(struct usbpad_hid_parser *w)
{
    uint32_t page = (w->g.page & 0xFFFF) << 16;
    unsigned i = w->nrun;
    while (i--) {
        if (w->run[i].ext)
            continue;
        if ((w->run[i].first & 0xFFFF0000u) == page)
            break;
        w->run[i].first = page | (w->run[i].first & 0xFFFF);
    }
}

static uint32_t run_end(const struct usbpad_hid_parser *w, unsigned i)
{
    return (w->run[i].first & 0xFFFF0000u) | w->run[i].last;
}

/* Usage of control k of a Variable item (nrun > 0). */
static uint32_t usage_at(const struct usbpad_hid_parser *w, uint32_t k)
{
    unsigned i;
    for (i = 0; i < w->nrun; i++) {
        uint32_t n = (uint32_t) w->run[i].last - (w->run[i].first & 0xFFFF) + 1;
        if (k < n)
            return w->run[i].first + k;
        k -= n;
    }
    return run_end(w, w->nrun - 1);         /* the last usage repeats */
}

static uint32_t *offset_of(struct usbpad_hid_parser *w, uint8_t rid)
{
    unsigned i;
    for (i = 0; i < w->nids; i++)
        if (w->ids[i] == rid)
            return &w->bits[i];
    if (w->nids == USBPAD_HID_IDS)
        return NULL;
    w->ids[w->nids] = rid;
    w->bits[w->nids] = 0;
    return &w->bits[w->nids++];
}

static void input(struct usbpad_hid_parser *w, uint32_t data, usbpad_hid_fn fn, void *ctx)
{
    uint32_t *off = offset_of(w, w->g.rid);
    uint32_t pos, size = w->g.rsize, count = w->g.rcount, k;
    struct usbpad_hid_field f;

    if (w->g.rid)
        w->numbered = 1;
    if (!off)
        return;
    pos = *off;
    *off = pos + size * count;              /* <= 256 * 12288 per item */
    if (*off > OFF_CAP)
        *off = OFF_CAP;
    if ((data & USBPAD_HID_CONST) || !w->nrun || !fn || size == 0 || size > 32 ||
        count == 0 || pos + size > USBPAD_HID_MAX_BITS)
        return;

    memset(&f, 0, sizeof f);
    f.lmin = w->g.lmin;
    f.lmax = lmax_of(&w->g);
    f.flags = (uint16_t) (data & 0x1FF);
    f.size = (uint8_t) size;
    f.report_id = w->g.rid;
    f.in_app = w->in_app;
    f.app = w->in_app ? w->app : 0;
    f.app_index = (uint8_t) (w->in_app ? (w->napps > 256 ? 255 : w->napps - 1) : 0);

    if (data & USBPAD_HID_VAR) {
        for (k = 0; k < count && pos + k * size + size <= USBPAD_HID_MAX_BITS; k++) {
            f.usage = f.usage_last = usage_at(w, k);
            f.bitpos = (uint16_t) (pos + k * size);
            f.count = 1;
            fn(ctx, &f);
        }
        return;
    }
    /* Array: each control holds an index into the usage list. */
    f.usage = w->run[0].first;
    f.usage_last = run_end(w, w->nrun - 1);
    for (k = 1; k < w->nrun; k++)
        if (w->run[k].first != run_end(w, k - 1) + 1)
            f.flags |= USBPAD_HID_LIST;
    k = (USBPAD_HID_MAX_BITS - pos) / size;
    f.count = (uint16_t) (count < k ? count : k);
    f.bitpos = (uint16_t) pos;
    fn(ctx, &f);
}

static void clear_locals(struct usbpad_hid_parser *w)
{
    w->nrun = 0;
    w->umin = 0;
    w->umin_set = w->delim_open = w->delim_sets = 0;
}

int usbpad_hid_parse(struct usbpad_hid_parser *w, const uint8_t *d, unsigned len,
                     usbpad_hid_fn fn, void *ctx)
{
    unsigned i = 0;

    memset(w, 0, sizeof *w);
    if (!d)
        len = 0;
    while (i < len) {
        unsigned p = d[i], size = (p & 3) == 3 ? 4 : p & 3, k;
        uint32_t u = 0;

        if (p == 0xFE) {                    /* long item: skipped */
            if (i + 1 >= len)
                break;
            i += 3u + d[i + 1];
            continue;
        }
        if (i + 1 + size > len)
            break;                          /* truncated last item: stop here */
        for (k = 0; k < size; k++)
            u |= (uint32_t) d[i + 1 + k] << (8 * k);
        i += 1 + size;

        switch ((p >> 2) & 3) {
        case TYPE_MAIN:
            fix_pages(w);
            switch (p >> 4) {
            case 0x8:                       /* Input */
                input(w, u, fn, ctx);
                break;
            case 0xA:                       /* Collection: data = type, 1 = Application */
                if (u == 1 && !w->in_app) {
                    w->in_app = 1;
                    w->app = w->nrun ? w->run[0].first : 0;
                    w->app_depth = w->depth;
                    w->napps++;
                }
                w->depth++;
                break;
            case 0xC:                       /* End Collection */
                if (w->depth) {
                    w->depth--;
                    if (w->in_app && w->depth == w->app_depth)
                        w->in_app = 0;
                }
                break;
            default:                        /* Output, Feature: own offsets, unused */
                break;
            }
            clear_locals(w);
            break;

        case TYPE_GLOBAL:
            switch (p >> 4) {
            case 0x0: w->g.page = u & 0xFFFF; break;
            case 0x1: w->g.lmin = usbpad_hid_sext(u, 8 * size); break;
            case 0x2: w->g.lmax_raw = u; w->g.lmax_size = (uint8_t) size; break;
            case 0x7:
                if (u > MAX_RSIZE)
                    return USBPAD_EINVAL;
                w->g.rsize = u;
                break;
            case 0x8:
                if (u == 0 || u > 255)
                    return USBPAD_EINVAL;
                w->g.rid = (uint8_t) u;
                break;
            case 0x9:
                if (u > MAX_RCOUNT)
                    return USBPAD_EINVAL;
                w->g.rcount = u;
                break;
            case 0xA:                       /* Push */
                if (w->sp == USBPAD_HID_STACK)
                    return USBPAD_EINVAL;
                w->stack[w->sp++] = w->g;
                break;
            case 0xB:                       /* Pop */
                if (w->sp == 0)
                    return USBPAD_EINVAL;
                w->g = w->stack[--w->sp];
                break;
            default:                        /* physical range, units: unused */
                break;
            }
            break;

        case TYPE_LOCAL:
            switch (p >> 4) {
            case 0x0:                       /* Usage */
                if (size == 4)
                    add_run(w, u, u & 0xFFFF, 1);
                else
                    add_run(w, (w->g.page & 0xFFFF) << 16 | (u & 0xFFFF), u & 0xFFFF, 0);
                break;
            case 0x1:                       /* Usage Minimum */
                w->umin = u;
                w->umin_set = 1;
                break;
            case 0x2: {                     /* Usage Maximum: the page comes from it */
                uint32_t page = size == 4 ? u >> 16 : (w->g.page & 0xFFFF);
                unsigned lo = w->umin_set ? (w->umin & 0xFFFF) : 0, hi = u & 0xFFFF;
                if (hi >= lo)
                    add_run(w, page << 16 | lo, hi, size == 4);
                break;
            }
            case 0xA:                       /* Delimiter: 1 opens a set, 0 closes */
                if (u && !w->delim_open) {
                    w->delim_open = 1;
                    w->delim_sets++;
                } else if (!u) {
                    w->delim_open = 0;
                }
                break;
            default:                        /* designators, strings: unused */
                break;
            }
            break;

        default:                            /* reserved short items */
            break;
        }
    }
    return w->numbered ? USBPAD_HID_NUMBERED : 0;
}
