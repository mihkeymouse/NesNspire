/* Xbox One / Xbox Series wired controllers (GIP, interface FF/47/D0,
 * interface 0 only).
 *
 * Protocol facts from Linux drivers/input/joystick/xpad.c (git.kernel.org
 * torvalds/linux master, fetched 2026-11-14; earlier notes cite d48723711bae):
 *   - GIP constants and init packets   xpad.c:608-741
 *   - per-pad flags (Share, delay-init) xpad.c:40-74, 110-413
 *   - init sender (seq at byte 2)       xpad.c:1267-1302
 *   - audio interface off, guide ACK    xpad.c:1491-1540
 *   - 0x20 input / 0x07 guide decode    xpad.c:1048-1160 (triggers 0..1023)
 *   - interface 0 only                  xpad.c:2124-2133
 * and from published traffic: a PDP wired pad (0e6f:02a1) captured with
 * USBPcap (github.com/cathery/sys-con issue 203, tests/corpus/gip_real.h):
 * input 0x20 is 18 bytes and sent on change only, the guide message is
 * 07 20 ss 02 0x 5b (options 0x20: no ACK asked), messages carry a client
 * id in the low nibble of byte 1 (a headset plugged into the pad announces
 * itself as 02 21 ..); quantus/xbox-one-controller-protocol (README): the
 * pad sends the 0x02 announce "periodically when controller is connected
 * but not started", nothing else until it gets power-on.
 *
 * Every GIP message starts [cmd][options|client][seq][payload length].
 *
 * Flow (never blocks the main task; bounded everywhere):
 *   start()  (OS USB task, attach) checks there is an interrupt OUT, turns
 *            the audio interface off (SET_INTERFACE 1/0, as xpad), then
 *            sends the init packets that apply to this pad (power-on, LED
 *            on, auth done, vendor extras) back to back from the USB task.
 *            Only one OUT is in flight at a time, so while the backend says
 *            EBUSY it waits for the previous one with a GET_DESCRIPTOR
 *            (DEVICE) request (the pad answered that one during
 *            enumeration and in the backend's calibration), at most
 *            GIP_START_WAITS of them; whatever is left goes from tick().
 *            A genuine OUT error in start() does not refuse the attach:
 *            tick() retries. R10a's apparent MAIN refusal was actually
 *            queued status 2, misread with the SDK's NetBSD status enum;
 *            Backend A now validates and uses the captured TI meanings.
 *   tick()   (main task) sends what start() left, then Guide ACKs. Bring-up
 *            watch, in rounds (a round = the whole init again):
 *            - the pad has sent nothing at all GIP_SILENT_POLLS after a
 *              round began: next round;
 *            - it still announces GIP_GRACE_POLLS after a power-on went out,
 *              with no input since: power-on was not taken: next round;
 *            - after GIP_ROUNDS rounds either way: usbpad_drv_fail
 *              (USBPAD_ETIMEDOUT): the core posts UNSUPPORTED, the device
 *              stays the driver's (dead) until it is unplugged.
 *            An announce after the pad streamed means it restarted: init
 *            again, at most GIP_MAX_RESTARTS times (xpad repeats the whole
 *            init on every open, so a repeat is harmless).
 *            OUT errors (not EBUSY): retried GIP_OUT_RETRY_POLLS later, at
 *            most GIP_OUT_ERRS in all, then OUT stops; a pad that never got
 *            power-on out is failed then (it can't stream), one that did
 *            keeps decoding (only LED/auth/ACKs were lost).
 *   report() pure decode; records what tick() needs (announce, ACK, the
 *            bring-up counters).
 * Every state shows in usbpad_diag() ("gip vvvv:pppp: ...") and, short, in
 * usbpad_detail().
 *
 * UNVERIFIED on hardware: delivery of these OUT packets on Backend A;
 * whether an OUT can complete while the USB task waits in a control
 * request (else start() sends only the first packet); that real pads keep
 * announcing until power-on (quantus) at a rate the grace window fits; the
 * Xbox Series pads' input (the PDP capture is an Xbox One pad; Linux reads
 * the Series the same way).
 */
