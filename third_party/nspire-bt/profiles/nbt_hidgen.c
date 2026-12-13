/* nspire-bt profiles: generic HID gamepads, driven by their report
 * descriptor (Classic HID's from SDP, HID over GATT's from the Report Map).
 *
 * The descriptor is read once with BTstack's btstack_hid_parser usage
 * iterator into a list of fields (bit position, size, logical range, role);
 * each report is then decoded with plain bit extraction. BTstack's own
 * report iterator re-walks the whole descriptor for every report, which an
 * ARM9 cannot afford at a pad's 125-250 reports a second.
 *
 * Accepted: input controls inside the FIRST top-level Application
 * collection whose usage is Generic Desktop Joystick (04), Gamepad (05) or
 * Multi-axis Controller (08) (HUT 1.6 4.1). A descriptor without one is not
 * a pad (a keyboard, a mouse, a remote): nbt_hid_layout_build() says so and
 * the manager reports "not a controller".
 *
 * Mapping, as nspire-usbpad src/class_hid.c (same owner, 7548741):
 *   X/Y -> left stick. Z+Rz present -> right stick, and Rx/Ry are analog
 *   triggers (DS4-style / most PC pads); else Rx+Ry -> right stick.
 *   Simulation Brake / Accelerator -> L / R trigger. An analog trigger
 *   reads 0 until it has once been seen released (<= 12%). Hat switch ->
 *   D-pad, (v - min) * 8 / positions, out of range = centre (Linux
 *   hid-input.c). GD D-pad Up/Down/Right/Left (90..93), GD Start/Select
 *   (3D/3E), GD System Main Menu (85), Consumer AC Home (223) / AC Back
 *   (224) / Menu (40) -> the obvious bits. Button n (1..32) -> raw bit n-1
 *   and, through a button table, USBPAD_* bits. Arrays and relative axes
 *   are ignored.
 * Button tables: the default is class_hid.c's (cheap PC pads: 1 = top face
 * button). 8BitDo pads in their D-input / Android Bluetooth modes (by name)
 * number them 1 = A (east), 2 = B (south), 4 = X (north), 5 = Y (west),
 * 7/8 L/R, 9/10 L2/R2, 11 Select, 12 Start, 13 Home, 14/15 stick clicks:
 * SDL gamecontrollerdb's "8BitDo Pro 2" Linux entries, as recalled,
 * UNVERIFIED on a pad. Every button is rebindable in gpSP anyway.
 * The Xbox Wireless Controller over Bluetooth LE (r19-bt, by its name:
 * nbt_pad.c). Its Report Map in firmware 5.x (r19-le: public dumps of the
 * 1914 pad, 045e:0b13, 283 bytes): report 1 = X Y Z Rz 16-bit, Brake /
 * Accelerator 10-bit, the hat, buttons 1..15 = A B - X Y - LB RB - - View
 * Menu Xbox LS RS, Consumer Record (Share); report 3 the rumble. The
 * Classic firmware 4.x layout (045e:02fd) has View as Consumer AC Back in
 * report 1 and the Xbox button as AC Home in report 2: the same table maps
 * both. The 8BitDo Ultimate 2 Wireless over BLE numbers its buttons the same
 * way (SDL's 8BitDo driver; nbt_pad.c). Consumer AC Home, AC Back and
 * Record count wherever they are in the map (report 2's collection is not
 * the pad's), and a report changes only the buttons its own fields carry.
 *
 * BTstack quirks handled here: its descriptor iterator sign-extends Logical
 * Maximum too ("25 FF" reads -1); a negative maximum over a non-negative
 * minimum is taken as unsigned in the field's size (255, 65535), which is
 * what Linux does. The usage iterator does not give the logical maximum;
 * it is read from the iterator's global state at the field's main item.
 */
#include <string.h>
#include "nbt_internal.h"
#include "btstack_hid_parser.h"

#define GD(id)  ((uint32_t) 0x01 << 16 | (id))
#define SIM(id) ((uint32_t) 0x02 << 16 | (id))
#define CON(id) ((uint32_t) 0x0C << 16 | (id))
#define PAGE_BUTTON 0x09

