/* Generic HID gamepads and joysticks (interface class 3), driven by their
 * report descriptor (usbpad_hidparse.c).
 *
 * start() (USB task): GET_DESCRIPTOR(Report) (HID 1.11 7.1.1: 81 06 00 22,
 * wIndex = interface), the DragonRise 0079:0011 fix, parse, then SET_IDLE(0)
 * (7.2.4: 21 0A 0000, "report only on change"; a STALL is ignored, as Linux
 * usbhid/hid-core.c:1060 ignores it). Never SET_PROTOCOL: a device comes up
 * in report protocol, and boot protocol exists only for keyboards and mice
 * (7.2.5, appendix B).
 * The descriptor is read before SET_IDLE (Linux sends SET_IDLE first,
 * hid-core.c:1060-1063) so that a HID device we decline (keyboard, UPS, ...)
 * is left untouched; that order difference is UNVERIFIED on real pads.
 *
 * Accepted: input controls inside the FIRST top-level Application
 * collection whose usage is Generic Desktop Joystick (04), Gamepad (05) or
 * Multi-axis Controller (08) (HUT 1.6 4.1). A device without one is
 * declined silently (USBPAD_ENOTSUP); one with such a collection but no
 * control we understand fails (an "unsupported" toast). Two-pad adapters
 * that put both pads on one interface (one collection per report ID) give
 * only the first pad: the core has one player per interface.
 *
 * Mapping (report() is pure; state lives in drv->priv):
 *   X/Y -> left stick. Z+Rz present -> right stick, and Rx/Ry are analog
 *   triggers (DS4 / most PC pads); else Rx+Ry present -> right stick. A lone
 *   Z or Rz (joystick twist, or a combined Xbox-style trigger axis that
 *   rests at 50%) is ignored. Simulation Brake / Accelerator -> L / R
 *   trigger (and then Rx/Ry are not triggers). An analog trigger reads 0
 *   until it has once been seen released (<= 12%): an axis we guessed wrong
 *   that rests at its centre then cannot hold L2/R2 down.
 *   Hat switch -> D-pad, (v - min) * 8 / positions, out of range = centre
 *   (Linux hid-input.c:1604-1611). GD D-pad Up/Down/Right/Left (90..93),
 *   GD Start/Select (3D/3E), GD System Main Menu (85), Consumer AC Home
 *   (223) / AC Back (224) / Menu (40) -> the obvious bits.
 *   Button n (1..32) -> raw bit n-1, and buttons 1..14 -> the table below.
 *   Relative axes are ignored. Duplicate usages: decoded in report order,
 *   the last one wins.
 */
#include <string.h>
#include "usbpad_internal.h"
#include "usbpad_desc.h"
#include "usbpad_hidparse.h"

#define GD(id)  USBPAD_HID_USAGE(0x01, id)
#define SIM(id) USBPAD_HID_USAGE(0x02, id)
#define CON(id) USBPAD_HID_USAGE(0x0C, id)
#define PAGE_BUTTON 0x09

/* Default for "Button n", the convention of the cheap PC pads this class
 * mostly meets (DragonRise PS-style 0079:0006, SNES-style 0079:0011, "Twin
 * USB" 0810:0001): 1 = top face button (PS Triangle / SNES X), 2 = right,
 * 3 = bottom, 4 = left, 5/6 = L/R shoulder, 7/8 = second shoulders,
 * 9 = Select, 10 = Start, 11/12 = stick clicks. Source: those pads' entries
 * in SDL's gamecontrollerdb as recalled, UNVERIFIED against a live pad.
 * Pads that number differently (Logitech/DS4-style: 1 = left face button)
 * come out rotated; every pad button is rebindable in the host. */
static const uint32_t button_map[] = {
    USBPAD_NORTH, USBPAD_EAST, USBPAD_SOUTH, USBPAD_WEST,
    USBPAD_L1, USBPAD_R1, USBPAD_L2, USBPAD_R2,
    USBPAD_SELECT, USBPAD_START, USBPAD_L3, USBPAD_R3,
    USBPAD_HOME, USBPAD_AUX,
};