#include <string.h>
#include "usbpad_internal.h"
#include "usbpad_desc.h"

#define GIP_CMD_ACK       0x01
#define GIP_CMD_ANNOUNCE  0x02
#define GIP_CMD_STATUS    0x03
#define GIP_CMD_GUIDE     0x07     /* GIP_CMD_VIRTUAL_KEY */
#define GIP_CMD_INPUT     0x20
#define GIP_OPT_ACK       0x10
#define GIP_OPT_INTERNAL  0x20

#define GIP_MAX_RESTARTS    3      /* re-inits after a re-announce once streaming */
#define GIP_ANNOUNCE_POLLS  60     /* delay-init pads: wait this many polls
                                      (~1 s at 60 Hz) for the announce, then
                                      init anyway (it may have been lost) */
#define GIP_GRACE_POLLS     45     /* an announce this long after power-on went
                                      out (and no input): power-on not taken */
#define GIP_SILENT_POLLS    120    /* ~2 s of nothing at all after a round began */
#define GIP_ROUNDS          4      /* init rounds before giving up on a pad
                                      that never starts (~8 s at most) */
#define GIP_OUT_ERRS        4      /* OUT errors before OUT is given up */
#define GIP_OUT_RETRY_POLLS 30     /* wait after an OUT error */
#define GIP_START_WAITS     12     /* start(): control requests spent waiting
                                      for the OUT pipe */

/* Init packets in xpad's order (xpad.c:726-741). vid/pid 0 = any; byte 2 is
 * replaced by the host sequence number when sent. */
struct gip_pkt { uint16_t vid, pid; uint8_t len; uint8_t d[13]; };
#define GIP_POWER_ON 2             /* gip_init[] index of "power on" */
static const struct gip_pkt gip_init[] = {
    /* Hori ACK of the identify message (Titanfall 2 pad, Hori pads), :678-681 */
    { 0x0e6f, 0x0165, 13, { 0x01, 0x20, 0, 0x09, 0x00, 0x04, 0x20, 0x3a, 0, 0, 0, 0x80, 0 } },
    { 0x0f0d, 0x0067, 13, { 0x01, 0x20, 0, 0x09, 0x00, 0x04, 0x20, 0x3a, 0, 0, 0, 0x80, 0 } },
    { 0, 0, 5, { 0x05, 0x20, 0, 0x01, 0x00 } },                 /* power on, :650-652 */
    { 0x045e, 0x02ea, 5, { 0x05, 0x20, 0, 0x0f, 0x06 } },       /* One S after BT, :660-662 */
    { 0x045e, 0x0b00, 5, { 0x05, 0x20, 0, 0x0f, 0x06 } },       /* Elite 2 */
    { 0x045e, 0x0b00, 6, { 0x4d, 0x10, 0x01, 0x02, 0x07, 0x00 } }, /* Elite 2 extra input, :669-671 */
    { 0, 0, 7, { 0x0a, 0x20, 0, 0x03, 0x00, 0x01, 0x14 } },     /* LED on, :688-689 */
    { 0, 0, 6, { 0x06, 0x20, 0, 0x02, 0x01, 0x00 } },           /* auth done, :696-698 */
    /* PowerA: a short rumble pulse starts input, :704-718 */
    { 0x24c6, 0x541a, 13, { 0x09, 0x00, 0, 0x09, 0x00, 0x0f, 0, 0, 0x1d, 0x1d, 0xff, 0, 0 } },
    { 0x24c6, 0x542a, 13, { 0x09, 0x00, 0, 0x09, 0x00, 0x0f, 0, 0, 0x1d, 0x1d, 0xff, 0, 0 } },
    { 0x24c6, 0x543a, 13, { 0x09, 0x00, 0, 0x09, 0x00, 0x0f, 0, 0, 0x1d, 0x1d, 0xff, 0, 0 } },
    { 0x24c6, 0x541a, 13, { 0x09, 0x00, 0, 0x09, 0x00, 0x0f, 0, 0, 0, 0, 0, 0, 0 } },
    { 0x24c6, 0x542a, 13, { 0x09, 0x00, 0, 0x09, 0x00, 0x0f, 0, 0, 0, 0, 0, 0, 0 } },
    { 0x24c6, 0x543a, 13, { 0x09, 0x00, 0, 0x09, 0x00, 0x0f, 0, 0, 0, 0, 0, 0, 0 } },
};
#define GIP_NINIT (sizeof gip_init / sizeof gip_init[0])