enum { A_X, A_Y, A_Z, A_RX, A_RY, A_RZ, A_BRAKE, A_ACCEL, NAXIS, R_HAT = NAXIS, R_DIGITAL };
enum { O_NONE, O_LX, O_LY, O_RX, O_RY, O_LT, O_RT };

static const uint32_t map_default[] = {
    USBPAD_NORTH, USBPAD_EAST, USBPAD_SOUTH, USBPAD_WEST,
    USBPAD_L1, USBPAD_R1, USBPAD_L2, USBPAD_R2,
    USBPAD_SELECT, USBPAD_START, USBPAD_L3, USBPAD_R3,
    USBPAD_HOME, USBPAD_AUX,
};
static const uint32_t map_8bitdo[] = {
    USBPAD_EAST, USBPAD_SOUTH, 0, USBPAD_NORTH, USBPAD_WEST, 0,
    USBPAD_L1, USBPAD_R1, USBPAD_L2, USBPAD_R2,
    USBPAD_SELECT, USBPAD_START, USBPAD_HOME, USBPAD_L3, USBPAD_R3,
};
static const uint32_t map_xbox[] = {
    USBPAD_SOUTH, USBPAD_EAST, 0, USBPAD_WEST, USBPAD_NORTH, 0,
    USBPAD_L1, USBPAD_R1, 0, 0,
    USBPAD_SELECT, USBPAD_START, USBPAD_HOME, USBPAD_L3, USBPAD_R3,
};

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

static uint32_t digital(uint32_t u, uint32_t *raw, int style)
{
    unsigned id = u & 0xFFFF;
    if (u >> 16 == PAGE_BUTTON) {
        const uint32_t *m = style == NBT_BTN_8BITDO ? map_8bitdo : style == NBT_BTN_XBOX ? map_xbox : map_default;
        unsigned n = style == NBT_BTN_8BITDO ? sizeof map_8bitdo / 4 : style == NBT_BTN_XBOX ? sizeof map_xbox / 4
                     : sizeof map_default / 4;
        if (id < 1 || id > 32)
            return 0;
        *raw |= 1u << (id - 1);
        return id <= n ? m[id - 1] : 0;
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
    case CON(0xB2): return USBPAD_AUX;  /* Record: the Xbox Series pad's Share */
    case CON(0x40): return USBPAD_START;
    default: return 0;
    }
}

/* The byte range [start, end) of the first top-level Application
 * collection with a pad usage. 0 found, -1 none. */
static int find_pad_collection(const uint8_t *desc, unsigned len, unsigned *start, unsigned *end)
{
    btstack_hid_descriptor_iterator_t it;
    uint32_t page = 0, usage = 0;
    int depth = 0, in_pad = 0;
    unsigned pos = 0;

    btstack_hid_descriptor_iterator_init(&it, desc, (uint16_t) len);
    while (btstack_hid_descriptor_iterator_has_more(&it)) {
        const hid_descriptor_item_t *item = btstack_hid_descriptor_iterator_get_item(&it);
        unsigned here = pos;
        pos = it.descriptor_pos;
        if (item->item_type == Global && item->item_tag == UsagePage) {
            page = (uint32_t) item->item_value & 0xFFFF;
        } else if (item->item_type == Local && item->item_tag == Usage) {
            usage = item->data_size > 2 ? (uint32_t) item->item_value
                                        : page << 16 | ((uint32_t) item->item_value & 0xFFFF);
        } else if (item->item_type == Main) {
            if (item->item_tag == Coll) {
                if (depth == 0 && !in_pad && (item->item_value & 0xFF) == 1 &&
                    (usage == GD(0x04) || usage == GD(0x05) || usage == GD(0x08))) {
                    in_pad = 1;
                    *start = here;
                }
                depth++;
            } else if (item->item_tag == EndColl) {
                if (depth > 0)
                    depth--;
                if (depth == 0 && in_pad) {
                    *end = pos;
                    return 0;
                }
            }
            usage = 0;                      /* locals end at a main item */
        }
    }
    if (in_pad) {                           /* no End Collection: to the end */
        *end = len;
        return 0;
    }
    return -1;
}