/* Field roles: axis codes first (index = usage - X for X..Rz). */
enum { A_X, A_Y, A_Z, A_RX, A_RY, A_RZ, A_BRAKE, A_ACCEL, NAXIS,
       R_HAT = NAXIS, R_DIGITAL, R_ARRAY };
#define R_NULL 0x80                 /* role flag: Null State item */
enum { O_NONE, O_LX, O_LY, O_RX, O_RY, O_LT, O_RT };    /* axis targets */

struct fld {
    int32_t  lmin, lmax;
    uint32_t usage;                 /* first usage (DIGITAL runs: +k per control) */
    uint16_t bitpos, span;          /* span: ARRAY usages - 1 */
    uint8_t  size, count, rid, role;
};

#define MAXF   40
#define NO_APP 0xFF
#define Q_DPAD_AXES 0x01            /* X/Y are the D-pad (0079:0011) */

struct layout {                     /* lives in drv->priv */
    uint8_t nf, numbered, app, quirk;
    uint8_t axis[NAXIS];            /* A_* -> O_* */
    uint8_t armed;                  /* 1 << O_LT / O_RT: trigger seen released */
    struct fld f[MAXF];
};
USBPAD_STATIC_ASSERT(sizeof(struct layout) <= USBPAD_DRV_PRIV, hid_layout_fits);

/* ---- DragonRise 0079:0011 -------------------------------------------------
 * Its 101-byte descriptor declares Report Count 5 with usages X,X,X,X,Y, a
 * 4-bit "hat" with usage 0 and vendor bits (Linux hid-dr.c:138-197). The
 * report really is: bytes 0-2 unused, 3 = X, 4 = Y, byte 5 bits 4-7 and
 * byte 6 bits 0-5 = buttons 1-10. Like Linux (hid-dr.c:229-240: product
 * 0x0011 and exactly 101 bytes) we swap in a descriptor for that layout.
 * Written here independently; tests/class_hid_test.c checks that it parses
 * to the same controls as hid-dr.c's pid0011_rdesc_fixed. */
#define DR_ORIG_LEN 101
static const uint8_t dr_fixed[] = {
    0x05, 0x01,             /* Usage Page (Generic Desktop) */
    0x09, 0x04,             /* Usage (Joystick) */
    0xA1, 0x01,             /* Collection (Application) */
    0x15, 0x00,             /*   Logical Minimum (0) */
    0x26, 0xFF, 0x00,       /*   Logical Maximum (255) */
    0x75, 0x08,             /*   Report Size (8) */
    0x95, 0x03,             /*   Report Count (3) */
    0x81, 0x03,             /*   Input (Constant): bytes 0-2 */
    0x09, 0x30,             /*   Usage (X) */
    0x09, 0x31,             /*   Usage (Y) */
    0x95, 0x02,             /*   Report Count (2) */
    0x81, 0x02,             /*   Input (Data, Variable): bytes 3-4 */
    0x75, 0x04,             /*   Report Size (4) */
    0x95, 0x01,             /*   Report Count (1) */
    0x81, 0x03,             /*   Input (Constant): byte 5 bits 0-3 */
    0x05, 0x09,             /*   Usage Page (Button) */
    0x19, 0x01,             /*   Usage Minimum (1) */
    0x29, 0x0A,             /*   Usage Maximum (10) */
    0x25, 0x01,             /*   Logical Maximum (1) */
    0x75, 0x01,             /*   Report Size (1) */
    0x95, 0x0A,             /*   Report Count (10) */
    0x81, 0x02,             /*   Input (Data, Variable): buttons 1-10 */
    0x81, 0x03,             /*   Input (Constant): 10 vendor bits */
    0xC0,                   /* End Collection */
};

/* ---- usage tables ---------------------------------------------------------- */

static int is_pad_app(uint32_t app)
{
    return app == GD(0x04) || app == GD(0x05) || app == GD(0x08);
}

static int axis_code(uint32_t u)
{
    if (u >= GD(0x30) && u <= GD(0x35))
        return (int) (u - GD(0x30));
    if (u == SIM(0xC5))
        return A_BRAKE;
    if (u == SIM(0xC4))
        return A_ACCEL;
    return -1;
}

