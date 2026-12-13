/* Xbox 360 wired controller ("XInput"): vendor interface FF/5D/01.
 *
 * Sources, Linux drivers/input/joystick/xpad.c at torvalds/linux@d48723711bae
 * (via the pad-protocols survey):
 *   match   :478-492  FF/5D/01 = wired pad (129 is the wireless receiver, a
 *                     different format: not matched). Linux also wants a
 *                     known vendor; we take clones too.
 *   start   :1789-1822 vendor IN request C1 01 0100 0000 0014, which some
 *                     third-party pads need before they stream; result ignored
 *   report  :884-951  xpad360_process_packet
 *   LED     :1674-1720 OUT 01 03 NN; NN 2..5 = "player 1..4: blink, then on"
 *
 * Input report, 20 bytes (anything with [0] != 0x00 is a status message:
 * LED state 01 03 NN, rumble 03 03 .., headset 08 03 .. -> not input):
 *   [0] 0x00  [1] 0x14 (length)
 *   [2] b0 Up  b1 Down  b2 Left  b3 Right  b4 Start  b5 Back  b6 LS  b7 RS
 *   [3] b0 LB  b1 RB  b2 Guide  b3 -  b4 A  b5 B  b6 X  b7 Y
 *   [4] LT  [5] RT                          0..255
 *   [6..7] LX  [8..9] LY  [10..11] RX  [12..13] RY   s16 LE, +Y = up
 *   [14..19] unused
 * raw = [2] | [3] << 8, bits as on the wire.
 */
#include <stddef.h>
#include "usbpad_internal.h"

struct xin_priv {
    uint8_t out_ok;         /* interrupt OUT exists and has not failed */
    int8_t  led;            /* player whose LED the pad shows, -1 = none yet */
};
USBPAD_STATIC_ASSERT(sizeof(struct xin_priv) <= USBPAD_DRV_PRIV, xin_priv_fits);

#define XIN_PRIV(d) ((struct xin_priv *) (void *) (d)->priv.w)

static int xin_match(const struct usbpad_iface *f)
{
    return f->cls == 0xFF && f->subclass == 0x5D && f->protocol == 0x01
        ? USBPAD_MATCH_CLASS : USBPAD_MATCH_NONE;
}

static int xin_start(struct usbpad_drv *d, const struct usbpad_xport *xp)
{
    struct xin_priv *p = XIN_PRIV(d);
    uint8_t buf[20];

    /* Linux sends this to every wired 360 pad and only warns on failure,
     * with a 25 ms timeout (xpad_start_input). We can't set one: on a pad
     * that NAKs it, attach waits the OS's own control timeout (UNVERIFIED
     * on TI; NetBSD's is 5 s; UNVERIFIED which clones NAK). Kept for every
     * VID, 045e too: many clones use Microsoft's 045e:028e. wIndex 0 as in
     * Linux. */
    if (xp && xp->control)
        (void) xp->control(xp->ctx, 0xC1, 0x01, 0x0100, 0x0000, buf, sizeof buf, NULL);
    p->out_ok = d->ifc->out.addr != 0 && xp && xp->intr_out;
    p->led = -1;
    return 0;
}

static int32_t s16le(const uint8_t *b)
{
    int32_t v = b[0] | b[1] << 8;
    return v >= 0x8000 ? v - 0x10000 : v;
}

static int xin_report(struct usbpad_drv *d, const uint8_t *b, unsigned n,
                      struct usbpad_input *in)
{
    static const uint32_t map[16] = {
        USBPAD_UP, USBPAD_DOWN, USBPAD_LEFT, USBPAD_RIGHT,
        USBPAD_START, USBPAD_SELECT, USBPAD_L3, USBPAD_R3,
        USBPAD_L1, USBPAD_R1, USBPAD_HOME, 0,
        USBPAD_SOUTH, USBPAD_EAST, USBPAD_WEST, USBPAD_NORTH,
    };
    uint32_t raw, out = 0;
    unsigned i;

    (void) d;
    if (n < 14 || b[0] != 0x00)
        return 0;
    raw = b[2] | (uint32_t) b[3] << 8;
    for (i = 0; i < 16; i++)
        if (raw & (1u << i))
            out |= map[i];
    in->buttons = out;
    in->raw = raw;
    in->lt = b[4];                          /* core derives L2/R2 from these */
    in->rt = b[5];
    in->lx = usbpad_axis_s16(s16le(b + 6));
    in->ly = usbpad_axis_s16(-s16le(b + 8));   /* +up on the wire -> +down */
    in->rx = usbpad_axis_s16(s16le(b + 10));
    in->ry = usbpad_axis_s16(-s16le(b + 12));
    return 1;
}

/* Player LED: once the core gives this pad a slot (and again if the slot
 * ever changes), send 01 03 (2 + player): quadrant 1 or 2 blinks, then
 * stays on, as Linux does. Until then the pad keeps its own "all blinking"
 * pattern, which reads as "not assigned yet". EBUSY: retry next poll; any
 * other error (no OUT endpoint, device gone): give up, input still works.
 * R10a (2026-11-14, CX II OS 6.4): the 8BitDo's LED from the main task was
 * queued (usbd_transfer said 2, TI's IN PROGRESS; d74a333 misread it as a
 * refusal). UNVERIFIED-ON-HW: that it completes and the pad lights up (the
 * trace's "out_done" record says it on the next run). */
static void xin_tick(struct usbpad_drv *d, const struct usbpad_xport *xp)
{
    struct xin_priv *p = XIN_PRIV(d);
    uint8_t pkt[3];
    int r;

    if (!p->out_ok || d->player < 0 || d->player == p->led)
        return;
    pkt[0] = 0x01;
    pkt[1] = 0x03;
    pkt[2] = (uint8_t) (2 + (d->player & 3));
    r = xp->intr_out(xp->ctx, pkt, sizeof pkt);
    if (r == 0)
        p->led = d->player;
    else if (r != USBPAD_EBUSY)
        p->out_ok = 0;
}

const struct usbpad_class usbpad_class_xinput = {
    "xinput", USBPAD_KIND_XINPUT, xin_match, xin_start, xin_report, xin_tick
};
