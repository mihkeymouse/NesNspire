/* Sony DualShock 4 (054c:05c4, 054c:09cc, and through Sony's DS4 USB
 * Wireless Adaptor 054c:0ba0) and DualSense (054c:0ce6, Edge 054c:0df2)
 * over USB. HID devices, but decoded from fixed layouts chosen by VID:PID
 * (USBPAD_MATCH_VIDPID beats the generic HID class's class score), so their
 * large report descriptors are never parsed.
 *
 * The adaptor sends the DS4's report 0x01 whether or not a pad is paired
 * with it; byte 31 (status[1]) bit 2 set means none is (Linux
 * dualshock4_dongle_parse_report: checked in the Linux 7.0 module, it
 * tests data[31] & 0x04 on a 64-byte report 0x01). Such a report, or one
 * too short to say, reads as no input at all: a mostly zero report would
 * otherwise be hat Up and both sticks up-left. The pad still counts as
 * attached (its "connected" toast comes when the adaptor is plugged in).
 * UNVERIFIED on hardware: the adaptor's own report descriptor and LED
 * output (Linux sends it the DS4 USB output report 0x05 too).
 *
 * Which interface (2026-11-15, real descriptors in tests/corpus/
 * cfg_sony_real.h): both pads are composite, interface 0 audio control
 * 01/01/00, 1 and 2 audio streaming 01/02/00 (isochronous only), 3 the HID
 * gamepad 03/00/00 (IN 0x84 / OUT 0x03, 64 bytes). TI's OS offers each
 * interface in turn, as NetBSD does (R10a's log: the 8BitDo's if0, if1,
 * if2, one after another, after the driver had taken if0), so the HID
 * interface is offered after the three audio ones. The driver answers 0 for
 * those (no class takes class 1, and the core turns down any interface
 * without an interrupt IN), so they stay free for any other driver (gpSP's
 * USB audio driver takes 01/02 streaming interfaces: see the README note of
 * 2026-11-15). The DualSense is a high-speed device; the DS4 full speed.
 *
 * Bring-up: none. Both stream report 0x01 on their own from the moment the
 * IN pipe is open (hid-playstation reads calibration / firmware / MAC
 * feature reports first, but only for its sensor and LED extras; input
 * needs none of them). Nothing is sent to the pad before input, and a pad
 * whose OUT can never be sent (no endpoint, the OS refusing the pipe or
 * every transfer) loses only its player lights.
 *
 * Sources, Linux drivers/hid/hid-playstation.c, git.kernel.org
 * torvalds/linux master, fetched 2026-11-14 (hid-sony.c no longer handles
 * these pads: it keeps the DS3 / Sixaxis / Navigation / Buzz):
 *   DS4 input 0x01, 64 B     struct dualshock4_input_report_usb :469-494,
 *                            decode :2389-2484
 *   DualSense input 0x01, 64 B  struct dualsense_input_report :245-266,
 *                            decode :1436-1507; Edge buttons :116-119
 *   button bits              DS_BUTTONS0/1/2 :98-113 (shared by the DS4)
 *   hat                      ps_gamepad_hat_mapping :579-582 (0 = N,
 *                            clockwise; 8 and above = centre)
 *   DS4 output 0x05, 32 B    :508-529, 2277-2360; player colours :2700-2718
 *   DualSense output 0x02, 63 B  :270-316, 1322-1360; player LEDs :1714-1735
 *                            (no lightbar reset needed on USB: :1687-1692)
 * Checked against real data: Android CTS's DualSense / DS4 USB report
 * descriptors and input vectors (tests/corpus/sony_cts.h): the descriptors'
 * report 0x01 puts every field this file reads where it reads it.
 *
 *   byte           DS4    DualSense
 *   LX LY RX RY    [1-4]  [1-4]   u8, centre 0x80, +Y already down
 *   L2 R2 analog   [8-9]  [5-6]   0..255
 *   btn0           [5]    [8]     b0-3 hat, b4 Square b5 Cross b6 Circle b7 Triangle
 *   btn1           [6]    [9]     b0 L1 b1 R1 b2 L2 b3 R2 b4 Share/Create
 *                                 b5 Options b6 L3 b7 R3
 *   btn2           [7]    [10]    b0 PS b1 touchpad click; DS4 b2-7 frame
 *                                 counter; DualSense b2 mic, Edge b4 Fn1
 *                                 b5 Fn2 b6 left paddle b7 right paddle
 *
 * raw bits: 0 Square 1 Cross 2 Circle 3 Triangle 4 L1 5 R1 6 L2 7 R2
 *   8 Share/Create 9 Options 10 L3 11 R3 12 PS 13 touchpad 14 mic (DualSense)
 *   15 Fn1 16 Fn2 17 left paddle 18 right paddle (Edge).
 * The digital L2/R2 bits go to raw only: the analog values drive USBPAD_L2/R2
 * through the core's threshold, as on every pad with analog triggers.
 *
 * Linux needs exactly 64 bytes; we only need the bytes we read (10 / 11),
 * so a backend that hands over a shorter transfer still works.
 */