/* USBPAD_* bits of a digital usage; *raw |= its raw bit (Button 1..32). */
static uint32_t digital(uint32_t u, uint32_t *raw)
{
    unsigned id = u & 0xFFFF;
    if (u >> 16 == PAGE_BUTTON) {
        if (id < 1 || id > 32)
            return 0;
        *raw |= 1u << (id - 1);
        return id <= sizeof button_map / sizeof button_map[0] ? button_map[id - 1] : 0;
    }
    switch (u) {
    case GD(0x90): return USBPAD_UP;
    case GD(0x91): return USBPAD_DOWN;
    case GD(0x92): return USBPAD_RIGHT;
    case GD(0x93): return USBPAD_LEFT;
    case GD(0x3D): return USBPAD_START;
    case GD(0x3E): return USBPAD_SELECT;
    case GD(0x85): return USBPAD_HOME;
    case CON(0x223): return USBPAD_HOME;
    case CON(0x224): return USBPAD_SELECT;
    case CON(0x40): return USBPAD_START;
    default: return 0;
    }
}

/* ---- building the layout (parser callback, USB task) --------------------- */

static void add_field(void *ctx, const struct usbpad_hid_field *h)
{
    struct layout *L = ctx;
    struct fld *f, *last = L->nf ? &L->f[L->nf - 1] : NULL;
    uint32_t raw = 0;
    int role;

    if (!h->in_app || !is_pad_app(h->app))
        return;
    if (L->app == NO_APP)
        L->app = h->app_index;              /* the first pad collection only */
    else if (h->app_index != L->app)
        return;

    if (!(h->flags & USBPAD_HID_VAR)) {
        /* Array of button indices; other arrays are not pad controls. */
        if ((h->flags & USBPAD_HID_LIST) || h->usage >> 16 != PAGE_BUTTON ||
            h->usage_last - h->usage > 31 || h->lmax < h->lmin)
            return;
        role = R_ARRAY;
    } else if ((role = axis_code(h->usage)) >= 0) {
        if ((h->flags & USBPAD_HID_REL) || h->lmax <= h->lmin)
            return;
    } else if (h->usage == GD(0x39)) {
        if (h->lmax <= h->lmin || (uint32_t) h->lmax - (uint32_t) h->lmin > 255u)
            return;
        role = R_HAT;
    } else if (digital(h->usage, &raw) || raw) {
        role = R_DIGITAL;
        /* extend a run of consecutive controls and usages (Button 1..N) */
        if (last && last->role == R_DIGITAL && last->rid == h->report_id &&
            last->size == h->size && last->count < 255 && last->lmin == h->lmin &&
            last->lmax == h->lmax && last->usage + last->count == h->usage &&
            last->bitpos + (unsigned) last->count * h->size == h->bitpos) {
            last->count++;
            return;
        }
    } else {
        return;
    }
    if (L->nf == MAXF)
        return;                             /* full: later controls are lost */
    f = &L->f[L->nf++];
    f->lmin = h->lmin;
    f->lmax = h->lmax;
    f->usage = h->usage;
    f->bitpos = h->bitpos;
    f->size = h->size;
    f->rid = h->report_id;
    f->span = (uint16_t) (role == R_ARRAY ? h->usage_last - h->usage : 0);
    f->count = (uint8_t) (role == R_ARRAY ? (h->count > 255 ? 255 : h->count) : 1);
    f->role = (uint8_t) (role | (h->flags & USBPAD_HID_NULL ? R_NULL : 0));
}

static void assign_axes(struct layout *L)
{
    unsigned i, have = 0;
    for (i = 0; i < L->nf; i++)
        if ((L->f[i].role & ~R_NULL) < NAXIS)
            have |= 1u << (L->f[i].role & ~R_NULL);
#define HAS(a) (have & (1u << (a)))
    L->axis[A_X] = O_LX;
    L->axis[A_Y] = O_LY;
    if (HAS(A_Z) && HAS(A_RZ)) {
        L->axis[A_Z] = O_RX;
        L->axis[A_RZ] = O_RY;
        if (!HAS(A_BRAKE) && !HAS(A_ACCEL)) {
            L->axis[A_RX] = O_LT;
            L->axis[A_RY] = O_RT;
        }
    } else if (HAS(A_RX) && HAS(A_RY)) {
        L->axis[A_RX] = O_RX;
        L->axis[A_RY] = O_RY;
    }
    L->axis[A_BRAKE] = O_LT;
    L->axis[A_ACCEL] = O_RT;
#undef HAS
}