/* Pads with a Share button (xpad MAP_SHARE_BUTTON): bit 0 of
 * buf[len - off], off 26 with MAP_SHARE_OFFSET else 18 (xpad.c:1100-1105). */
struct gip_share { uint16_t vid, pid; uint8_t off; };
static const struct gip_share gip_share[] = {
    { 0x03f0, 0x08b6, 18 }, { 0x045e, 0x0b12, 26 }, { 0x0b05, 0x1a38, 18 },
    { 0x0b05, 0x1c96, 18 }, { 0x0b05, 0x1d04, 18 }, { 0x0f0d, 0x01b2, 18 },
    { 0x10f5, 0x7008, 18 }, { 0x10f5, 0x7073, 18 }, { 0x20d6, 0x2064, 18 },
    { 0x20d6, 0x400b, 18 }, { 0x20d6, 0x890b, 18 }, { 0x2dc8, 0x200f, 18 },
    { 0x2dc8, 0x201e, 18 }, { 0x2e24, 0x0423, 18 }, { 0x2e95, 0x0504, 18 },
    { 0x366c, 0x0005, 18 },
};

enum { GIP_WAIT_ANNOUNCE, GIP_INIT, GIP_RUN, GIP_DEAD };
/* Why the class gave the pad up (drv->failed is the error). */
enum { GIP_WHY_NONE, GIP_WHY_NO_OUT, GIP_WHY_OUT, GIP_WHY_SILENT, GIP_WHY_REFUSED };

struct gip {
    uint8_t  state;         /* GIP_* */
    uint8_t  next;          /* next gip_init[] index to consider */
    uint8_t  sent;          /* init packets sent since the last (re)start */
    uint8_t  seq;           /* host sequence number (xpad odata_serial) */
    uint8_t  ack, ack_seq;  /* report(): Guide message wants an ACK */
    uint8_t  announced;     /* report(): saw the pad's announce: 1 before it
                               streamed since the last (re)start, 2 after */
    uint8_t  restarts;      /* re-inits after streaming */
    uint8_t  rounds;        /* init rounds begun for a pad that never started */
    uint8_t  powered;       /* power-on queued since the last (re)start */
    uint8_t  streamed;      /* an 0x20/0x07 report since the last (re)start */
    uint8_t  share_off;     /* 0 = no Share button */
    uint8_t  guide;         /* Guide held (kept across 0x20 reports) */
    uint8_t  why;           /* GIP_WHY_* once given up */
    uint8_t  out_errs;      /* intr_out errors (not EBUSY) */
    uint8_t  start_sent;    /* init packets start() got out */
    uint8_t  start_waits;   /* control requests start() waited with */
    int8_t   err;           /* last intr_out error */
    uint16_t wait;          /* polls spent in GIP_WAIT_ANNOUNCE */
    uint16_t out_wait;      /* polls left before the next OUT try */
    uint16_t since;         /* polls since power-on was queued */
    uint16_t quiet;         /* polls since the pad's last message (or the round's start) */
    uint16_t heard;         /* messages from the pad since attach (saturating) */
    uint16_t n_announce, n_input, n_guide, n_status, n_other;
};
USBPAD_STATIC_ASSERT(sizeof(struct gip) <= USBPAD_DRV_PRIV, gip_fits);

#define GIP(d) ((struct gip *) (void *) (d)->priv.w)
#define GIPC(d) ((const struct gip *) (const void *) (d)->priv.w)

static void inc16(uint16_t *v)
{
    if (*v != 0xFFFF)
        (*v)++;
}

static int gip_applies(const struct gip_pkt *p, uint16_t vid, uint16_t pid)
{
    return (p->vid == 0 || p->vid == vid) && (p->pid == 0 || p->pid == pid);
}