#include <stddef.h>
#include <string.h>
#include "usbpad_internal.h"
#include "usbpad_desc.h"

#define SONY_VID 0x054c
#define SONY_DONGLE_PID     0x0ba0
#define DONGLE_STATUS1      31      /* report byte: status[1] */
#define DONGLE_NO_PAD       0x04    /* DS4_STATUS1_DONGLE_STATE */

struct sony_priv {
    uint8_t out_ok;         /* interrupt OUT exists and has not failed */
    int8_t  led;            /* player the lights show, -1 = none yet */
    uint8_t edge;           /* DualSense Edge: btn2 b4-7 are its extra buttons */
    uint8_t dongle;         /* DS4 USB Wireless Adaptor: check it has a pad */
    /* For the log (2026-11-15): what the pad sent and what became of the
     * lights, so a hardware run shows whether it streams with no packet
     * from the host (it should: nothing is ever sent before input). */
    uint8_t no_out;         /* why out_ok is 0: 1 no OUT endpoint/path, 2 failed */
    int8_t  out_err;        /* the intr_out error that stopped the lights */
    uint8_t first_len;      /* length of the first report, 0 = none yet */
    uint8_t first_id;
    uint16_t n_input, n_other, n_short, n_nopad, n_lights;
};
USBPAD_STATIC_ASSERT(sizeof(struct sony_priv) <= USBPAD_DRV_PRIV, sony_priv_fits);

#define SONY_PRIV(d) ((struct sony_priv *) (void *) (d)->priv.w)

static int sony_kind(uint16_t vid, uint16_t pid)
{
    const struct usbpad_known *k = vid == SONY_VID ? usbpad_known_lookup(vid, pid) : NULL;
    if (k && (k->kind == USBPAD_KIND_DS4 || k->kind == USBPAD_KIND_DUALSENSE))
        return k->kind;
    return USBPAD_KIND_NONE;
}

/* Only the HID interface (3 on both pads; 0-2 are audio). */
static int sony_match(const struct usbpad_iface *f)
{
    return f->cls == 3 && sony_kind(f->vid, f->pid) != USBPAD_KIND_NONE
        ? USBPAD_MATCH_VIDPID : USBPAD_MATCH_NONE;
}

static void inc16(uint16_t *v)
{
    if (*v != 0xFFFF)
        (*v)++;
}

static void put_kv(struct usbpad_text *t, const char *k, long v)
{
    usbpad_text_put(t, k);
    usbpad_text_dec(t, v);
}

/* "DualSense: 1234 reports" for the status page; the counters for the log. */
static void sony_diag(const struct usbpad_drv *d, int brief, struct usbpad_text *t)
{
    const struct sony_priv *p = (const struct sony_priv *) (const void *) d->priv.w;
    if (brief) {
        usbpad_text_put(t, d->kind == USBPAD_KIND_DUALSENSE ? "DualSense: " : "DualShock 4: ");
        if (p->n_input) {
            usbpad_text_dec(t, p->n_input);
            usbpad_text_put(t, p->n_input == 1 ? " report" : " reports");
        } else if (p->dongle && p->n_nopad) {
            usbpad_text_put(t, "adaptor, no pad paired");
        } else {
            usbpad_text_put(t, "no input yet");
        }
        return;
    }
    put_kv(t, "input=", p->n_input);
    put_kv(t, " other=", p->n_other);
    put_kv(t, " short=", p->n_short);
    if (p->dongle)
        put_kv(t, " nopad=", p->n_nopad);
    put_kv(t, " first_len=", p->first_len);
    if (p->first_len) {
        static const char hx[] = "0123456789abcdef";
        char h[3] = { hx[p->first_id >> 4], hx[p->first_id & 15], 0 };
        usbpad_text_put(t, " first_id=");
        usbpad_text_put(t, h);
    }
    put_kv(t, " lights=", p->n_lights);
    if (!p->out_ok)
        usbpad_text_put(t, p->no_out == 2 ? " lights_off=failed" : " lights_off=no_out");
    if (p->no_out == 2)
        put_kv(t, " out_err=", p->out_err);
}

static int sony_start(struct usbpad_drv *d, const struct usbpad_xport *xp)
{
    struct sony_priv *p = SONY_PRIV(d);
    const struct usbpad_iface *f = d->ifc;
    int kind = sony_kind(f->vid, f->pid);

    if (kind == USBPAD_KIND_NONE)
        return USBPAD_ENOTSUP;
    d->kind = (uint8_t) kind;
    d->diag = sony_diag;
    p->edge = f->pid == 0x0df2;             /* Linux reads b4-7 only then (is_edge) */
    p->dongle = f->pid == SONY_DONGLE_PID;
    /* The fixed USB input format needs neither a report-descriptor fetch
     * nor an output handshake. Avoid optional control requests: TI gives
     * them no caller-controlled timeout, so a silent pad could prevent
     * input and hold a callback inside this program during quit. */
    p->out_ok = f->out.addr != 0 && xp && xp->intr_out;
    p->no_out = p->out_ok ? 0 : 1;
    p->led = -1;
    return 0;
}