void nbt_hid_input_ids(const uint8_t *desc, unsigned len, uint32_t ids[8])
{
    btstack_hid_descriptor_iterator_t it;
    unsigned rid = 0;

    memset(ids, 0, 8 * sizeof ids[0]);
    btstack_hid_descriptor_iterator_init(&it, desc, (uint16_t) len);
    while (btstack_hid_descriptor_iterator_has_more(&it)) {
        const hid_descriptor_item_t *item = btstack_hid_descriptor_iterator_get_item(&it);
        if (item->item_type == Global && item->item_tag == ReportID)
            rid = (unsigned) item->item_value & 0xFF;
        else if (item->item_type == Main && item->item_tag == Input)
            ids[rid >> 5] |= 1u << (rid & 31);
    }
}

static void assign_axes(struct nbt_hid_layout *L)
{
    unsigned i, have = 0;
    uint8_t axis[NAXIS];

    for (i = 0; i < L->nf; i++)
        if (L->f[i].role < NAXIS)
            have |= 1u << L->f[i].role;
#define HAS(a) (have & (1u << (a)))
    memset(axis, O_NONE, sizeof axis);
    axis[A_X] = O_LX;
    axis[A_Y] = O_LY;
    if (HAS(A_Z) && HAS(A_RZ)) {
        axis[A_Z] = O_RX;
        axis[A_RZ] = O_RY;
        if (!HAS(A_BRAKE) && !HAS(A_ACCEL)) {
            axis[A_RX] = O_LT;
            axis[A_RY] = O_RT;
        }
    } else if (HAS(A_RX) && HAS(A_RY)) {
        axis[A_RX] = O_RX;
        axis[A_RY] = O_RY;
    }
    axis[A_BRAKE] = O_LT;
    axis[A_ACCEL] = O_RT;
#undef HAS
    for (i = 0; i < L->nf; i++)
        if (L->f[i].role < NAXIS)
            L->f[i].target = axis[L->f[i].role];
}

int nbt_hid_layout_build(struct nbt_hid_layout *L, const uint8_t *desc, unsigned len, int style)
{
    btstack_hid_usage_iterator_t it;
    unsigned start = 0, end = 0;

    memset(L, 0, sizeof *L);
    L->buttons_style = (uint8_t) style;
    if (!desc || !len || find_pad_collection(desc, len, &start, &end) < 0)
        return -1;
    L->pad = 1;
    btstack_hid_usage_iterator_init(&it, desc, (uint16_t) len, HID_REPORT_TYPE_INPUT);
    while (btstack_hid_usage_iterator_has_more(&it)) {
        btstack_hid_usage_item_t item;
        struct nbt_hid_field *f;
        unsigned pos = it.descriptor_iterator.descriptor_pos;   /* just after this main item */
        int32_t lmin = it.global_logical_minimum, lmax = it.global_logical_maximum;
        uint32_t u, raw = 0;
        int role;

        btstack_hid_usage_iterator_get_item(&it, &item);
        if ((pos <= start || pos > end) &&
            !(item.usage_page == 0x0C && (item.usage == 0x223 || item.usage == 0x224 || item.usage == 0xB2)))
            continue;                       /* outside the pad's collection (but Home / Back / Share) */
        if (item.size == 0 || item.size > 32 || !(item.descriptor_item.item_value & 0x02))
            continue;                       /* arrays are not pad controls here */
        if (item.size < 32 && lmin >= 0 && lmax < 0)
            lmax = (int32_t) ((uint32_t) lmax & ((1u << item.size) - 1));
        u = (uint32_t) item.usage_page << 16 | item.usage;
        if ((role = axis_code(u)) >= 0) {
            if ((item.descriptor_item.item_value & 0x04) || lmax <= lmin)
                continue;                   /* relative, or no range */
        } else if (u == GD(0x39)) {
            if (lmax <= lmin || lmax - lmin > 255)
                continue;
            role = R_HAT;
        } else if (digital(u, &raw, style) || raw) {
            role = R_DIGITAL;
        } else {
            continue;
        }
        if (L->nf == NBT_HID_MAXF)
            break;
        f = &L->f[L->nf++];
        f->lmin = lmin;
        f->lmax = lmax;
        f->usage_page = item.usage_page;
        f->usage = item.usage;
        f->bitpos = item.bit_pos;
        f->size = item.size;
        f->rid = item.report_id == HID_REPORT_ID_UNDEFINED ? 0 : (uint8_t) item.report_id;
        if (f->rid)
            L->numbered = 1;
        f->role = (uint8_t) role;
    }
    assign_axes(L);
    return L->nf ? 0 : -1;
}

