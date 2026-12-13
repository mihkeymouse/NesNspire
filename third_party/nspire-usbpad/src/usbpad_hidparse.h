/* HID report-descriptor parser (HID 1.11 6.2.2, usb.org hid1_11.pdf).
 *
 * Pure code over a byte buffer: no OS calls, no globals, no allocation, so
 * the generic HID class runs it from start() in the USB task and tests feed
 * it corpus vectors. It walks the item stream once and calls fn() for every
 * Input control that carries data; the caller keeps what it wants.
 *
 * Handled: short items (0/1/2/4 data bytes), long items (skipped); globals
 * (Usage Page, Logical Min/Max, Report Size/Count/ID, Push/Pop); locals
 * (Usage, Usage Min/Max, extended 4-byte usages, Delimiter); mains (Input,
 * Output, Feature, Collection, End Collection; locals reset after each).
 * Rules worth knowing (each checked in tests/hidparse_test.c):
 *   - Bit offsets are kept per input report ID; Output/Feature items do not
 *     move them. Positions are relative to the report payload, i.e. after
 *     the report ID byte when the descriptor uses IDs.
 *   - Usages go to the controls of a Variable item in order; when there are
 *     fewer usages than Report Count, the last one repeats ("the third usage
 *     would also be assigned to the fourth and fifth controls", 6.2.2.8).
 *     Duplicate usages are all reported; the class decodes them in report
 *     order, so the last one wins (needed for DragonRise 0079:0011).
 *   - A short (1-2 byte) usage takes the Usage Page in effect at the main
 *     item when the page changed after it (6.2.2.8 remarks; same back-walk as
 *     Linux hid-core.c hid_concatenate_last_usage_page). Extended usages keep
 *     their own page.
 *   - Logical Minimum is sign-extended from its data size. Logical Maximum
 *     is sign-extended only when Logical Minimum is negative, else read
 *     unsigned (so "25 FF" after "15 00" is 255, as in Linux hid-core.c);
 *     the choice is made at the main item, so the order of the two does not
 *     matter. Unsigned values above INT32_MAX are clamped to INT32_MAX.
 *   - Constant items and items without any usage only advance the offset
 *     (Linux hid-input ignores both). Report Size 0 or Count 0: nothing.
 *   - Only the first set of a Delimiter-ed usage group is used (as Linux).
 *   - Errors (USBPAD_EINVAL): Push deeper than USBPAD_HID_STACK, Pop with
 *     nothing pushed, Report ID 0 or > 255, Report Size > 256 or Report Count
 *     > 12288 (Linux's limits). A truncated last item ends the parse
 *     normally (a descriptor cut at the 1 KB fetch limit keeps what was
 *     whole). Unbalanced End Collection and unknown tags are ignored.
 */
#ifndef USBPAD_HIDPARSE_H
#define USBPAD_HIDPARSE_H

#include <stdint.h>

/* (page << 16) | id */
#define USBPAD_HID_USAGE(page, id) (((uint32_t) (page) << 16) | (uint32_t) (id))

/* Input item data bits (HID 1.11 6.2.2.5) as passed in field->flags. */
#define USBPAD_HID_CONST   0x0001u
#define USBPAD_HID_VAR     0x0002u
#define USBPAD_HID_REL     0x0004u
#define USBPAD_HID_NULL    0x0040u     /* Null State: out-of-range = no value */
#define USBPAD_HID_LIST    0x8000u     /* array whose usages are not one contiguous
                                          run: usage_last is meaningless */

/* Controls are reported only while they end within this many payload bits
 * (a report longer than USBPAD_REPORT_MAX bytes is cut by the core anyway). */
#define USBPAD_HID_MAX_BITS 512u

struct usbpad_hid_field {
    uint32_t usage;           /* Variable: this control's usage. Array: usage of
                                 logical_min (first of the usage list) */
    uint32_t usage_last;      /* Array: last usage of the list (see _LIST);
                                 Variable: = usage */
    uint32_t app;             /* usage of the outermost Application collection
                                 around it; 0 outside any (or if it had none) */
    int32_t  lmin, lmax;      /* logical range, sign rules above */
    uint16_t bitpos;          /* first bit, LSB-first, in the report payload */
    uint16_t count;           /* 1 for a Variable control; Report Count (cut to
                                 what fits USBPAD_HID_MAX_BITS) for an Array */
    uint16_t flags;           /* USBPAD_HID_* (Input item bits 0..8 + _LIST) */
    uint8_t  size;            /* bits per control, 1..32 (wider: not reported) */
    uint8_t  report_id;       /* 0 = no Report ID in effect */
    uint8_t  app_index;       /* 0-based ordinal of that Application collection */
    uint8_t  in_app;          /* 1 when inside an Application collection */
};

typedef void (*usbpad_hid_fn)(void *ctx, const struct usbpad_hid_field *f);

/* Workspace (about 400 bytes). Callers in the USB task keep it in static
 * storage rather than on the OS task's stack, whose size is unknown. */
#define USBPAD_HID_STACK  4         /* Push depth (as Linux HID_GLOBAL_STACK_SIZE) */
#define USBPAD_HID_RANGES 16        /* usage runs per main item; more are dropped
                                       (adjacent usages merge into one run) */
#define USBPAD_HID_IDS    16        /* distinct input report IDs tracked; controls
                                       in further IDs are not reported */
struct usbpad_hid_globals {
    uint32_t page;
    int32_t  lmin;
    uint32_t lmax_raw;              /* resolved at the main item, see above */
    uint32_t rsize, rcount;
    uint8_t  lmax_size, rid;
};
struct usbpad_hid_parser {
    struct usbpad_hid_globals g, stack[USBPAD_HID_STACK];
    unsigned sp;
    struct { uint32_t first; uint16_t last; uint8_t ext; } run[USBPAD_HID_RANGES];
    unsigned nrun;
    uint32_t umin;                  /* pending Usage Minimum */
    uint8_t  umin_set, delim_open, delim_sets;
    uint8_t  ids[USBPAD_HID_IDS];
    uint32_t bits[USBPAD_HID_IDS];  /* input bit offset per report ID */
    unsigned nids;
    unsigned depth, app_depth, napps;
    uint32_t app;
    uint8_t  in_app, numbered;
};

#define USBPAD_HID_NUMBERED 1       /* result bit: input reports start with an ID byte */

/* Parse d[0..len). Calls fn(ctx, field) for each data control of every
 * Input item, in descriptor order (fn may be NULL). Returns
 * USBPAD_HID_NUMBERED or 0, or USBPAD_EINVAL (fields reported before the
 * error stay reported; the caller should drop them). */
int usbpad_hid_parse(struct usbpad_hid_parser *ws, const uint8_t *d, unsigned len,
                     usbpad_hid_fn fn, void *ctx);

/* Report helpers (pure): bits pos..pos+size-1 of p, LSB first (size 1..32;
 * the caller checks they lie inside the report), and two's-complement sign
 * extension of a size-bit value (used when the field's lmin < 0). */
uint32_t usbpad_hid_get(const uint8_t *p, unsigned pos, unsigned size);
int32_t  usbpad_hid_sext(uint32_t v, unsigned size);

#endif