static int gip_match(const struct usbpad_iface *f)
{
    return f->cls == 0xFF && f->subclass == 0x47 && f->protocol == 0xD0 && f->number == 0
        ? USBPAD_MATCH_CLASS : USBPAD_MATCH_NONE;
}

/* A fresh init round (start, a restart, a retry): from the first packet. */
static void gip_round(struct gip *s)
{
    s->state = GIP_INIT;
    s->next = 0;
    s->sent = 0;
    s->powered = 0;
    s->streamed = 0;
    s->since = 0;
    s->quiet = 0;
    s->announced = 0;
}

/* Give the pad up (MAIN, tick): the core posts UNSUPPORTED (FAILED if the
 * backend saw it stop answering). */
static void gip_give_up(struct usbpad_drv *drv, uint8_t why, int err)
{
    struct gip *s = GIP(drv);
    s->state = GIP_DEAD;
    s->why = why;
    usbpad_drv_fail(drv, err);
}

/* Out of OUT paths: stop sending. Never powered on -> the pad can't stream:
 * give it up; else keep decoding. */
static void gip_dead(struct usbpad_drv *drv, int err)
{
    struct gip *s = GIP(drv);
    s->state = GIP_DEAD;
    s->err = (int8_t) err;
    if (!s->powered)
        gip_give_up(drv, err == USBPAD_ENOEP ? GIP_WHY_NO_OUT : GIP_WHY_OUT, err);
}

/* An intr_out error (not EBUSY): 1 = OUT is finished for good. */
static int gip_out_error(struct gip *s, int r)
{
    s->err = (int8_t) r;
    if (s->out_errs != 0xFF)
        s->out_errs++;
    s->out_wait = GIP_OUT_RETRY_POLLS;
    return r == USBPAD_ENOEP || s->out_errs >= GIP_OUT_ERRS;
}

/* Send the next init packet that applies, or switch to GIP_RUN when none is
 * left. 0 / USBPAD_EBUSY (try again next poll) / other intr_out error. */
static int gip_send_init(struct usbpad_drv *drv, const struct usbpad_xport *xp)
{
    struct gip *s = GIP(drv);
    uint8_t pkt[13];
    unsigned i = s->next;
    int r;

    while (i < GIP_NINIT && !gip_applies(&gip_init[i], drv->ifc->vid, drv->ifc->pid))
        i++;
    if (i >= GIP_NINIT) {
        s->next = (uint8_t) i;
        s->state = GIP_RUN;
        return 0;
    }
    memcpy(pkt, gip_init[i].d, gip_init[i].len);
    pkt[2] = s->seq;
    r = xp->intr_out(xp->ctx, pkt, gip_init[i].len);
    if (r == 0) {
        s->seq++;
        s->sent++;
        s->next = (uint8_t) (i + 1);
        if (i == GIP_POWER_ON) {
            s->powered = 1;
            s->since = 0;
        }
    }
    return r;
}

static void gip_diag(const struct usbpad_drv *drv, int brief, struct usbpad_text *t);

