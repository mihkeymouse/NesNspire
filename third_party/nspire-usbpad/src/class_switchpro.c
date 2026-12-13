/* Nintendo Switch Pro Controller over USB (057e:2009, also the many third-
 * party pads that present themselves as one, e.g. 8BitDo pads in Switch
 * mode), its only interface: HID 03/00/00, interrupt IN 0x81 and OUT 0x01,
 * 64 bytes, bInterval 8 (a real pad's descriptors: tmk's gist,
 * tests/corpus/switchpro_cfg_tmk.h and switchpro_rdesc.h).
 *
 * Protocol facts from Linux drivers/hid/hid-nintendo.c, git.kernel.org
 * torvalds/linux master, fetched 2026-11-14 (line numbers in that file):
 *   - report / command ids        :59-114 (0x81 = reply to 0x80 xx)
 *   - button bits                 :350-371, Pro mapping :427-442 (A east,
 *                                 B south, X north, Y west, Capture BTN_Z)
 *   - 0x30/0x21 layout            :539-568 (struct joycon_input_report; 0x21:
 *                                 [13] ack, MSB 1 = ACK, [14] subcommand id)
 *   - USB command + subcommand    :974-1022 (packet number 0..15)
 *   - default stick calibration   :1163-1178, mapping :1387, Y negated :1684-1718
 *   - D-pad (left/up win)         :1720-1739
 *   - player LEDs                 :581-592, :1025-1036
 *   - init order                  :2526-2646 (80 02, 80 03 optional, 80 02,
 *                                 80 04 no reply; ... report mode 0x30)
 *   - reply matching              :2667-2712 (81 xx by command; 21 by id)
 * Neutral rumble bytes 00 01 40 40 00 01 40 40: dekuNukem
 * Nintendo_Switch_Reverse_Engineering bluetooth_hid_notes.md. Simple-mode
 * 0x3f layout: SDL src/joystick/hidapi/SDL_hidapi_switch.c (main, fetched
 * 2026-11-14) SwitchSimpleStatePacket_t :159-165, HandleSimpleControllerState
 * :2306-2400; SDL also says some 8BitDo pads never answer 80 03 (:720-723).
 *
 * Handshake (each step: send, wait for the reply, retry; never blocks):
 *   80 02 -> 81 02      handshake
 *   80 03 -> 81 03      3 Mbit UART (optional: Linux carries on without it,
 *                       so it gets one try only, not SW_TRIES)
 *   80 02 -> 81 02      handshake again
 *   80 04               USB only, no timeout (no reply; else the pad falls
 *                       back to Bluetooth after a while)
 *   01 PP <rumble> 03 30 -> 21 .. .. 03   full report mode 0x30
 *   then, once core gives the pad a player slot:
 *   01 PP <rumble> 30 LL -> 21 .. .. 30   player LEDs (P1 0x1, P2 0x3)
 * What else the pad may send meanwhile, and what it does here: 81 01 (its
 * connection status, also sent on its own) and any other 81 xx: noted, no
 * input; 0x3f simple reports: decoded as input; 0x30 / 0x31 / 0x21 full
 * reports: decoded as input, and full reports while 80 02 / 80 03 / 80 02
 * are still waiting mean the pad is already handshaken (a second session
 * without a replug): the rest of the handshake is skipped, 80 04 still goes
 * (2026-11-15).
 * start() sends the first 80 02 and keeps the attach even if OUT fails:
 * simple-mode (0x3f) or full-mode input can already be streaming. With no
 * interrupt OUT endpoint, or when the OS refuses the first 80 02 at once,
 * start() sends the whole handshake as HID SET_REPORTs on EP0 instead
 * (sw_by_ctl, 2026-11-14), and then has no OUT for later steps (no LEDs).
 * R10a (2026-11-14): d74a333 took the OS's "queued" (2) for a refusal of
 * the first 80 02, refused the attach, and the OS halted its host.
 * tick() runs the rest. Timeouts are
 * counted in usbpad_poll() calls (the class has no clock); a step that
 * never gets its reply is given up after SW_TRIES and the next one is
 * tried anyway (best effort: input decodes whenever 0x3f/0x30/0x21 arrive).
 * Once running, SW_STALL_POLLS polls without any report restart the
 * handshake, at most SW_MAX_RESTARTS times; then SW_STALL_POLLS more of
 * silence and the pad is failed (usbpad_drv_fail) like the OUT-dead case.
 * If intr_out fails (anything but EBUSY) the class stops sending and keeps
 * decoding: a pad already in mode 0x30 goes on streaming. Once no input
 * report has come for SW_STALL_POLLS polls in that state, the pad can't
 * work without the handshake, so it calls usbpad_drv_fail(): core drops
 * the pad and posts USBPAD_EV_UNSUPPORTED "Switch Pro".
 *
 * Sticks use hid-nintendo's default calibration (centre 2000, 500..3500 of
 * 0..4095). Reading the factory/user calibration from SPI flash (subcommand
 * 0x10) is not done. UNVERIFIED: how close real pads (and clones) are to
 * those defaults; core's 50 % stick->D-pad threshold leaves a wide margin.
 * UNVERIFIED on hardware: all OUT on Backend A; that replies are not lost
 * between start() and the port going live (lost ones are retried); short
 * (exact-length) OUT reports as Linux sends them, where SDL pads to 64.
 */
