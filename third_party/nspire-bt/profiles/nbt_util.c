/* nspire-bt profiles: small pure helpers. No BTstack state; unit-tested in
 * tests/profiles (test_util.c). */
#include <string.h>
#include "nbt_internal.h"

/* ---- CRC-32 -----------------------------------------------------------------
 * IEEE 802.3, reflected polynomial 0xEDB88320, a nibble table (64 bytes:
 * two lookups a byte, ~10 instructions; a 78-byte DualSense report costs
 * about 800 instructions, ~2 us on a CX II). */
static const uint32_t crc_nib[16] = {
    0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
    0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C,
};

uint32_t nbt_crc32(uint32_t crc, const uint8_t *p, unsigned n)
{
    while (n--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ crc_nib[crc & 15];
        crc = (crc >> 4) ^ crc_nib[crc & 15];
    }
    return crc;
}

uint32_t nbt_ps_crc(uint8_t seed, const uint8_t *report, unsigned len)
{
    uint32_t crc = nbt_crc32(0xFFFFFFFFu, &seed, 1);
    return ~nbt_crc32(crc, report, len);
}

void nbt_put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t) v;
    p[1] = (uint8_t) (v >> 8);
    p[2] = (uint8_t) (v >> 16);
    p[3] = (uint8_t) (v >> 24);
}

uint32_t nbt_get_le32(const uint8_t *p)
{
    return p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24;
}

/* ---- what a device is ------------------------------------------------------- */