static int gip_start(struct usbpad_drv *drv, const struct usbpad_xport *xp)
{
    struct gip *s = GIP(drv);
    const struct usbpad_iface *f = drv->ifc;
    struct usbpad_iface audio;
    uint8_t dd[18];
    unsigned i, waits = 0;
    int r;

    drv->diag = gip_diag;
    s->rounds = 1;
    for (i = 0; i < sizeof gip_share / sizeof gip_share[0]; i++)
        if (gip_share[i].vid == f->vid && gip_share[i].pid == f->pid)
            s->share_off = gip_share[i].off;
    if (!xp->intr_out || f->out.addr == 0) {
        /* No interrupt OUT: the pad can never be started. Keep the attach
         * (the device stays ours) and let the core report it. */
        s->state = GIP_DEAD;
        s->why = GIP_WHY_NO_OUT;
        s->err = USBPAD_ENOEP;
        usbpad_drv_fail(drv, USBPAD_ENOEP);
        return 0;
    }

    /* Audio interface to alt 0 if it exists (some PowerA pads report Guide
     * only then, xpad.c:1495-1507). STALL / error ignored, as xpad does. */
    audio = *f;
    if (xp->control && f->cfg && usbpad_desc_iface(f->cfg, f->cfg_len, 1, 0, &audio) == 0)
        (void) xp->control(xp->ctx, 0x01, 0x0B /* SET_INTERFACE */, 0, 1, NULL, 0, NULL);

    /* FLAG_DELAY_INIT (xpad.c:413): init only after the pad's announce. */
    if (f->vid == 0x366c && f->pid == 0x0005) {
        s->state = GIP_WAIT_ANNOUNCE;
        return 0;
    }
    gip_round(s);
    for (;;) {
        r = gip_send_init(drv, xp);
        if (s->state != GIP_INIT)
            break;                          /* all sent */
        if (r == 0)
            continue;
        if (r != USBPAD_EBUSY) {
            if (gip_out_error(s, r) && r == USBPAD_ENOEP) {
                /* The backend has no OUT path at all (the OS lacks the
                 * calls): nothing will ever start this pad. */
                s->state = GIP_DEAD;
                s->why = GIP_WHY_NO_OUT;
                usbpad_drv_fail(drv, r);
            }
            break;                          /* else tick() retries */
        }
        if (waits >= GIP_START_WAITS || !xp->control)
            break;
        waits++;
        if (xp->control(xp->ctx, 0x80, 0x06, 0x0100, 0, dd, sizeof dd, NULL) != 0)
            break;                          /* can't wait this way: tick() goes on */
    }
    s->start_sent = s->sent;
    s->start_waits = (uint8_t) waits;
    return 0;
}

static int32_t le16s(const uint8_t *p)
{
    int32_t v = p[0] | p[1] << 8;
    return v >= 0x8000 ? v - 0x10000 : v;
}

static int gip_report(struct usbpad_drv *drv, const uint8_t *b, unsigned len,
                      struct usbpad_input *in)
{
    struct gip *s = GIP(drv);
    uint32_t btn = 0;

    if (len < 4)
        return 0;
    inc16(&s->heard);
    s->quiet = 0;
    switch (b[0]) {
    case GIP_CMD_ANNOUNCE:
        if (b[1] & 0x0F) {                  /* another client (a headset on the pad) */
            inc16(&s->n_other);
            return 0;
        }
        inc16(&s->n_announce);
        if (s->announced < 1 + s->streamed)   /* order within one poll counts */
            s->announced = (uint8_t) (1 + s->streamed);
        return 0;
    case GIP_CMD_GUIDE:
        inc16(&s->n_guide);
        if ((b[1] & 0xF0) == (GIP_OPT_ACK | GIP_OPT_INTERNAL)) {
            s->ack = 1;                 /* newest seq wins if several queue up */
            s->ack_seq = b[2];
        }
        if (len < 5)
            return 0;                  /* a header may ask for ACK, but carries no input */
        s->streamed = 1;
        s->guide = (b[4] & 0x03) != 0;
        in->buttons = (in->buttons & ~(uint32_t) USBPAD_HOME) | (s->guide ? USBPAD_HOME : 0);
        in->raw = (in->raw & 0xFFFFu) | (uint32_t) s->guide << 16;
        return 1;
    case GIP_CMD_INPUT:
        if (len < 18) {
            inc16(&s->n_other);
            return 0;
        }
        inc16(&s->n_input);
        s->streamed = 1;
        if (b[4] & 0x04) btn |= USBPAD_START;     /* Menu */
        if (b[4] & 0x08) btn |= USBPAD_SELECT;    /* View */
        if (b[4] & 0x10) btn |= USBPAD_SOUTH;     /* A */
        if (b[4] & 0x20) btn |= USBPAD_EAST;      /* B */
        if (b[4] & 0x40) btn |= USBPAD_WEST;      /* X */
        if (b[4] & 0x80) btn |= USBPAD_NORTH;     /* Y */
        /* D-pad like xpad's hat: opposite directions cancel. */
        if ((b[5] & 0x03) == 0x01) btn |= USBPAD_UP;
        if ((b[5] & 0x03) == 0x02) btn |= USBPAD_DOWN;
        if ((b[5] & 0x0C) == 0x04) btn |= USBPAD_LEFT;
        if ((b[5] & 0x0C) == 0x08) btn |= USBPAD_RIGHT;
        if (b[5] & 0x10) btn |= USBPAD_L1;
        if (b[5] & 0x20) btn |= USBPAD_R1;
        if (b[5] & 0x40) btn |= USBPAD_L3;
        if (b[5] & 0x80) btn |= USBPAD_R3;
        if (s->share_off && len >= s->share_off && (b[len - s->share_off] & 1))
            btn |= USBPAD_AUX;
        if (s->guide)
            btn |= USBPAD_HOME;
        in->buttons = btn;
        in->raw = b[4] | (uint32_t) b[5] << 8 | (uint32_t) s->guide << 16;
        in->lt = usbpad_trigger_range(b[6] | b[7] << 8, 0, 1023);
        in->rt = usbpad_trigger_range(b[8] | b[9] << 8, 0, 1023);
        in->lx = usbpad_axis_s16(le16s(b + 10));
        in->ly = usbpad_axis_s16(-le16s(b + 12));  /* GIP: +y up */
        in->rx = usbpad_axis_s16(le16s(b + 14));
        in->ry = usbpad_axis_s16(-le16s(b + 16));
        return 1;
    case GIP_CMD_STATUS:
        inc16(&s->n_status);
        return 0;
    default:
        inc16(&s->n_other);
        return 0;                       /* firmware, identify, ACKs, ... */
    }
}