#include <string.h>
#include "usbpad_internal.h"
#include "usbpad_desc.h"

#define JC_OUT_SUBCMD    0x01        /* rumble + subcommand */
#define JC_OUT_USB_CMD   0x80
#define JC_IN_SUBCMD     0x21
#define JC_IN_FULL       0x30
#define JC_IN_MCU        0x31
#define JC_IN_SIMPLE     0x3F
#define JC_IN_USB_REPLY  0x81
#define JC_SUB_MODE      0x03
#define JC_SUB_LEDS      0x30

/* Timeouts, in usbpad_poll() calls (~16.7 ms each at 60 polls/s). */
#define SW_REPLY_POLLS   30          /* per try; Linux waits 1 s per try */
#define SW_TRIES         3           /* Linux: 2 tries */
#define SW_NOTO_POLLS    6           /* after 80 04 (Linux waits HZ/10) */
#define SW_STALL_POLLS   240         /* 0x30 streams every few ms; 4 s of nothing */
#define SW_MAX_RESTARTS  3

/* hid-nintendo button word (bytes 3..5 of the report, little endian) */
#define JC_Y      (1u << 0)
#define JC_X      (1u << 1)
#define JC_B      (1u << 2)
#define JC_A      (1u << 3)
#define JC_R      (1u << 6)
#define JC_ZR     (1u << 7)
#define JC_MINUS  (1u << 8)
#define JC_PLUS   (1u << 9)
#define JC_RSTICK (1u << 10)
#define JC_LSTICK (1u << 11)
#define JC_HOME   (1u << 12)
#define JC_CAP    (1u << 13)
#define JC_DOWN   (1u << 16)
#define JC_UP     (1u << 17)
#define JC_RIGHT  (1u << 18)
#define JC_LEFT   (1u << 19)
#define JC_L      (1u << 22)
#define JC_ZL     (1u << 23)

enum { SW_HS1, SW_BAUD, SW_HS2, SW_NOTO, SW_MODE, SW_RUN, SW_LEDS, SW_DEAD };

struct sw {
    uint8_t  step;           /* SW_* */
    uint8_t  sent;           /* this step's packet was accepted by intr_out */
    uint8_t  tries;          /* accepted sends of this step */
    uint8_t  pnum;           /* subcommand packet number, 0..15 */
    uint16_t wait;           /* polls since the accepted send */
    uint16_t idle;           /* polls since the last report of any kind */
    uint16_t quiet;          /* polls since the last input report (0x3f/30/21/31) */
    uint8_t  rx_usb;         /* report(): bit n = "81 0n" seen since the send */
    uint8_t  rx_sub;         /* report(): id of the last 0x21 reply, 0 = none */
    uint8_t  rx_full;        /* report(): a 0x30 report arrived since the send */
    uint8_t  restarts;
    int8_t   leds;           /* player whose LED pattern is set, -1 = none */
    int8_t   err;            /* intr_out error that stopped OUT (SW_DEAD) */
    uint8_t  via_ctl;        /* start() sent the handshake as HID SET_REPORTs */
    /* What the pad sent, for the log (2026-11-15): settles on hardware
     * whether it answers each 80 xx, streams 0x30 and when, sends 0x3f. */
    uint8_t  usb_seen;       /* bit n: an 81 0n ever came (n 1..7) */
    uint8_t  first_id;       /* id of the first report (0 = none yet) */
    uint8_t  first_step;     /* step the first report came in */
    uint8_t  input_step;     /* step the first input report came in, 0xFF none */
    uint8_t  skipped;        /* full reports came during 80 02/03/02: skipped */
    uint16_t n_usb, n_sub, n_full, n_simple, n_other;
};
USBPAD_STATIC_ASSERT(sizeof(struct sw) <= USBPAD_DRV_PRIV, sw_fits);