static uint32_t bits(const uint8_t *d, unsigned len, unsigned pos, unsigned size)
{
    uint32_t v = 0;
    unsigned i;
    for (i = 0; i < size; i++, pos++) {
        if ((pos >> 3) >= len)
            break;
        v |= (uint32_t) ((d[pos >> 3] >> (pos & 7)) & 1) << i;
    }
    return v;
}

int nbt_hid_layout_has(const struct nbt_hid_layout *L, uint16_t page, uint16_t usage)
{
    unsigned i;
    for (i = 0; i < L->nf; i++)
        if (L->f[i].usage_page == page && L->f[i].usage == usage)
            return 1;
    return 0;
}

int nbt_hid_layout_decode(struct nbt_hid_layout *L, const uint8_t *r, unsigned len, struct nbt_input *in)
{
    const uint8_t *d = r;
    unsigned dlen = len, i, hit = 0;
    uint32_t buttons = 0, raw = 0, own = 0, own_raw = 0;
    uint8_t rid = 0;

    if (L->numbered) {
        if (len < 1)
            return 0;
        rid = r[0];
        d = r + 1;
        dlen = len - 1;
    }
    for (i = 0; i < L->nf; i++) {
        const struct nbt_hid_field *f = &L->f[i];
        uint32_t uv;
        int32_t v;
        if (f->rid != rid)
            continue;
        if (!hit) {
            hit = 1;
        }
        uv = bits(d, dlen, f->bitpos, f->size);
        v = (int32_t) uv;
        if (f->lmin < 0 && f->size < 32 && (uv & (1u << (f->size - 1))))
            v = (int32_t) uv - (int32_t) (1u << f->size);
        if (f->role < NAXIS) {
            switch (f->target) {
            case O_LX: in->lx = nbt_axis_range(v, f->lmin, f->lmax); break;
            case O_LY: in->ly = nbt_axis_range(v, f->lmin, f->lmax); break;
            case O_RX: in->rx = nbt_axis_range(v, f->lmin, f->lmax); break;
            case O_RY: in->ry = nbt_axis_range(v, f->lmin, f->lmax); break;
            case O_LT:
            case O_RT: {
                uint8_t t = nbt_trigger_range(v, f->lmin, f->lmax);
                uint8_t bit = (uint8_t) (1u << f->target);
                if (t <= 31)                /* 12%: seen released, trusted from now on */
                    L->armed |= bit;
                if (!(L->armed & bit))
                    t = 0;
                if (f->target == O_LT)
                    in->lt = t;
                else
                    in->rt = t;
                break;
            }
            default:
                break;
            }
        } else if (f->role == R_HAT) {
            int32_t positions = f->lmax - f->lmin + 1;
            own |= USBPAD_DPAD;
            if (v >= f->lmin && v <= f->lmax)
                buttons |= nbt_hat_bits((int) ((v - f->lmin) * 8 / positions));
        } else {
            uint32_t r1 = 0, b = digital((uint32_t) f->usage_page << 16 | f->usage, &r1, L->buttons_style);
            own |= b;
            own_raw |= r1;
            if (v) {
                buttons |= b;
                raw |= r1;
            }
        }
    }
    if (!hit)
        return 0;
    /* (only what this report carries: the Xbox pad's report 2 is its Xbox button alone) */
    in->buttons = (in->buttons & ~own) | buttons;
    in->raw = (in->raw & ~own_raw) | raw;
    return 1;
}