static int has_word(const char *name, const char *const *words)
{
    char low[64];
    unsigned i;

    if (!name || !*name)
        return 0;
    for (i = 0; i + 1 < sizeof low && name[i]; i++)
        low[i] = (char) (name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
    low[i] = 0;
    for (; *words; words++)
        if (strstr(low, *words))
            return 1;
    return 0;
}

/* Names that say "pad": Sony's ("Wireless Controller", "DualSense Wireless
 * Controller"), Nintendo's ("Pro Controller", "Joy-Con (L)"), 8BitDo's
 * ("8BitDo Pro 2", "8Bitdo SF30 Pro"), Microsoft's ("Xbox Wireless
 * Controller"), and the generic words. */
static const char *const pad_words[] = {
    "controller", "gamepad", "game pad", "joystick", "joy-con", "8bitdo", "dualsense", "dualshock",
    "xbox", "pro 2", "sn30", "sf30", "stadia", "nimbus", NULL
};
static const char *const audio_words[] = {
    "headphone", "headset", "earbud", "buds", "airpods", "speaker", "soundbar", "wh-", "wf-",
    "jbl", "bose", "beats", NULL
};

int nbt_name_type(const char *name)
{
    if (has_word(name, pad_words))
        return NSPIRE_BT_DEV_PAD;
    if (has_word(name, audio_words))
        return NSPIRE_BT_DEV_HEADPHONES;
    return NSPIRE_BT_DEV_UNKNOWN;
}

/* Class of device (Bluetooth Assigned Numbers, "Baseband"): service class
 * bits 23..13 (bit 18 Rendering, bit 21 Audio), major device class bits
 * 12..8, minor bits 7..2. */
int nbt_cod_type(uint32_t cod, const char *name)
{
    unsigned major = (cod >> 8) & 0x1F, minor = (cod >> 2) & 0x3F;
    int by_name = nbt_name_type(name);

    switch (major) {
    case 0x05:                                  /* Peripheral */
        if ((minor & 0x0F) == 0x01 || (minor & 0x0F) == 0x02)
            return NSPIRE_BT_DEV_PAD;           /* joystick, gamepad */
        if ((minor & 0x0F) == 0 && (minor & 0x30) == 0)
            return by_name == NSPIRE_BT_DEV_PAD ? by_name : NSPIRE_BT_DEV_UNKNOWN;
        return by_name == NSPIRE_BT_DEV_PAD ? by_name : NSPIRE_BT_DEV_OTHER;  /* keyboard, mouse, remote */
    case 0x04:                                  /* Audio/Video */
        switch (minor) {
        case 0x01: case 0x02: case 0x05: case 0x06: case 0x07: case 0x08: case 0x0A:
            return NSPIRE_BT_DEV_HEADPHONES;    /* headset, hands-free, loudspeaker,
                                                   headphones, portable, car, HiFi */
        default:
            if (cod & (1u << 18))               /* Rendering */
                return NSPIRE_BT_DEV_HEADPHONES;
            return by_name != NSPIRE_BT_DEV_UNKNOWN ? by_name : NSPIRE_BT_DEV_OTHER;
        }
    case 0x08:                                  /* Toy */
        if (minor == 0x05)                      /* Game */
            return NSPIRE_BT_DEV_PAD;
        return by_name != NSPIRE_BT_DEV_UNKNOWN ? by_name : NSPIRE_BT_DEV_OTHER;
    case 0x00:                                  /* Miscellaneous */
    case 0x1F:                                  /* Uncategorized */
        if (cod & (1u << 21) && cod & (1u << 18))
            return NSPIRE_BT_DEV_HEADPHONES;
        return by_name;
    default:                                    /* computer, phone, LAN, imaging, wearable, health */
        return by_name == NSPIRE_BT_DEV_PAD ? by_name : NSPIRE_BT_DEV_OTHER;
    }
}

/* LE: GAP Appearance (Assigned Numbers 2.6: 0x03C0 HID category; 0x03C1
 * keyboard, 0x03C2 mouse, 0x03C3 joystick, 0x03C4 gamepad), the HID
 * service UUID 0x1812 in the advertising data, then the name. Audio over
 * LE (LE Audio) is not something this library streams to: such a device
 * reads OTHER unless its name says pad. */
int nbt_le_type(uint16_t appearance, int has_hid, const char *name)
{
    int by_name = nbt_name_type(name);
    unsigned cat = appearance >> 6;

    if (appearance == 0x03C3 || appearance == 0x03C4)
        return NSPIRE_BT_DEV_PAD;
    if (appearance == 0x03C1 || appearance == 0x03C2)
        return by_name == NSPIRE_BT_DEV_PAD ? by_name : NSPIRE_BT_DEV_OTHER;
    if (has_hid || cat == 0x0F)
        return by_name == NSPIRE_BT_DEV_HEADPHONES ? NSPIRE_BT_DEV_UNKNOWN : NSPIRE_BT_DEV_PAD;
    if (by_name == NSPIRE_BT_DEV_PAD)
        return by_name;
    if (appearance)
        return NSPIRE_BT_DEV_OTHER;
    return NSPIRE_BT_DEV_UNKNOWN;
}

/* ---- the kind word (r19-bt: the page lists every named device, as a phone
 * does, with what it says it is) ---------------------------------------- */

static int kind_or_type(int kind, int type)
{
    if (kind)
        return kind;
    return type == NSPIRE_BT_DEV_PAD ? NSPIRE_BT_KIND_CONTROLLER :
           type == NSPIRE_BT_DEV_HEADPHONES ? NSPIRE_BT_KIND_HEADPHONES : NSPIRE_BT_KIND_NONE;
}

/* Class of Device (Assigned Numbers 2.8): the major class, the minor for
 * audio/video and peripherals */
int nbt_cod_kind(uint32_t cod, int type)
{
    unsigned major = (cod >> 8) & 0x1F, minor = (cod >> 2) & 0x3F;
    int k = NSPIRE_BT_KIND_NONE;

    switch (major) {
    case 0x01: k = NSPIRE_BT_KIND_COMPUTER; break;
    case 0x02: k = NSPIRE_BT_KIND_PHONE; break;
    case 0x04:
        switch (minor) {
        case 0x01: case 0x02: case 0x06: k = NSPIRE_BT_KIND_HEADPHONES; break;   /* headset, hands-free, headphones */
        case 0x05: case 0x07: case 0x08: case 0x0A: k = NSPIRE_BT_KIND_SPEAKER; break;  /* loudspeaker, portable, car, HiFi */
        case 0x0E: case 0x0F: k = NSPIRE_BT_KIND_TV; break;                      /* video monitor, display + loudspeaker */
        default: break;
        }
        break;
    case 0x05:
        if ((minor & 0x0F) == 0x01 || (minor & 0x0F) == 0x02)
            k = NSPIRE_BT_KIND_CONTROLLER;                                      /* joystick, gamepad */
        else if (minor >> 4 == 2)
            k = NSPIRE_BT_KIND_MOUSE;
        else if (minor >> 4)
            k = NSPIRE_BT_KIND_KEYBOARD;                                        /* keyboard, combo */
        break;
    case 0x08:
        if (minor == 0x04 || minor == 0x05)
            k = NSPIRE_BT_KIND_CONTROLLER;                                      /* toy: controller, game */
        break;
    default:
        break;
    }
    if (type == NSPIRE_BT_DEV_PAD && k != NSPIRE_BT_KIND_KEYBOARD && k != NSPIRE_BT_KIND_MOUSE)
        k = NSPIRE_BT_KIND_CONTROLLER;      /* (a pad by its name: the word gpSP uses it as) */
    return kind_or_type(k, type);
}

/* Appearance (Assigned Numbers 2.6: the category is its top 10 bits) */
int nbt_le_kind(uint16_t appearance, int has_hid, int type)
{
    unsigned cat = appearance >> 6, sub = appearance & 0x3F;
    int k = NSPIRE_BT_KIND_NONE;

    switch (cat) {
    case 0x001: k = NSPIRE_BT_KIND_PHONE; break;
    case 0x002: k = NSPIRE_BT_KIND_COMPUTER; break;
    case 0x005: k = NSPIRE_BT_KIND_TV; break;                                   /* display */
    case 0x00F:                                                                 /* HID */
        k = sub == 1 ? NSPIRE_BT_KIND_KEYBOARD : sub == 2 ? NSPIRE_BT_KIND_MOUSE :
            sub == 0 || sub == 3 || sub == 4 ? NSPIRE_BT_KIND_CONTROLLER : NSPIRE_BT_KIND_NONE;
        break;
    case 0x021: k = NSPIRE_BT_KIND_SPEAKER; break;                              /* audio sink */
    case 0x025: k = NSPIRE_BT_KIND_HEADPHONES; break;                           /* wearable audio */
    default:
        if (has_hid && !appearance)
            k = NSPIRE_BT_KIND_CONTROLLER;  /* (the HID service, nothing else said: listed as one) */
        break;
    }
    if (type == NSPIRE_BT_DEV_PAD && k != NSPIRE_BT_KIND_KEYBOARD && k != NSPIRE_BT_KIND_MOUSE)
        k = NSPIRE_BT_KIND_CONTROLLER;
    return kind_or_type(k, type);
}

/* ---- normalisation: nspire-usbpad src/usbpad_core.c (same owner, commit
 * 7548741), copied so a Bluetooth pad reads exactly like a USB one. ------- */

int8_t nbt_axis_u8(uint8_t v)
{
    int x = (int) v - 128;
    return (int8_t) (x < -127 ? -127 : x);
}

int8_t nbt_axis_s16(int32_t v)
{
    if (v > 32767)
        v = 32767;
    if (v < -32767)
        v = -32767;
    return (int8_t) (v / 256);
}

static uint32_t scale(int32_t v, int32_t min, int32_t max, uint32_t to)
{
    uint32_t span, off;
    if (v < min)
        v = min;
    if (v > max)
        v = max;
    span = (uint32_t) max - (uint32_t) min;
    off = (uint32_t) v - (uint32_t) min;
    while (span > 0xFFFFFFu) {
        span >>= 1;
        off >>= 1;
    }
    return (off * to + span / 2) / span;
}

int8_t nbt_axis_range(int32_t v, int32_t min, int32_t max)
{
    if (max <= min)
        return 0;
    return (int8_t) ((int32_t) scale(v, min, max, 254) - 127);
}

uint8_t nbt_trigger_range(int32_t v, int32_t min, int32_t max)
{
    if (max <= min)
        return 0;
    return (uint8_t) scale(v, min, max, 255);
}

uint32_t nbt_hat_bits(int dir)
{
    static const uint8_t bits[8] = {
        USBPAD_UP, USBPAD_UP | USBPAD_RIGHT, USBPAD_RIGHT, USBPAD_DOWN | USBPAD_RIGHT,
        USBPAD_DOWN, USBPAD_DOWN | USBPAD_LEFT, USBPAD_LEFT, USBPAD_UP | USBPAD_LEFT,
    };
    return dir >= 0 && dir < 8 ? bits[dir] : 0;
}

/* usbpad_core.c held_bit / stick_dpad / publish. */
static uint32_t held_bit(const struct usbpad_config *c, int a, int full, uint32_t held, uint32_t bit)
{
    if (a * 100 >= c->on_pct * full)
        return bit;
    if ((held & bit) && a * 100 > c->off_pct * full)
        return bit;
    return 0;
}

static uint32_t stick_dpad(const struct usbpad_config *c, int v, uint32_t held, uint32_t neg, uint32_t pos)
{
    return v < 0 ? held_bit(c, -v, 127, held, neg) : held_bit(c, v, 127, held, pos);
}

#define BUTTON_MASK ((1u << USBPAD_NBUTTONS) - 1)

void nbt_publish(const struct nbt_input *in, const struct usbpad_config *c,
                 struct nbt_publish_held *h, struct usbpad_state *o)
{
    h->stick = c->stick_dpad
        ? stick_dpad(c, in->lx, h->stick, USBPAD_LEFT, USBPAD_RIGHT) |
          stick_dpad(c, in->ly, h->stick, USBPAD_UP, USBPAD_DOWN)
        : 0;
    h->trig = held_bit(c, in->lt, 255, h->trig, USBPAD_L2) |
              held_bit(c, in->rt, 255, h->trig, USBPAD_R2);
    o->buttons = (in->buttons & BUTTON_MASK) | h->stick | h->trig;
    o->raw = in->raw;
    o->lx = in->lx < -127 ? -127 : in->lx;
    o->ly = in->ly < -127 ? -127 : in->ly;
    o->rx = in->rx < -127 ? -127 : in->rx;
    o->ry = in->ry < -127 ? -127 : in->ry;
    o->lt = in->lt;
    o->rt = in->rt;
}