static int sony_report(struct usbpad_drv *d, const uint8_t *b, unsigned n,
                       struct usbpad_input *in)
{
    static const uint32_t map[15] = {
        USBPAD_WEST, USBPAD_SOUTH, USBPAD_EAST, USBPAD_NORTH,
        USBPAD_L1, USBPAD_R1, 0, 0,             /* digital L2/R2: raw only */
        USBPAD_SELECT, USBPAD_START, USBPAD_L3, USBPAD_R3,
        USBPAD_HOME, USBPAD_AUX, USBPAD_AUX,    /* PS, touchpad, mic */
    };
    struct sony_priv *p = SONY_PRIV(d);
    const uint8_t *btn;
    uint32_t raw, out;
    unsigned i;

    if (n >= 1 && !p->first_len) {
        p->first_len = (uint8_t) (n > 255 ? 255 : n);
        p->first_id = b[0];
    }
    if (n < 1 || b[0] != 0x01) {
        inc16(&p->n_other);             /* another report id: not input over USB */
        return 0;
    }
    if (d->kind == USBPAD_KIND_DUALSENSE) {
        if (n < 11) {
            inc16(&p->n_short);
            return 0;
        }
        btn = b + 8;
        raw = (btn[2] & 0x07u) << 12;
        if (p->edge)
            raw |= (uint32_t) (btn[2] >> 4) << 15;
        in->lt = b[5];
        in->rt = b[6];
    } else {
        if (p->dongle && (n <= DONGLE_STATUS1 || (b[DONGLE_STATUS1] & DONGLE_NO_PAD))) {
            memset(in, 0, sizeof *in);          /* no pad paired: nothing held */
            inc16(&p->n_nopad);
            return 0;
        }
        if (n < 10) {
            inc16(&p->n_short);
            return 0;
        }
        btn = b + 5;
        raw = (btn[2] & 0x03u) << 12;           /* b2-7: frame counter */
        in->lt = b[8];
        in->rt = b[9];
    }
    raw |= (uint32_t) (btn[0] >> 4) | (uint32_t) btn[1] << 4;
    out = usbpad_hat_bits(btn[0] & 0x0F);       /* 8..15 = centre -> 0 */
    for (i = 0; i < 15; i++)
        if (raw & (1u << i))
            out |= map[i];
    in->buttons = out;
    in->raw = raw;
    in->lx = usbpad_axis_u8(b[1]);
    in->ly = usbpad_axis_u8(b[2]);
    in->rx = usbpad_axis_u8(b[3]);
    in->ry = usbpad_axis_u8(b[4]);
    inc16(&p->n_input);
    return 1;
}

/* Player lights, once the core gives this pad a slot (and again if the slot
 * ever changes): PS4/PS5 console colours at Linux's 25% brightness (blue,
 * red, green, pink: low, because the calculator's VBUS budget is unknown),
 * plus the DualSense's centred player-LED pattern ("--x--", "-x-x-").
 * DS4: valid_flag0 = motor | lightbar, motors 0 (Linux always sends both:
 * some third-party pads drop one without the other). DualSense: valid_flag1
 * = lightbar | player indicator. EBUSY: retry next poll; other errors: give
 * up, input still works. UNVERIFIED-ON-HW: interrupt OUT through Backend A
 * from the main task. */
static void sony_tick(struct usbpad_drv *d, const struct usbpad_xport *xp)
{
    static const uint8_t rgb[4][3] = {
        { 0x00, 0x00, 0x40 }, { 0x40, 0x00, 0x00 }, { 0x00, 0x40, 0x00 }, { 0x20, 0x00, 0x20 },
    };
    static const uint8_t leds[4] = { 0x04, 0x0A, 0x15, 0x1B };
    struct sony_priv *p = SONY_PRIV(d);
    uint8_t pkt[63];
    unsigned n, pl;
    int r;

    if (!p->out_ok || d->player < 0 || d->player == p->led)
        return;
    pl = (unsigned) d->player & 3;
    memset(pkt, 0, sizeof pkt);
    if (d->kind == USBPAD_KIND_DUALSENSE) {
        pkt[0] = 0x02;                          /* report id, then common: */
        pkt[2] = 0x04 | 0x10;                   /* valid_flag1 */
        pkt[44] = leds[pl];                     /* player_leds */
        memcpy(pkt + 45, rgb[pl], 3);           /* lightbar R G B */
        n = 63;
    } else {
        pkt[0] = 0x05;
        pkt[1] = 0x03;                          /* valid_flag0 */
        memcpy(pkt + 6, rgb[pl], 3);            /* lightbar R G B */
        n = 32;
    }
    r = xp->intr_out(xp->ctx, pkt, n);
    if (r == 0) {
        p->led = d->player;
        inc16(&p->n_lights);
    } else if (r != USBPAD_EBUSY) {
        p->out_ok = 0;                          /* input goes on without lights */
        p->no_out = 2;
        p->out_err = (int8_t) r;
    }
}

const struct usbpad_class usbpad_class_sony = {
    "sony", USBPAD_KIND_DS4, sony_match, sony_start, sony_report, sony_tick
};