/* The bring-up watch (see the top): 1 if it gave the pad up. */
static int gip_watch(struct usbpad_drv *drv)
{
    struct gip *s = GIP(drv);
    int silent, refused;

    if (s->streamed || s->state == GIP_WAIT_ANNOUNCE)
        return 0;
    silent = s->heard == 0 && s->quiet >= GIP_SILENT_POLLS;
    refused = s->announced == 1 && s->powered && s->since >= GIP_GRACE_POLLS;
    if (!silent && !refused)
        return 0;
    if (s->state != GIP_DEAD && s->rounds < GIP_ROUNDS) {
        s->rounds++;
        gip_round(s);
        return 0;
    }
    gip_give_up(drv, silent ? GIP_WHY_SILENT : GIP_WHY_REFUSED,
                s->state == GIP_DEAD && s->err ? s->err : USBPAD_ETIMEDOUT);
    return 1;
}

static void gip_tick(struct usbpad_drv *drv, const struct usbpad_xport *xp)
{
    struct gip *s = GIP(drv);
    int r;

    if (s->quiet != 0xFFFF)
        s->quiet++;
    if (s->powered && s->since != 0xFFFF)
        s->since++;
    if (s->announced) {
        int after_stream = s->announced == 2;
        if (s->state == GIP_WAIT_ANNOUNCE) {
            s->announced = 0;
            gip_round(s);               /* first init, nothing to redo */
        } else if (after_stream) {
            s->announced = 0;
            if (s->state != GIP_DEAD && s->restarts < GIP_MAX_RESTARTS) {
                s->restarts++;
                gip_round(s);           /* it restarted: off until power-on again */
            }
        } else if (!s->powered || s->since < GIP_GRACE_POLLS) {
            s->announced = 0;           /* the connect-time announce: go on */
        }                               /* else gip_watch: power-on not taken */
    }
    if (gip_watch(drv))
        return;
    if (s->state == GIP_DEAD)
        return;
    if (s->state == GIP_WAIT_ANNOUNCE) {
        if (++s->wait < GIP_ANNOUNCE_POLLS)
            return;
        gip_round(s);
    }
    if (s->out_wait) {
        s->out_wait--;
        return;
    }
    if (s->state == GIP_INIT) {
        r = gip_send_init(drv, xp);
    } else if (s->ack) {
        /* xpad.c:1521-1538: ACK the Guide message, echoing its seq. */
        uint8_t pkt[13] = { GIP_CMD_ACK, GIP_OPT_INTERNAL, 0, 0x09, 0x00,
                            GIP_CMD_GUIDE, GIP_OPT_INTERNAL, 0x02, 0, 0, 0, 0, 0 };
        pkt[2] = s->ack_seq;
        r = xp->intr_out(xp->ctx, pkt, sizeof pkt);
        if (r == 0)
            s->ack = 0;
    } else {
        return;
    }
    if (r < 0 && r != USBPAD_EBUSY && gip_out_error(s, r))
        gip_dead(drv, r);
}