#define SW(d) ((struct sw *) (void *) (d)->priv.w)

struct sw_cal { int32_t min, center, max; };
static const struct sw_cal sw_cal_default = { 500, 2000, 3500 };

static int sw_match(const struct usbpad_iface *f)
{
    const struct usbpad_known *k = usbpad_known_lookup(f->vid, f->pid);
    return k && k->kind == USBPAD_KIND_SWITCHPRO && f->cls == 3
        ? USBPAD_MATCH_VIDPID : USBPAD_MATCH_NONE;
}

/* Out of OUT paths: stop sending (sw_tick gives the pad up if it then stays
 * silent). */
static void sw_dead(struct sw *s, int err)
{
    s->step = SW_DEAD;
    s->err = (int8_t) err;
}

static void sw_enter(struct sw *s, uint8_t step)
{
    s->step = step;
    s->sent = 0;
    s->tries = 0;
    s->wait = 0;
}

/* Accepted sends a step gets before it is given up (and the next tried). */
static uint8_t sw_tries(uint8_t step)
{
    return step == SW_BAUD ? 1 : SW_TRIES;     /* 80 03 is optional (see the top) */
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

static void sw_diag(const struct usbpad_drv *drv, int brief, struct usbpad_text *t)
{
    static const char *const names[] = { "handshake", "baud rate", "handshake 2", "USB mode",
                                        "input mode", "ready", "player light", "output unavailable" };
    static const char *const shorts[] = { "hs1", "baud", "hs2", "noto", "mode", "run", "leds",
                                         "dead" };
    const struct sw *s = (const struct sw *) (const void *) drv->priv.w;
    unsigned i;
    usbpad_text_put(t, "Switch Pro: ");
    if (s->step == SW_DEAD && s->via_ctl)
        usbpad_text_put(t, "started by control requests");
    else
        usbpad_text_put(t, names[s->step < 8 ? s->step : SW_DEAD]);
    if (brief)
        return;
    put_kv(t, " tries=", s->tries);
    put_kv(t, " quiet=", s->quiet);
    put_kv(t, " error=", s->err);
    put_kv(t, " restarts=", s->restarts);
    /* What came: "81=02,03" the commands answered, then counts by id. */
    usbpad_text_put(t, " got 81=");
    if (!s->usb_seen)
        usbpad_text_put(t, "-");
    for (i = 1; i < 8; i++)
        if (s->usb_seen & (1u << i)) {
            usbpad_text_put(t, "0");
            usbpad_text_dec(t, (long) i);
            if (s->usb_seen >> (i + 1))
                usbpad_text_put(t, ",");
        }
    put_kv(t, "/", s->n_usb);
    put_kv(t, " 21=", s->n_sub);
    put_kv(t, " 30=", s->n_full);
    put_kv(t, " 3f=", s->n_simple);
    put_kv(t, " other=", s->n_other);
    usbpad_text_put(t, " first=");
    if (s->first_id) {
        static const char hx[] = "0123456789abcdef";
        char h[3] = { hx[s->first_id >> 4], hx[s->first_id & 15], 0 };
        usbpad_text_put(t, h);
        usbpad_text_put(t, "@");
        usbpad_text_put(t, shorts[s->first_step < 8 ? s->first_step : SW_DEAD]);
    } else {
        usbpad_text_put(t, "-");
    }
    usbpad_text_put(t, " input@");
    usbpad_text_put(t, s->input_step < 8 ? shorts[s->input_step] : "-");
    if (s->skipped)
        usbpad_text_put(t, " skipped");
    if (s->via_ctl)
        usbpad_text_put(t, " ep0");
}

/* Build and send the packet of the current step. 0 / USBPAD_EBUSY / error. */
static int sw_send(struct usbpad_drv *drv, const struct usbpad_xport *xp)
{
    static const uint8_t usb_cmd[SW_MODE] = { 0x02, 0x03, 0x02, 0x04 };
    struct sw *s = SW(drv);
    uint8_t pkt[12] = { JC_OUT_SUBCMD, 0, 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40, 0, 0 };
    unsigned len = sizeof pkt;
    int r;

    if (s->step < SW_MODE) {
        pkt[0] = JC_OUT_USB_CMD;
        pkt[1] = usb_cmd[s->step];
        len = 2;
    } else {
        pkt[1] = s->pnum;
        if (s->step == SW_MODE) {
            pkt[10] = JC_SUB_MODE;
            pkt[11] = JC_IN_FULL;
        } else {                        /* SW_LEDS: Nintendo's patterns 1..4 */
            static const uint8_t led[4] = { 0x01, 0x03, 0x07, 0x0F };
            pkt[10] = JC_SUB_LEDS;
            pkt[11] = led[drv->player & 3];
        }
    }
    r = xp->intr_out(xp->ctx, pkt, len);
    if (r == 0) {
        s->sent = 1;
        s->tries++;
        s->wait = 0;
        s->rx_usb = s->rx_sub = s->rx_full = 0;
        if (len > 2)
            s->pnum = (uint8_t) ((s->pnum + 1) & 0x0F);
    }
    return r;
}

/* The whole USB handshake from start(), as HID SET_REPORT(Output) on EP0:
 * the HID way to send output reports to a pad with no interrupt OUT
 * endpoint, and the fallback when the OS refused the interrupt OUT. The
 * replies can't be waited for here (start() may block only on EP0, and the
 * IN pipe isn't open yet), so the commands go back to back in Linux's
 * order (hid-nintendo joycon_init: handshake, 3 Mbit, handshake, no
 * timeout), then full report mode. 80 03 is optional there too: a refusal
 * of it is ignored. 0 when the rest were accepted. Each goes as the whole
 * 64-byte report (id + 63 bytes, zero-filled) the pad's report descriptor
 * declares for outputs 0x01 and 0x80 (tests/corpus/switchpro_rdesc.h): a
 * SET_REPORT's wLength is the report's size (HID 1.11 7.2.2), and a strict
 * firmware may refuse a short one; zeros after the command are what SDL
 * sends on interrupt OUT too (it pads every USB packet to 64). UNVERIFIED on
 * hardware: that a pad started this way streams 0x30 without having had its
 * replies read. */
#define SW_REPORT_LEN 64
static int sw_by_ctl(struct usbpad_drv *drv, const struct usbpad_xport *xp)
{
    static const uint8_t usb_cmd[4] = { 0x02, 0x03, 0x02, 0x04 };
    static const uint8_t mode[12] = { JC_OUT_SUBCMD, 0, 0x00, 0x01, 0x40, 0x40, 0x00, 0x01,
                                      0x40, 0x40, JC_SUB_MODE, JC_IN_FULL };
    struct sw *s = SW(drv);
    uint8_t pkt[SW_REPORT_LEN];
    unsigned i;
    int r;

    if (!xp->set_report)
        return USBPAD_ENOTSUP;
    for (i = 0; i < sizeof usb_cmd; i++) {
        memset(pkt, 0, sizeof pkt);
        pkt[0] = JC_OUT_USB_CMD;
        pkt[1] = usb_cmd[i];
        r = xp->set_report(xp->ctx, pkt, sizeof pkt);
        if (r && i != 1)
            return r;
    }
    memset(pkt, 0, sizeof pkt);
    memcpy(pkt, mode, sizeof mode);
    pkt[1] = s->pnum;
    s->pnum = (uint8_t) ((s->pnum + 1) & 0x0F);
    return xp->set_report(xp->ctx, pkt, sizeof pkt);
}

static int sw_start(struct usbpad_drv *drv, const struct usbpad_xport *xp)
{
    struct sw *s = SW(drv);
    int r;

    drv->diag = sw_diag;
    s->leds = -1;
    s->input_step = 0xFF;
    if (!xp->intr_out || drv->ifc->out.addr == 0) {
        s->via_ctl = sw_by_ctl(drv, xp) == 0;
        sw_dead(s, USBPAD_ENOEP);
        return 0;                      /* simple input may already be streaming */
    }
    sw_enter(s, SW_HS1);
    r = sw_send(drv, xp);               /* first 80 02 */
    if (r < 0 && r != USBPAD_EBUSY) {
        /* Refused at once: the same packets on EP0 instead (the order the
         * candidates are tried in; the trace says which one went out). */
        s->via_ctl = sw_by_ctl(drv, xp) == 0;
        sw_dead(s, r);
    }
    return 0;                          /* open IN even if the handshake failed */
}

/* 0..4095 -> -127..127 around the calibration centre (hid-nintendo's
 * joycon_map_stick_val, scaled to 127 instead of 32767). */
static int8_t sw_axis(int32_t v, const struct sw_cal *c)
{
    int32_t r = v > c->center
        ? (v - c->center) * 127 / (c->max - c->center)
        : -((c->center - v) * 127 / (c->center - c->min));
    return (int8_t) (r > 127 ? 127 : r < -127 ? -127 : r);
}

static void sw_decode(const uint8_t *b, struct usbpad_input *in)
{
    uint32_t w = b[3] | (uint32_t) b[4] << 8 | (uint32_t) b[5] << 16, o = 0;

    if (w & JC_A)      o |= USBPAD_EAST;    /* positional, like Linux BTN_EAST */
    if (w & JC_B)      o |= USBPAD_SOUTH;
    if (w & JC_X)      o |= USBPAD_NORTH;
    if (w & JC_Y)      o |= USBPAD_WEST;
    if (w & JC_L)      o |= USBPAD_L1;
    if (w & JC_R)      o |= USBPAD_R1;
    if (w & JC_ZL)     o |= USBPAD_L2;      /* digital triggers */
    if (w & JC_ZR)     o |= USBPAD_R2;
    if (w & JC_MINUS)  o |= USBPAD_SELECT;
    if (w & JC_PLUS)   o |= USBPAD_START;
    if (w & JC_LSTICK) o |= USBPAD_L3;
    if (w & JC_RSTICK) o |= USBPAD_R3;
    if (w & JC_HOME)   o |= USBPAD_HOME;
    if (w & JC_CAP)    o |= USBPAD_AUX;
    if (w & JC_LEFT)       o |= USBPAD_LEFT;
    else if (w & JC_RIGHT) o |= USBPAD_RIGHT;
    if (w & JC_UP)         o |= USBPAD_UP;
    else if (w & JC_DOWN)  o |= USBPAD_DOWN;
    in->buttons = o;
    in->raw = w;
    /* 12-bit sticks: X = b0 | (b1 & 0xF) << 8, Y = b1 >> 4 | b2 << 4; +y up */
    in->lx = sw_axis(b[6] | (b[7] & 0x0F) << 8, &sw_cal_default);
    in->ly = (int8_t) -sw_axis(b[7] >> 4 | b[8] << 4, &sw_cal_default);
    in->rx = sw_axis(b[9] | (b[10] & 0x0F) << 8, &sw_cal_default);
    in->ry = (int8_t) -sw_axis(b[10] >> 4 | b[11] << 4, &sw_cal_default);
    in->lt = in->rt = 0;
}

static int sw_report(struct usbpad_drv *drv, const uint8_t *b, unsigned len,
                     struct usbpad_input *in)
{
    struct sw *s = SW(drv);

    if (len < 2)
        return 0;
    s->idle = 0;
    if (!s->first_id) {
        s->first_id = b[0] ? b[0] : 0xFF;
        s->first_step = s->step;
    }
    switch (b[0]) {
    case JC_IN_SIMPLE: {
        /* USB simple mode (SDL's SwitchSimpleStatePacket_t and
         * HandleSimpleControllerState): two button bytes, hat, then four
         * little-endian unsigned axes centred at 0x8000. These reports
         * remain usable even when the output handshake is unavailable. */
        static const uint32_t bits[16] = {
            USBPAD_SOUTH, USBPAD_EAST, USBPAD_WEST, USBPAD_NORTH,
            USBPAD_L1, USBPAD_R1, USBPAD_L2, USBPAD_R2,
            USBPAD_SELECT, USBPAD_START, USBPAD_L3, USBPAD_R3,
            USBPAD_HOME, USBPAD_AUX, 0, USBPAD_R2
        };
        unsigned i;
        int8_t axes[4];
        uint32_t raw;
        if (len < 12)
            return 0;
        raw = b[1] | (uint32_t) b[2] << 8;
        in->buttons = usbpad_hat_bits(b[3]);
        for (i = 0; i < 16; i++)
            if (raw & (1u << i))
                in->buttons |= bits[i];
        for (i = 0; i < 4; i++)
            axes[i] = usbpad_axis_s16((int32_t) (b[4 + 2 * i] | b[5 + 2 * i] << 8) - 32768);
        in->raw = raw;
        in->lx = axes[0]; in->ly = axes[1]; in->rx = axes[2]; in->ry = axes[3];
        in->lt = in->rt = 0;
        s->quiet = 0;
        inc16(&s->n_simple);
        if (s->input_step == 0xFF)
            s->input_step = s->step;
        return 1;
    }
    case JC_IN_USB_REPLY:
        inc16(&s->n_usb);
        if (b[1] >= 1 && b[1] <= 7) {
            s->rx_usb |= (uint8_t) (1u << b[1]);
            s->usb_seen |= (uint8_t) (1u << b[1]);
        }
        return 0;
    case JC_IN_SUBCMD:                  /* [13] ACK bit, [14] subcommand id */
        inc16(&s->n_sub);
        if (len >= 15 && (b[13] & 0x80) && b[14] != 0)
            s->rx_sub = b[14];
        break;
    case JC_IN_FULL:
        if (len < 12) {
            inc16(&s->n_other);
            return 0;
        }
        inc16(&s->n_full);
        s->rx_full = 1;
        break;
    case JC_IN_MCU:
        inc16(&s->n_full);
        break;
    default:
        inc16(&s->n_other);
        return 0;
    }
    if (len < 12)
        return 0;
    s->quiet = 0;
    if (s->input_step == 0xFF)
        s->input_step = s->step;
    sw_decode(b, in);
    return 1;
}

/* Has the current step got what it waits for? */
static int sw_done(const struct sw *s)
{
    switch (s->step) {
    case SW_HS1:
    case SW_HS2:  return (s->rx_usb >> 2) & 1;
    case SW_BAUD: return (s->rx_usb >> 3) & 1;
    case SW_NOTO: return s->wait >= SW_NOTO_POLLS;   /* no reply exists */
    case SW_MODE: return s->rx_sub == JC_SUB_MODE || s->rx_full;
    case SW_LEDS: return s->rx_sub == JC_SUB_LEDS;
    default:      return 0;
    }
}

static void sw_tick(struct usbpad_drv *drv, const struct usbpad_xport *xp)
{
    struct sw *s = SW(drv);
    int r;

    if (s->idle < 0xFFFF)
        s->idle++;
    if (s->quiet < 0xFFFF)
        s->quiet++;
    if (s->step == SW_DEAD) {
        /* > as for idle: that many polls without input since OUT died */
        if (s->quiet > SW_STALL_POLLS)
            usbpad_drv_fail(drv, s->err);
        return;
    }
    if (s->step < SW_NOTO && s->rx_full) {
        /* Full 0x30 reports while 80 02 / 80 03 / 80 02 still wait: the
         * pad is handshaken already (it kept its USB session, e.g. the
         * program restarted with the pad plugged in): input is flowing, so
         * don't spend up to 2 s on replies that may never come. 80 04 still
         * goes (it costs nothing and keeps the pad on USB). */
        s->skipped = 1;
        sw_enter(s, SW_NOTO);
    } else if (s->sent) {
        s->wait++;
        if (sw_done(s) || (s->wait >= SW_REPLY_POLLS && s->tries >= sw_tries(s->step))) {
            /* done, or given up: go on (best effort) */
            if (s->step == SW_LEDS)
                s->leds = drv->player;
            sw_enter(s, s->step == SW_LEDS ? SW_RUN : (uint8_t) (s->step + 1));
            if (s->step == SW_RUN)
                s->idle = 1;            /* a full stall window from here; this
                                           poll counts, as after a report */
        } else if (s->wait >= SW_REPLY_POLLS) {
            s->sent = 0;                /* resend below */
        } else {
            return;
        }
    }
    if (s->step == SW_RUN) {
        /* idle counts the poll whose report reset it: > = that many polls
         * with no report at all */
        if (s->idle > SW_STALL_POLLS && s->restarts < SW_MAX_RESTARTS) {
            s->restarts++;
            s->leds = -1;               /* a pad that reset lost its LEDs too */
            sw_enter(s, SW_HS1);
        } else if (s->idle > SW_STALL_POLLS) {
            /* Restarts used up and the pad is still silent (a stalled IN
             * pipe, a pad that stopped answering): nothing left to try.
             * Without this it would stay "connected" with its last buttons. */
            usbpad_drv_fail(drv, USBPAD_ETIMEDOUT);
            return;
        } else if (drv->player >= 0 && drv->player != s->leds) {
            sw_enter(s, SW_LEDS);
        } else {
            return;
        }
    }
    r = sw_send(drv, xp);
    if (r < 0 && r != USBPAD_EBUSY)
        sw_dead(s, r);
}

const struct usbpad_class usbpad_class_switchpro = {
    "switchpro", USBPAD_KIND_SWITCHPRO, sw_match, sw_start, sw_report, sw_tick,
};