/* ---- class callbacks --------------------------------------------------------- */

/* Does the configuration hold a boot keyboard or boot mouse interface? Then
 * the device is a keyboard or a mouse, and its other HID interfaces (a
 * keyboard's consumer-control or NKRO one, a mouse's extra buttons) are
 * most likely the same device's, not a pad. ifc->cfg is the whole set
 * during match(); a synthesised one (only this interface) says no. */
static int cfg_has_boot_kbd_mouse(const struct usbpad_iface *ifc)
{
    const uint8_t *c = ifc->cfg;
    unsigned off, len = ifc->cfg_len;
    if (!c || len < 9)
        return 0;
    for (off = c[0]; off + 9 <= len && c[off] >= 2; off += c[off])
        if (c[off + 1] == USBPAD_DT_INTERFACE && c[off] >= 9 && c[off + 5] == 3 &&
            c[off + 6] == 1 && (c[off + 7] == 1 || c[off + 7] == 2))
            return 1;
    return 0;
}

static int hid_match(const struct usbpad_iface *ifc)
{
    const struct usbpad_known *k;
    if (ifc->cls != 3 || ifc->hid_report_len == 0)
        return USBPAD_MATCH_NONE;
    /* Boot keyboards and mice stay with the OS (CX II OS 6 drives USB
     * keyboards itself). A non-boot keyboard still gets here and is declined
     * in start(); whether the OS then offers it to its own driver is
     * UNVERIFIED. */
    if (ifc->subclass == 1 && (ifc->protocol == 1 || ifc->protocol == 2))
        return USBPAD_MATCH_NONE;
    k = usbpad_known_lookup(ifc->vid, ifc->pid);
    if (k && k->kind == USBPAD_KIND_HID)
        return USBPAD_MATCH_VIDPID;
    /* Another HID interface of a keyboard or a mouse: start() would decline
     * it after its report descriptor, and on TI's OS an interface whose
     * attach failed is not known to be offered to another driver, so a
     * CLASS score could take it from the OS's own keyboard driver. Only
     * IFACECLASS (3): an OS driver that wants it scores more (match-fix
     * review F6). The report descriptor is not readable in match(). */
    if (!k && cfg_has_boot_kbd_mouse(ifc))
        return USBPAD_MATCH_IFACECLASS;
    /* Known pads of other kinds (DS4, Switch Pro) score only CLASS here, so
     * their own class wins when it is built and this one is the fallback. */
    return USBPAD_MATCH_CLASS;
}

/* Scratch for start(), static rather than on the OS USB task's stack (size
 * unknown). One attach at a time is assumed, as in the core's port claim
 * (whether the OS ever runs two at once is UNVERIFIED); `busy` refuses an
 * overlapping one instead of corrupting this one. */
static uint8_t rdesc[1024];         /* = the xport control length limit */

/* The first items of the DragonRise 0079:0011 descriptor (Usage Page
 * Desktop, Usage Joystick, Collection Application, Collection Logical,
 * Report Size 8, Report Count 5: hid-dr.c:138-143), kept to tell it from
 * another 101-byte descriptor under that product id. The 101 bytes were
 * reconstructed from Linux's item list, never captured: this prefix is the
 * part whose encoding can't differ. */
static const uint8_t dr_orig_head[] = {
    0x05, 0x01, 0x09, 0x04, 0xA1, 0x01, 0xA1, 0x02, 0x75, 0x08, 0x95, 0x05,
};

/* A HID interface whose HID descriptor the backend couldn't see (its
 * configuration descriptor wasn't the whole set): ask the device for it
 * (GET_DESCRIPTOR 0x21, 9 bytes, longer only to find a 0x22 entry past the
 * first) and take the report descriptor's length from it. Falls back to 512
 * (a short reply is fine, and the parser skips the zero tail). */