/* ---- words for the log and the status page ---- */

static void put_try(struct usbpad_text *t, const struct gip *s)
{
    usbpad_text_put(t, " (try ");
    usbpad_text_dec(t, s->rounds);
    usbpad_text_put(t, " of ");
    usbpad_text_dec(t, GIP_ROUNDS);
    usbpad_text_put(t, ")");
}

static void gip_brief(const struct gip *s, struct usbpad_text *t)
{
    usbpad_text_put(t, "Xbox One: ");
    switch (s->why) {
    case GIP_WHY_NO_OUT:
        usbpad_text_put(t, "no way to send start packets");
        return;
    case GIP_WHY_OUT:
        usbpad_text_put(t, "start packets not sent (error ");
        usbpad_text_dec(t, s->err);
        usbpad_text_put(t, ")");
        return;
    case GIP_WHY_SILENT:
        usbpad_text_put(t, "never answered (");
        usbpad_text_dec(t, s->rounds);
        usbpad_text_put(t, " tries)");
        return;
    case GIP_WHY_REFUSED:
        usbpad_text_put(t, "kept asking to be started");
        return;
    default:
        break;
    }
    if (s->n_input || s->n_guide) {
        usbpad_text_put(t, "started, ");
        usbpad_text_dec(t, (long) s->n_input + s->n_guide);
        usbpad_text_put(t, " reports");
    } else if (s->state == GIP_WAIT_ANNOUNCE) {
        usbpad_text_put(t, "waiting for the pad's hello");
    } else if (s->state == GIP_INIT) {
        usbpad_text_put(t, "sending start packets");
        put_try(t, s);
    } else if (!s->heard) {
        usbpad_text_put(t, "no answer yet");
        put_try(t, s);
    } else if (s->announced == 1) {
        usbpad_text_put(t, "power-on not taken");
        put_try(t, s);
    } else {
        usbpad_text_put(t, "started, no input yet");
    }
}

static void put_kv(struct usbpad_text *t, const char *k, long v)
{
    usbpad_text_put(t, k);
    usbpad_text_dec(t, v);
}

static void gip_diag(const struct usbpad_drv *drv, int brief, struct usbpad_text *t)
{
    static const char *const states[4] = { "wait_announce", "init", "run", "dead" };
    static const char *const whys[5] = { "-", "no_out", "out_error", "silent", "refused" };
    const struct gip *s = GIPC(drv);

    if (brief) {
        gip_brief(s, t);
        return;
    }
    usbpad_text_put(t, "state=");
    usbpad_text_put(t, states[s->state & 3]);
    put_kv(t, " round=", s->rounds);
    put_kv(t, "/", GIP_ROUNDS);
    put_kv(t, " restarts=", s->restarts);
    put_kv(t, " sent=", s->sent);
    put_kv(t, " start_sent=", s->start_sent);
    put_kv(t, " waits=", s->start_waits);
    put_kv(t, " powered=", s->powered);
    put_kv(t, " heard=", s->heard);
    put_kv(t, " announce=", s->n_announce);
    put_kv(t, " input=", s->n_input);
    put_kv(t, " guide=", s->n_guide);
    put_kv(t, " status=", s->n_status);
    put_kv(t, " other=", s->n_other);
    put_kv(t, " out_err=", s->out_errs);
    put_kv(t, " last=", s->err);
    usbpad_text_put(t, " why=");
    usbpad_text_put(t, whys[s->why < 5 ? s->why : 0]);
}

const struct usbpad_class usbpad_class_gip = {
    "gip", USBPAD_KIND_GIP, gip_match, gip_start, gip_report, gip_tick,
};