static unsigned hid_learn_len(const struct usbpad_xport *xp, const struct usbpad_iface *ifc)
{
    uint8_t hd[33];
    unsigned n = 0, want = 9, i, nd;

    if (xp->control(xp->ctx, 0x81, 0x06, 0x2100, ifc->number, hd, (uint16_t) want, &n) == 0 &&
        n >= 9 && hd[1] == 0x21 && hd[0] >= 9) {
        if (hd[0] > 9 && hd[0] <= sizeof hd && hd[6] != 0x22) {
            n = 0;                      /* more than one descriptor and the report one isn't first */
            if (xp->control(xp->ctx, 0x81, 0x06, 0x2100, ifc->number, hd, hd[0], &n) != 0)
                n = 0;
        }
        nd = hd[5];
        for (i = 0; i < nd && 6 + 3 * i + 3 <= n && 6 + 3 * i + 3 <= hd[0]; i++)
            if (hd[6 + 3 * i] == 0x22) {
                unsigned len = hd[7 + 3 * i] | (unsigned) hd[8 + 3 * i] << 8;
                if (len)
                    return len;
            }
    }
    return 512;
}
static struct usbpad_hid_parser parser;
static volatile uint8_t busy;

static int hid_start(struct usbpad_drv *drv, const struct usbpad_xport *xp)
{
    struct layout *L = (struct layout *) (void *) drv->priv.w;
    const struct usbpad_iface *ifc = drv->ifc;
    const struct usbpad_known *k = usbpad_known_lookup(ifc->vid, ifc->pid);
    const uint8_t *d = rdesc;
    unsigned want = ifc->hid_report_len, got = 0, tries;
    int r = USBPAD_EIO;

    if (!xp->control || want == 0)
        return USBPAD_ENOTSUP;
    if (busy)
        return USBPAD_EBUSY;
    busy = 1;
    if (want == USBPAD_HID_LEN_UNKNOWN)
        want = hid_learn_len(xp, ifc);
    if (want > sizeof rdesc)
        want = sizeof rdesc;                /* a cut descriptor keeps its whole items */
    /* Retry a failed or short read, as Linux hid_get_class_descriptor does
     * (usbhid/hid-core.c:666-678, 4 tries there); a short answer is used
     * after the last try. */
    for (tries = 0; tries < 3 && got < want; tries++) {
        unsigned n = 0;
        r = xp->control(xp->ctx, 0x81, 0x06, 0x2200, ifc->number, rdesc, (uint16_t) want, &n);
        got = r == 0 ? (n < want ? n : want) : 0;
    }
    if (got == 0) {
        busy = 0;
        return r < 0 ? r : USBPAD_EIO;
    }
    /* got is an upper bound (usbpad_xport.control): the length alone says
     * what the pad declared, so the content is checked as well. */
    if (k && (k->quirks & USBPAD_Q_DR_FIX) && got == DR_ORIG_LEN &&
        memcmp(rdesc, dr_orig_head, sizeof dr_orig_head) == 0) {
        d = dr_fixed;
        got = sizeof dr_fixed;
        L->quirk |= Q_DPAD_AXES;
    }
    L->app = NO_APP;
    r = usbpad_hid_parse(&parser, d, got, add_field, L);
    busy = 0;
    if (r < 0)
        return USBPAD_EINVAL;
    if (L->app == NO_APP)
        return USBPAD_ENOTSUP;              /* not a game controller */
    if (L->nf == 0)
        return USBPAD_EINVAL;               /* a pad, but nothing we can read */
    L->numbered = (uint8_t) (r & USBPAD_HID_NUMBERED);
    assign_axes(L);
    xp->control(xp->ctx, 0x21, 0x0A, 0x0000, ifc->number, NULL, 0, NULL);
    return 0;
}

static int32_t value(const struct fld *f, const uint8_t *p, unsigned pos)
{
    uint32_t v = usbpad_hid_get(p, pos, f->size);
    return f->lmin < 0 ? usbpad_hid_sext(v, f->size) : (int32_t) v;
}

static void set_axis(struct layout *L, struct usbpad_input *in, unsigned t,
                     int32_t v, const struct fld *f)
{
    uint8_t x;
    switch (t) {
    case O_LX: in->lx = usbpad_axis_range(v, f->lmin, f->lmax); return;
    case O_LY: in->ly = usbpad_axis_range(v, f->lmin, f->lmax); return;
    case O_RX: in->rx = usbpad_axis_range(v, f->lmin, f->lmax); return;
    case O_RY: in->ry = usbpad_axis_range(v, f->lmin, f->lmax); return;
    case O_LT:
    case O_RT:
        x = usbpad_trigger_range(v, f->lmin, f->lmax);
        if (x <= 32)
            L->armed |= (uint8_t) (1u << t);
        if (!(L->armed & (1u << t)))
            x = 0;
        if (t == O_LT)
            in->lt = x;
        else
            in->rt = x;
        return;
    default:
        return;
    }
}

static int hid_report(struct usbpad_drv *drv, const uint8_t *buf, unsigned len,
                      struct usbpad_input *in)
{
    struct layout *L = (struct layout *) (void *) drv->priv.w;
    uint32_t own = 0, val = 0, rown = 0, rval = 0;
    unsigned i, k, id = 0, bits;
    int hit = 0;

    if (L->numbered) {
        if (len < 2)
            return 0;
        id = buf[0];
        buf++;
        len--;
    }
    bits = len * 8;
    for (i = 0; i < L->nf; i++) {
        const struct fld *f = &L->f[i];
        unsigned role = f->role & ~R_NULL;
        if (f->rid != id || f->bitpos + (unsigned) f->size * f->count > bits)
            continue;                       /* other report, or cut short */
        hit = 1;
        if (role == R_DIGITAL) {
            for (k = 0; k < f->count; k++) {
                uint32_t r = 0, b = digital(f->usage + k, &r);
                own |= b;
                rown |= r;
                if (usbpad_hid_get(buf, f->bitpos + k * f->size, f->size)) {
                    val |= b;
                    rval |= r;
                }
            }
        } else if (role == R_ARRAY) {
            for (k = 0; k <= f->span; k++)  /* every button it could name */
                own |= digital(f->usage + k, &rown);
            for (k = 0; k < f->count; k++) {
                int32_t v = value(f, buf, f->bitpos + k * f->size);
                if (v >= f->lmin && v <= f->lmax && (uint32_t) v - (uint32_t) f->lmin <= f->span)
                    val |= digital(f->usage + ((uint32_t) v - (uint32_t) f->lmin), &rval);
            }
        } else if (role == R_HAT) {
            int32_t v = value(f, buf, f->bitpos);
            own |= USBPAD_DPAD;
            if (v >= f->lmin && v <= f->lmax) {     /* else centre */
                uint32_t n = (uint32_t) f->lmax - (uint32_t) f->lmin + 1;
                uint32_t o = (uint32_t) v - (uint32_t) f->lmin;
                val |= usbpad_hat_bits((int) (n == 8 ? o : o * 8 / n));
            }
        } else {
            int32_t v = value(f, buf, f->bitpos);
            if ((f->role & R_NULL) && (v < f->lmin || v > f->lmax))
                continue;                   /* no value: keep the last one */
            set_axis(L, in, L->axis[role], v, f);   /* helpers clamp, as hid-input */
        }
    }
    if (!hit)
        return 0;                           /* a report of another collection */
    if (L->quirk & Q_DPAD_AXES) {
        own |= USBPAD_DPAD;
        val |= (in->lx <= -64 ? USBPAD_LEFT : in->lx >= 64 ? USBPAD_RIGHT : 0) |
               (in->ly <= -64 ? USBPAD_UP : in->ly >= 64 ? USBPAD_DOWN : 0);
    }
    in->buttons = (in->buttons & ~own) | val;
    in->raw = (in->raw & ~rown) | rval;
    return 1;
}

const struct usbpad_class usbpad_class_hid = {
    "hid", USBPAD_KIND_HID, hid_match, hid_start, hid_report, NULL,
};
