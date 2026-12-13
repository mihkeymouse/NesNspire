/* nspire-usbpad core: registries, ports (backend <-> main hand-off), player
 * slots, hot-plug state machine, event queue, normalisation, status text.
 * Contexts and memory-ordering rules: see usbpad_internal.h. Everything here
 * is static storage; nothing calls the OS. */
#include <string.h>
#include "usbpad_internal.h"
#include "usbpad_desc.h"
#include "../nspire_usbpad.h"

/* ---- registries (weak: a module that is not written yet reads as NULL) --
 * Ndless note: genzehn leaves relocations against undefined weak symbols
 * alone (Ndless-SDK tools/genzehn/genzehn.cpp:315-326, 483-487), so a missing
 * class stays NULL on the calculator too. libusbpad.a is one prelinked
 * object (see Makefile), so linking the archive cannot silently drop a
 * class the way a weak reference into a multi-member archive would. */

#pragma weak usbpad_class_sony
#pragma weak usbpad_class_switchpro
#pragma weak usbpad_class_gip
#pragma weak usbpad_class_xinput
#pragma weak usbpad_class_hid
#pragma weak usbpad_backend_os
int usbpad_os_shutdown_pending(void) __attribute__((weak));

int usbpad_shutdown_pending(void)
{
    return usbpad_os_shutdown_pending ? usbpad_os_shutdown_pending() : 0;
}

const struct usbpad_class *const usbpad_classes[] = {
    &usbpad_class_sony, &usbpad_class_switchpro, &usbpad_class_gip,
    &usbpad_class_xinput, &usbpad_class_hid,
};
const unsigned usbpad_class_slots = sizeof usbpad_classes / sizeof usbpad_classes[0];

static const struct usbpad_backend *const backends[] = {
    &usbpad_backend_os,
};

unsigned usbpad_class_count(void)
{
    unsigned i, n = 0;
    for (i = 0; i < usbpad_class_slots; i++)
        n += usbpad_classes[i] != NULL;
    return n;
}

static const struct usbpad_class *const *class_tab = usbpad_classes;
static unsigned class_n = sizeof usbpad_classes / sizeof usbpad_classes[0];

void usbpad_use_classes(const struct usbpad_class *const *tab, unsigned n)
{
    class_tab = tab ? tab : usbpad_classes;
    class_n = tab ? n : usbpad_class_slots;
}

/* ---- state -------------------------------------------------------------- */

enum { PORT_FREE = 0, PORT_CLAIMED, PORT_LIVE, PORT_GONE };

struct port {                       /* shared: see the life cycle in usbpad_internal.h */
    volatile uint8_t state;
    const struct usbpad_class *cls;
    const struct usbpad_xport *xp;
    struct usbpad_iface ifc;
    struct usbpad_drv drv;
    struct usbpad_ring ring;
    volatile uint32_t io_err;       /* IN errors (USB writes) and the ring's */
    volatile uint32_t err_mark;     /* count at the latest one */
    uint8_t  stalled;               /* the backend saw the pad stop answering
                                       (MAIN; usbpad_port_stalled): a failure
                                       posts FAILED, not UNSUPPORTED */
    uint8_t  fail_step, fail_ep;    /* USBPAD_STEP_* / endpoint a later failure
                                       is put down to (0: the class gave up) */
    volatile uint8_t quiet;         /* CLAIMED, start() has returned and the backend
                                       keeps the pad silent (usbpad_port_quiet):
                                       MAIN may read its class state for the diag */
};

struct seat {                       /* MAIN-only view of a port */
    uint8_t  known;                 /* MAIN has seen the port LIVE */
    uint8_t  dead;                  /* its class gave up (usbpad_drv_fail) */
    int8_t   player;                /* -1: waiting for a free player slot */
    uint32_t order;                 /* attach order, for "first attached = P1" */
    uint32_t cursor, dropped, reports;
    uint32_t err_seen, err_mark;    /* port's io_err as last seen; its mark */
    uint8_t  err_pending;           /* zero the input once cursor reaches err_mark */
    uint32_t stick, trig;           /* D-pad / L2R2 bits held (hysteresis) */
    struct usbpad_input in;
};

struct notice { uint8_t type, kind; uint16_t vid, pid; uint8_t step, ep; int16_t err; };

#define NOTICES 4                   /* power of two */
#define EVENTS  8

static struct port ports[USBPAD_MAX_PORTS];
static struct seat seats[USBPAD_MAX_PORTS];
static struct usbpad_state players[USBPAD_PLAYERS];
static int8_t player_port[USBPAD_PLAYERS];
static const struct usbpad_state empty_state;

static struct notice notices[NOTICES];
static volatile uint32_t notice_head;   /* written by USB context */
static volatile uint32_t notice_tail;   /* written by MAIN */

static struct usbpad_event events[EVENTS];
static unsigned ev_first, ev_count;
static struct usbpad_event last_notice; /* type 0 = none since last connect */

static volatile uint8_t running;
static const struct usbpad_backend *active;
static const struct usbpad_backend *failed;   /* for status text after init failure */
static const struct usbpad_backend *last_be;  /* usbpad_diag(): last one started/tried */
static int init_err;                          /* 0 = never tried */
static uint32_t order_seq;
static uint32_t dropped_total;                /* reports the ring lost, since init */
/* The class's own words on the latest pad it gave up (usbpad_detail(-1),
 * usbpad_class_diag()), kept until init/shutdown. MAIN only. */
static char gave_up_brief[52], gave_up_long[200];

static struct usbpad_config config = { 1, 50, 35 };
struct usbpad_hooks usbpad_prog_hooks;

/* ---- bring-up trace (usbpad.h; producers: usbpad_internal.h) ------------- */

#define TRACE_N 32                  /* per ring; a power of two */
struct trace_ring {
    volatile uint32_t head;         /* records written (its producer only) */
    struct usbpad_trace rec[TRACE_N];
};
static struct trace_ring tr_usb, tr_main;
static uint32_t tr_cur[2];          /* MAIN's read cursors: [0] USB ring, [1] main */
static volatile uint32_t trace_polls;   /* usbpad_poll() calls since init (MAIN writes) */

static int16_t clamp16(int v)
{
    return (int16_t) (v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

static void trace_put(struct trace_ring *g, const struct usbpad_trace_in *in, char task)
{
    uint32_t n = g->head;
    struct usbpad_trace *r = &g->rec[n & (TRACE_N - 1)];
    if (!running || !in)
        return;
    r->seq = 0;                     /* being written */
    usbpad_barrier();
    r->poll = trace_polls;
    r->vid = in->vid;
    r->pid = in->pid;
    r->step = in->step;
    r->ep = in->ep;
    r->port = in->port;
    r->task = task;
    r->err = in->err;
    r->arg = in->arg;
    usbpad_barrier();
    r->seq = n + 1;
    usbpad_barrier();
    g->head = n + 1;
}

void usbpad_trace_usb(const struct usbpad_trace_in *r)
{
    trace_put(&tr_usb, r, 'U');
}

void usbpad_trace_main(const struct usbpad_trace_in *r)
{
    trace_put(&tr_main, r, r && r->task == 'C' ? 'C' : 'M');
}

uint32_t usbpad_trace_polls(void)
{
    return trace_polls;
}

/* Record idx of ring g, if it is still there and whole. */
static int trace_copy(const struct trace_ring *g, uint32_t idx, struct usbpad_trace *out)
{
    const struct usbpad_trace *r = &g->rec[idx & (TRACE_N - 1)];
    if (r->seq != idx + 1)
        return 0;
    usbpad_barrier();
    *out = *r;
    usbpad_barrier();
    return out->seq == idx + 1 && r->seq == idx + 1;
}

/* The next readable record of ring k at or after its cursor (cursor moved
 * past lost ones), not consumed. */
static int trace_peek(unsigned k, struct usbpad_trace *out)
{
    const struct trace_ring *g = k ? &tr_main : &tr_usb;
    uint32_t h = g->head;
    usbpad_barrier();
    if (h - tr_cur[k] > TRACE_N)
        tr_cur[k] = h - TRACE_N;
    while (tr_cur[k] != h) {
        if (trace_copy(g, tr_cur[k], out))
            return 1;
        tr_cur[k]++;                /* overwritten under us: lost */
    }
    return 0;
}

int usbpad_trace_next(struct usbpad_trace *t)
{
    struct usbpad_trace a, b;
    int ha, hb;
    if (!t)
        return 0;
    ha = trace_peek(0, &a);
    hb = trace_peek(1, &b);
    if (!ha && !hb)
        return 0;
    if (ha && (!hb || (int32_t) (a.poll - b.poll) <= 0)) {
        *t = a;
        tr_cur[0]++;
    } else {
        *t = b;
        tr_cur[1]++;
    }
    return 1;
}

static void trace_reset(void)
{
    memset(&tr_usb, 0, sizeof tr_usb);
    memset(&tr_main, 0, sizeof tr_main);
    tr_cur[0] = tr_cur[1] = 0;
    trace_polls = 0;
}

static void reset_all(void)
{
    unsigned i;
    memset(ports, 0, sizeof ports);
    memset(seats, 0, sizeof seats);
    dropped_total = 0;
    memset(players, 0, sizeof players);
    for (i = 0; i < USBPAD_PLAYERS; i++)
        player_port[i] = -1;
    for (i = 0; i < USBPAD_MAX_PORTS; i++) {
        seats[i].player = -1;
        /* A class start() can still be running here when the backend's
         * shutdown could not wait for it (usbpad_internal.h, shutdown):
         * keep its drv->ifc a valid, empty iface instead of NULL. */
        ports[i].drv.ifc = &ports[i].ifc;
        ports[i].drv.player = -1;
    }
    notice_head = notice_tail = 0;
    ev_first = ev_count = 0;
    memset(&last_notice, 0, sizeof last_notice);
    gave_up_brief[0] = gave_up_long[0] = 0;
}

/* ---- events (MAIN) ------------------------------------------------------ */

static void push_event_ex(uint8_t type, int player, uint8_t kind, uint16_t vid, uint16_t pid,
                          uint8_t step, uint8_t ep, int err)
{
    struct usbpad_event *e;
    if (ev_count == EVENTS) {               /* full: drop the oldest */
        ev_first = (ev_first + 1) % EVENTS;
        ev_count--;
    }
    e = &events[(ev_first + ev_count++) % EVENTS];
    e->type = type;
    e->player = (int8_t) player;
    e->kind = kind;
    e->vid = vid;
    e->pid = pid;
    e->name = usbpad_kind_name(kind);
    e->step = step;
    e->ep = ep;
    e->err = clamp16(err);
}

static void push_event(uint8_t type, int player, uint8_t kind, uint16_t vid, uint16_t pid)
{
    push_event_ex(type, player, kind, vid, pid, 0, 0, 0);
}

int usbpad_next_event(struct usbpad_event *ev)
{
    if (ev_count == 0 || !ev)
        return 0;
    *ev = events[ev_first];
    ev_first = (ev_first + 1) % EVENTS;
    ev_count--;
    return 1;
}

static void drain_notices(void)
{
    while (notice_tail != notice_head) {
        const struct notice *n = &notices[notice_tail & (NOTICES - 1)];
        usbpad_barrier();
        push_event_ex(n->type, -1, n->kind, n->vid, n->pid, n->step, n->ep, n->err);
        last_notice = events[(ev_first + ev_count - 1) % EVENTS];
        usbpad_barrier();
        notice_tail = notice_tail + 1;
    }
}

/* USB context. Single producer; MAIN only advances the tail. */
void usbpad_notice_ex(uint8_t type, uint8_t kind, uint16_t vid, uint16_t pid, uint8_t step,
                      uint8_t ep, int err)
{
    uint32_t h = notice_head;
    struct notice *n;
    if (!running || type < USBPAD_EV_REPLUG_NEEDED || type > USBPAD_EV_UNSUPPORTED)
        return;
    if (h - notice_tail >= NOTICES)
        return;                             /* full: MAIN hasn't polled; drop */
    n = &notices[h & (NOTICES - 1)];
    n->type = type;
    n->kind = kind;
    n->vid = vid;
    n->pid = pid;
    n->step = step;
    n->ep = ep;
    n->err = clamp16(err);
    usbpad_barrier();
    notice_head = h + 1;
}

void usbpad_notice(uint8_t type, uint8_t kind, uint16_t vid, uint16_t pid)
{
    usbpad_notice_ex(type, kind, vid, pid, 0, 0, 0);
}

/* ---- ports: backend side (USB context) ---------------------------------- */

static struct port *port_at(int port, uint8_t want)
{
    if (!running || port < 0 || port >= USBPAD_MAX_PORTS || ports[port].state != want)
        return NULL;
    return &ports[port];
}

int usbpad_port_claim(void)
{
    int i;
    if (!running)
        return USBPAD_ENODEV;
    for (i = 0; i < USBPAD_MAX_PORTS; i++)
        if (ports[i].state == PORT_FREE) {
            ports[i].quiet = 0;
            ports[i].cls = NULL;            /* a GONE port's, until start() */
            usbpad_barrier();
            ports[i].state = PORT_CLAIMED;
            return i;
        }
    return USBPAD_ENOMEM;
}

int usbpad_port_start(int port, const struct usbpad_iface *ifc,
                      const struct usbpad_xport *xp)
{
    struct port *p = port_at(port, PORT_CLAIMED);
    const struct usbpad_class *c;
    int r;

    if (!p || !ifc || !xp)
        return USBPAD_EINVAL;
    c = usbpad_match_table(class_tab, class_n, ifc, NULL);
    if (!c || !c->report)
        return USBPAD_ENOTSUP;
    p->ifc = *ifc;
    memset(&p->drv, 0, sizeof p->drv);
    p->drv.ifc = &p->ifc;
    p->drv.kind = c->kind;
    p->drv.player = -1;
    p->cls = c;
    p->xp = xp;
    usbpad_ring_reset(&p->ring);
    p->io_err = p->err_mark = 0;
    p->stalled = 0;
    p->fail_step = p->fail_ep = 0;
    r = c->start ? c->start(&p->drv, xp) : 0;
    p->ifc.cfg = NULL;                      /* the backend's buffer is not ours */
    p->ifc.cfg_len = 0;
    if (r < 0 && r != USBPAD_ENOTSUP)
        usbpad_notice_ex(USBPAD_EV_UNSUPPORTED, p->drv.kind, ifc->vid, ifc->pid, USBPAD_STEP_START,
                         0, r);
    else if (r >= 0 && p->drv.failed)
        p->fail_step = USBPAD_STEP_START;   /* start() kept the attach but gave up */
    return r < 0 ? r : 0;
}

uint8_t usbpad_port_kind(int port)
{
    const struct port *p = port_at(port, PORT_CLAIMED);
    return p && p->cls ? p->drv.kind : USBPAD_KIND_NONE;
}

/* USB context, after start() returned: the backend keeps this CLAIMED port
 * attached but silent (backend_os.c P_QUIET). From now until release its
 * drv is no longer written, so usbpad_class_diag() (MAIN) may print it
 * (review F5, 2026-11-15). */
void usbpad_port_quiet(int port)
{
    struct port *p = port_at(port, PORT_CLAIMED);
    if (!p || !p->cls)
        return;
    usbpad_barrier();
    p->quiet = 1;
}

void usbpad_port_live(int port)
{
    struct port *p = port_at(port, PORT_CLAIMED);
    if (!p || !p->cls)
        return;
    usbpad_barrier();                       /* fields before the state flip */
    p->state = PORT_LIVE;
}

void usbpad_port_report(int port, const void *buf, unsigned len)
{
    struct port *p = port_at(port, PORT_LIVE);
    if (p && buf)
        usbpad_ring_push(&p->ring, buf, len);
}

void usbpad_port_error(int port)
{
    struct port *p = port_at(port, PORT_LIVE);
    if (p) {
        p->err_mark = p->ring.count;
        usbpad_barrier();
        p->io_err = p->io_err + 1;
    }
}

void usbpad_port_stalled(int port)
{
    struct port *p = port_at(port, PORT_LIVE);
    if (p) {
        p->stalled = 1;
        p->fail_step = USBPAD_STEP_OUT_STUCK;
        p->fail_ep = p->ifc.out.addr;
    }
}

void usbpad_port_fail(int port, int err)
{
    struct port *p = port_at(port, PORT_LIVE);
    if (p) {
        p->stalled = 1;
        if (!p->drv.failed) {
            p->fail_step = USBPAD_STEP_IN_STALE;
            p->fail_ep = p->ifc.in.addr;
        }
        usbpad_drv_fail(&p->drv, err);
    }
}

void usbpad_port_release(int port)
{
    struct port *p;
    if ((p = port_at(port, PORT_CLAIMED)) != NULL) {
        p->quiet = 0;                       /* MAIN's diag stops reading it ... */
        usbpad_barrier();
        p->cls = NULL;                      /* ... before anything else changes */
        usbpad_barrier();
        p->state = PORT_FREE;
    } else if ((p = port_at(port, PORT_LIVE)) != NULL) {
        usbpad_barrier();
        p->state = PORT_GONE;               /* MAIN frees it */
    }
}

int nspire_usbpad_active(void)
{
    unsigned i;
    if (!running)
        return 0;
    for (i = 0; i < USBPAD_MAX_PORTS; i++)
        if (ports[i].state == PORT_LIVE)
            return 1;
    return 0;
}

/* ---- seqlock ring --------------------------------------------------------- */

#ifdef USBPAD_HOST_TEST
void (*usbpad_ring_test_hook)(void);
#define RING_TEST_HOOK() do { if (usbpad_ring_test_hook) usbpad_ring_test_hook(); } while (0)
#else
#define RING_TEST_HOOK() do { } while (0)
#endif

void usbpad_ring_reset(struct usbpad_ring *r)
{
    r->count = 0;
    r->seq[0] = r->seq[1] = 0;
    r->len[0] = r->len[1] = 0;
}

void usbpad_ring_push(struct usbpad_ring *r, const void *buf, unsigned len)
{
    uint32_t n = r->count;
    unsigned slot = n & 1, i;
    const uint8_t *s = buf;
    if (len > USBPAD_REPORT_MAX)
        len = USBPAD_REPORT_MAX;
    r->seq[slot] = 2 * n + 1;               /* odd: being written */
    usbpad_barrier();
    for (i = 0; i < len; i++)
        r->buf[slot][i] = s[i];
    r->len[slot] = (uint8_t) len;
    usbpad_barrier();
    r->seq[slot] = 2 * n + 2;
    usbpad_barrier();
    r->count = n + 1;
}

int usbpad_ring_pop(const struct usbpad_ring *r, uint32_t *last, uint8_t *out,
                    unsigned *len, uint32_t *dropped)
{
    int tries;
    for (tries = 0; tries < 3; tries++) {
        uint32_t c = r->count, want = *last, s1;
        unsigned slot, n, i;
        usbpad_barrier();
        if (c == want)
            return 0;
        if (c - want > 2) {                 /* only the last two are kept */
            *dropped += c - want - 2;
            want = c - 2;
        }
        slot = want & 1;
        s1 = r->seq[slot];
        usbpad_barrier();
        if (s1 != 2 * want + 2) {           /* already overwritten / being rewritten */
            *dropped += 1;
            *last = want + 1;
            continue;
        }
        n = r->len[slot];
        if (n > USBPAD_REPORT_MAX)
            n = USBPAD_REPORT_MAX;
        for (i = 0; i < n; i++)
            out[i] = r->buf[slot][i];
        RING_TEST_HOOK();
        usbpad_barrier();
        if (r->seq[slot] != s1) {           /* producer got in while we copied */
            *dropped += 1;
            *last = want + 1;
            continue;
        }
        *len = n;
        *last = want + 1;
        return 1;
    }
    return 0;                               /* never wait on the producer */
}

/* ---- normalisation helpers ------------------------------------------------- */

int8_t usbpad_axis_u8(uint8_t v)
{
    int x = (int) v - 128;
    return (int8_t) (x < -127 ? -127 : x);
}

int8_t usbpad_axis_s16(int32_t v)
{
    if (v > 32767)
        v = 32767;
    if (v < -32767)
        v = -32767;
    return (int8_t) (v / 256);              /* truncates toward 0: +-127 at the ends */
}

/* (v - min) * to / (max - min), rounded, for max > min. off/span are scaled
 * down so off * 255 fits in 32 bits; ARMv5 has no divide instruction, so
 * this is one libgcc __aeabi_uidiv per axis. */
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

int8_t usbpad_axis_range(int32_t v, int32_t min, int32_t max)
{
    if (max <= min)
        return 0;
    return (int8_t) ((int32_t) scale(v, min, max, 254) - 127);
}

uint8_t usbpad_trigger_range(int32_t v, int32_t min, int32_t max)
{
    if (max <= min)
        return 0;
    return (uint8_t) scale(v, min, max, 255);
}

uint32_t usbpad_hat_bits(int dir)
{
    static const uint8_t bits[8] = {
        USBPAD_UP, USBPAD_UP | USBPAD_RIGHT, USBPAD_RIGHT, USBPAD_DOWN | USBPAD_RIGHT,
        USBPAD_DOWN, USBPAD_DOWN | USBPAD_LEFT, USBPAD_LEFT, USBPAD_UP | USBPAD_LEFT,
    };
    return dir >= 0 && dir < 8 ? bits[dir] : 0;
}

/* Hysteresis: a direction turns on at on_pct and stays on until it falls to
 * off_pct or below. full = 127 for sticks, 255 for triggers. */
static uint32_t held_bit(int a, int full, uint32_t held, uint32_t bit)
{
    if (a * 100 >= config.on_pct * full)
        return bit;
    if ((held & bit) && a * 100 > config.off_pct * full)
        return bit;
    return 0;
}

static uint32_t stick_dpad(int v, uint32_t held, uint32_t neg, uint32_t pos)
{
    return v < 0 ? held_bit(-v, 127, held, neg) : held_bit(v, 127, held, pos);
}

void usbpad_get_config(struct usbpad_config *cfg)
{
    if (cfg)
        *cfg = config;
}

int usbpad_set_config(const struct usbpad_config *cfg)
{
    if (!cfg || cfg->on_pct < 1 || cfg->on_pct > 100 || cfg->off_pct >= cfg->on_pct)
        return USBPAD_EINVAL;
    config = *cfg;
    config.stick_dpad = cfg->stick_dpad != 0;
    return 0;
}

/* ---- main task: poll -------------------------------------------------------- */

#define BUTTON_MASK ((1u << USBPAD_NBUTTONS) - 1)

/* An IN error: the pad's last report is stale, so every button comes up
 * (a report that arrives later sets what it carries again). Done when the
 * reports that preceded the error are consumed. */
static void apply_error(struct seat *s)
{
    if (s->err_pending && (int32_t) (s->cursor - s->err_mark) >= 0) {
        memset(&s->in, 0, sizeof s->in);
        s->err_pending = 0;
    }
}

static void service_port(unsigned i)
{
    struct port *p = &ports[i];
    struct seat *s = &seats[i];
    uint8_t st = p->state;
    usbpad_barrier();

    if (st == PORT_LIVE) {
        uint8_t buf[USBPAD_REPORT_MAX];
        unsigned len, k;
        if (!s->known) {
            memset(s, 0, sizeof *s);
            s->known = 1;
            s->player = -1;
            s->order = ++order_seq;
        }
        uint32_t drop0 = s->dropped;
        if (p->io_err != s->err_seen) {
            usbpad_barrier();
            s->err_seen = p->io_err;
            s->err_mark = p->err_mark;
            s->err_pending = 1;
        }
        apply_error(s);
        for (k = 0; !s->dead && k < 4; k++) {
            if (!usbpad_ring_pop(&p->ring, &s->cursor, buf, &len, &s->dropped))
                break;
            if (p->cls->report(&p->drv, buf, len, &s->in))
                s->reports++;
            apply_error(s);
        }
        dropped_total += s->dropped - drop0;
    } else if (st == PORT_GONE) {
        if (s->known && s->player >= 0) {
            int pl = s->player;
            memset(&players[pl], 0, sizeof players[pl]);    /* buttons up at once */
            player_port[pl] = -1;
            push_event(USBPAD_EV_DISCONNECTED, pl, p->drv.kind, p->ifc.vid, p->ifc.pid);
        }
        memset(s, 0, sizeof *s);
        s->player = -1;
        usbpad_barrier();                   /* done with the port before freeing it */
        p->state = PORT_FREE;
    }
}

static void assign_players(void)
{
    unsigned pl, i;
    for (pl = 0; pl < USBPAD_PLAYERS; pl++) {
        int best = -1;
        if (player_port[pl] >= 0)
            continue;
        for (i = 0; i < USBPAD_MAX_PORTS; i++)
            if (seats[i].known && !seats[i].dead && !ports[i].drv.failed &&
                seats[i].player < 0 && ports[i].state == PORT_LIVE &&
                (best < 0 || seats[i].order < seats[best].order))
                best = (int) i;
        if (best < 0)
            break;
        seats[best].player = (int8_t) pl;
        player_port[pl] = (int8_t) best;
        ports[best].drv.player = (int8_t) pl;
        memset(&last_notice, 0, sizeof last_notice);
        push_event(USBPAD_EV_CONNECTED, (int) pl, ports[best].drv.kind,
                   ports[best].ifc.vid, ports[best].ifc.pid);
    }
}

static void publish(unsigned pl)
{
    struct usbpad_state *o = &players[pl];
    const struct port *p;
    struct seat *s;
    int i = player_port[pl];
    if (i < 0)
        return;                             /* stays zeroed */
    p = &ports[i];
    s = &seats[i];
    s->stick = config.stick_dpad
        ? stick_dpad(s->in.lx, s->stick, USBPAD_LEFT, USBPAD_RIGHT) |
          stick_dpad(s->in.ly, s->stick, USBPAD_UP, USBPAD_DOWN)
        : 0;
    s->trig = held_bit(s->in.lt, 255, s->trig, USBPAD_L2) |
              held_bit(s->in.rt, 255, s->trig, USBPAD_R2);
    o->buttons = (s->in.buttons & BUTTON_MASK) | s->stick | s->trig;
    o->raw = s->in.raw;
    o->lx = s->in.lx < -127 ? -127 : s->in.lx;   /* classes may not clamp -128 */
    o->ly = s->in.ly < -127 ? -127 : s->in.ly;
    o->rx = s->in.rx < -127 ? -127 : s->in.rx;
    o->ry = s->in.ry < -127 ? -127 : s->in.ry;
    o->lt = s->in.lt;
    o->rt = s->in.rt;
    o->connected = 1;
    o->kind = p->drv.kind;
    o->vid = p->ifc.vid;
    o->pid = p->ifc.pid;
    o->reports = s->reports;
}

void usbpad_drv_fail(struct usbpad_drv *drv, int err)
{
    if (drv && !drv->failed)
        drv->failed = (int8_t) (err < 0 && err >= -128 ? err : USBPAD_EIO);
}

static void class_line(const struct port *p, int brief, struct usbpad_text *t);

static void note_gave_up(const struct port *p)
{
    struct usbpad_text t;
    usbpad_text_init(&t, gave_up_brief, sizeof gave_up_brief);
    class_line(p, 1, &t);
    usbpad_text_init(&t, gave_up_long, sizeof gave_up_long);
    class_line(p, 0, &t);
}

/* The class gave up on a LIVE port (usbpad_drv_fail): release its player
 * at once, tell the program, and ignore the port until it detaches (the
 * backend keeps it LIVE; its GONE then posts nothing more). FAILED when the
 * backend had seen the pad stop answering (usbpad_port_stalled/_fail),
 * else UNSUPPORTED. */
static void fail_port(unsigned i)
{
    struct port *p = &ports[i];
    struct seat *s = &seats[i];
    struct usbpad_trace_in r;
    uint8_t step = p->fail_step ? p->fail_step : USBPAD_STEP_GAVE_UP;
    s->dead = 1;
    if (s->player >= 0) {
        int pl = s->player;
        memset(&players[pl], 0, sizeof players[pl]);
        player_port[pl] = -1;
        s->player = -1;
        p->drv.player = -1;
        push_event(USBPAD_EV_DISCONNECTED, pl, p->drv.kind, p->ifc.vid, p->ifc.pid);
    }
    push_event_ex(p->stalled ? USBPAD_EV_FAILED : USBPAD_EV_UNSUPPORTED, -1, p->drv.kind,
                  p->ifc.vid, p->ifc.pid, step, p->fail_ep, p->drv.failed);
    last_notice = events[(ev_first + ev_count - 1) % EVENTS];
    note_gave_up(p);
    memset(&r, 0, sizeof r);
    r.vid = p->ifc.vid;
    r.pid = p->ifc.pid;
    r.step = USBPAD_STEP_GAVE_UP;
    r.ep = p->fail_ep;
    r.port = (int8_t) i;
    r.err = p->drv.failed;
    r.arg = step;
    usbpad_trace_main(&r);
}

void usbpad_poll_input(void)
{
    unsigned pl;
    if (!running)
        return;
    for (pl = 0; pl < USBPAD_PLAYERS; pl++) {
        int i = player_port[pl];
        if (i < 0)
            continue;
        service_port((unsigned) i);
        /* A report decoder can give up, or the USB callback can mark the
         * port gone during the read. Release held keys for this sample. */
        if (ports[i].state == PORT_LIVE && !ports[i].drv.failed)
            publish(pl);
        else
            memset(&players[pl], 0, sizeof players[pl]);
    }
}

int usbpad_poll(void)
{
    unsigned i;
    int flags = 0;
    if (!running)
        return 0;
    trace_polls = trace_polls + 1;
    drain_notices();
    for (i = 0; i < USBPAD_MAX_PORTS; i++)
        service_port(i);
    assign_players();
    for (i = 0; i < USBPAD_MAX_PORTS; i++) {
        struct port *p = &ports[i];
        if (!seats[i].known || seats[i].dead || p->state != PORT_LIVE)
            continue;
        if (p->cls->tick && !p->drv.failed)
            p->cls->tick(&p->drv, p->xp);
        /* Re-read state: an error from a device that detached meanwhile is
         * explained by the detach (GONE posts DISCONNECTED next poll). */
        usbpad_barrier();
        if (p->drv.failed && p->state == PORT_LIVE)
            fail_port(i);
    }
    for (i = 0; i < USBPAD_PLAYERS; i++)
        publish(i);
    if (active->poll)
        flags |= active->poll() & USBPAD_WANT_OS;
    if (ev_count)
        flags |= USBPAD_EVENTS;
    return flags;
}

const struct usbpad_state *usbpad_state(int player)
{
    if (player < 0 || player >= USBPAD_PLAYERS)
        return &empty_state;
    return &players[player];
}

uint32_t usbpad_dropped(void)
{
    return running ? dropped_total : 0;
}

int usbpad_count(void)
{
    int i, n = 0;
    if (!running)                           /* player_port is set up by init */
        return 0;
    for (i = 0; i < USBPAD_PLAYERS; i++)
        n += player_port[i] >= 0;
    return n;
}

/* ---- init / shutdown ---------------------------------------------------------- */

int usbpad_init_backend(const struct usbpad_backend *be, unsigned flags)
{
    int r;
    if (running)
        return 0;
    if (!be || !be->init)
        return USBPAD_EINVAL;
    reset_all();
    trace_reset();                          /* kept past shutdown, for the exit log */
    active = be;
    last_be = be;
    running = 1;                            /* callbacks may start inside init */
    r = be->init(flags);
    if (r < 0) {
        running = 0;
        active = NULL;
        reset_all();
        failed = be;
        init_err = r;
        return r;
    }
    failed = NULL;
    init_err = 0;
    return 0;
}

int usbpad_init(unsigned flags)
{
    unsigned i;
    int r = USBPAD_ENOTSUP;
    unsigned force = flags & (USBPAD_FORCE_OS | USBPAD_FORCE_HOST);
    if (running)
        return 0;
    for (i = 0; i < sizeof backends / sizeof backends[0]; i++) {
        const struct usbpad_backend *be = backends[i];
        if (!be || (force && !(force & be->force_flag)))
            continue;
        if ((r = usbpad_init_backend(be, flags)) == 0)
            return 0;
    }
    init_err = r;
    return r;
}

void usbpad_shutdown(void)
{
    if (!running)
        return;
    if (active->shutdown)
        active->shutdown();
    running = 0;
    active = NULL;
    reset_all();
}

void usbpad_set_wait_hook(void (*waiting)(void))
{
    usbpad_prog_hooks.waiting = waiting;
}

void usbpad_set_hooks(void (*sleep_tick)(void), int (*port_probe)(void))
{
    usbpad_prog_hooks.sleep_tick = sleep_tick;
    usbpad_prog_hooks.port_probe = port_probe;
}

int usbpad_diag(char *buf, unsigned size)
{
    if (buf && size)
        buf[0] = 0;
    if (!last_be || !last_be->diag)
        return 0;
    return last_be->diag(buf, buf ? size : 0);
}

/* ---- text ----------------------------------------------------------------------- */

const char *usbpad_kind_name(int kind)
{
    static const char *const names[USBPAD_KIND_COUNT] = {
        "USB device", "USB gamepad", "Xbox 360", "Xbox One",
        "DualShock 4", "DualSense", "Switch Pro",
    };
    return kind > 0 && kind < USBPAD_KIND_COUNT ? names[kind] : names[0];
}

#define put usbpad_text_put         /* the short names this file always used */
#define put_hex4 usbpad_text_hex4

void usbpad_text_init(struct usbpad_text *t, char *buf, unsigned size)
{
    t->buf = buf;
    t->size = buf ? size : 0;
    t->len = 0;
    if (t->size)
        buf[0] = 0;
}

/* Not inlined (2026-11-14): the text builders call it dozens of times. */
__attribute__((noinline)) void usbpad_text_put(struct usbpad_text *t, const char *s)
{
    for (; *s; s++) {
        if (t->len + 1 < t->size)
            t->buf[t->len] = *s;
        t->len++;
    }
    if (t->size)
        t->buf[t->len < t->size ? t->len : t->size - 1] = 0;
}

void usbpad_text_hex4(struct usbpad_text *t, unsigned v)
{
    char h[5];
    int i;
    for (i = 3; i >= 0; i--, v >>= 4)
        h[i] = "0123456789abcdef"[v & 15];
    h[4] = 0;
    put(t, h);
}

__attribute__((noinline)) void usbpad_text_dec(struct usbpad_text *t, long v)
{
    char d[12];
    unsigned long u = v < 0 ? 0ul - (unsigned long) v : (unsigned long) v;
    int i = (int) sizeof d - 1;
    d[i] = 0;
    do {
        d[--i] = (char) ('0' + u % 10);
        u /= 10;
    } while (u && i > 1);
    if (v < 0)
        d[--i] = '-';
    put(t, d + i);
}

static void put_ids(struct usbpad_text *t, uint16_t vid, uint16_t pid)
{
    put_hex4(t, vid);
    put(t, ":");
    put_hex4(t, pid);
}

int usbpad_event_text(const struct usbpad_event *ev, char *buf, unsigned size)
{
    struct usbpad_text t = { buf, buf ? size : 0, 0 };
    char num[2] = { 0, 0 };
    put(&t, "");
    if (!ev)
        return 0;
    num[0] = (char) ('1' + (ev->player >= 0 && ev->player < 9 ? ev->player : 0));
    switch (ev->type) {
    case USBPAD_EV_CONNECTED:
        put(&t, "Controller ");
        put(&t, num);
        put(&t, " connected (");
        put(&t, usbpad_kind_name(ev->kind));
        put(&t, ")");
        break;
    case USBPAD_EV_DISCONNECTED:
        put(&t, "Controller ");
        put(&t, num);
        put(&t, " disconnected");
        break;
    case USBPAD_EV_REPLUG_NEEDED:
        put(&t, "Plug the controller in again");
        break;
    case USBPAD_EV_NEEDS_POWER:
        put(&t, "Controller may need more power");
        break;
    case USBPAD_EV_UNSUPPORTED:
        put(&t, "Controller not supported (");
        put_ids(&t, ev->vid, ev->pid);
        put(&t, ")");
        break;
    case USBPAD_EV_FAILED:
        put(&t, "Controller stopped responding (");
        put_ids(&t, ev->vid, ev->pid);
        put(&t, ")");
        break;
    default:
        break;
    }
    return (int) (t.len < t.size ? t.len : (t.size ? t.size - 1 : 0));
}

const char *usbpad_status(void)
{
    static char buf[64];
    struct usbpad_text t = { buf, sizeof buf, 0 };
    int pl, n = usbpad_count();
    put(&t, "");
    if (!running) {
        const char *s = failed && failed->status ? failed->status() : NULL;
        put(&t, s ? s : init_err ? "USB pads unavailable" : "USB pads off");
        return buf;
    }
    if (n > 0) {
        for (pl = 0; pl < USBPAD_PLAYERS; pl++) {
            const struct usbpad_state *s = &players[pl];
            char lbl[4] = { 'P', (char) ('1' + pl), ' ', 0 };
            if (!s->connected)
                continue;
            if (t.len)
                put(&t, ", ");
            put(&t, lbl);
            put(&t, usbpad_kind_name(s->kind));
            if (n == 1) {
                put(&t, " ");
                put_ids(&t, s->vid, s->pid);
            }
        }
        return buf;
    }
    switch (last_notice.type) {
    case USBPAD_EV_REPLUG_NEEDED:
        put(&t, "Unplug and replug the controller");
        return buf;
    case USBPAD_EV_NEEDS_POWER:
    case USBPAD_EV_UNSUPPORTED:
    case USBPAD_EV_FAILED:
        usbpad_event_text(&last_notice, buf, sizeof buf);
        return buf;
    default:
        break;
    }
    {
        const char *s = active->status ? active->status() : NULL;
        put(&t, s ? s : "No controller");
    }
    return buf;
}

/* ---- the classes' bring-up words (2026-11-14) ---------------------------------- */

static void class_line(const struct port *p, int brief, struct usbpad_text *t)
{
    if (!brief) {
        put(t, p->cls && p->cls->name ? p->cls->name : "?");
        put(t, " ");
        put_ids(t, p->ifc.vid, p->ifc.pid);
        put(t, ": ");
    }
    if (p->drv.diag)
        p->drv.diag(&p->drv, brief, t);
    else if (brief)
        put(t, usbpad_kind_name(p->drv.kind));
    else
        put(t, "-");
}

int usbpad_class_diag(char *buf, unsigned size)
{
    struct usbpad_text t;
    unsigned i;
    usbpad_text_init(&t, buf, size);
    if (running)
        for (i = 0; i < USBPAD_MAX_PORTS; i++) {
            const struct port *p = &ports[i];
            if (p->state == PORT_CLAIMED && p->quiet) {
                usbpad_barrier();           /* quiet before cls/drv (usbpad_port_quiet) */
                if (p->cls && p->drv.diag) {
                    put(&t, "quiet: ");     /* what a failed bring-up had got by then */
                    class_line(p, 0, &t);
                    put(&t, "\n");
                }
                continue;
            }
            if (p->state != PORT_LIVE || !seats[i].known || seats[i].dead || !p->drv.diag)
                continue;
            class_line(p, 0, &t);
            put(&t, "\n");
        }
    if (gave_up_long[0]) {
        put(&t, "gave up: ");
        put(&t, gave_up_long);
        put(&t, "\n");
    }
    return (int) t.len;
}

/* ---- bring-up steps and errors as words (API level 6) ------------------------- */

const char *usbpad_step_name(int step)
{
    static const char *const n[USBPAD_STEP_COUNT] = {
        "-", "desc", "claim", "ctl_form", "out_open", "control", "out", "out_done",
        "set_report", "start", "in_open", "live", "quiet", "refused", "gave_up",
        "out_stuck", "in_err", "in_stale", "detach", "close",
        "abort", "free", "detach_end", "retire", "out_defer", "out_cb",
    };
    return step >= 0 && step < USBPAD_STEP_COUNT ? n[step] : "?";
}

/* TI's usbd_status words (CX II OS 6.4's usbd_errstr table, captured
 * 2026-11-14; nspire-usbshim usbshim_usb.h), shortened. */
static const char *os_status_word(int s)
{
    static const char *const n[21] = {
        "ok", "not started", "in progress", "not permitted", "no such entry", "I/O error",
        "not configured", "no memory", "busy", "no such device", "invalid argument",
        "not supported", "timed out", "suspended", "error", "test failed", "incorrect state",
        "stalled", "invalid parameter", "aborted", "short transfer",
    };
    return s >= 0 && s < 21 ? n[s] : "unknown";
}

static const char *drv_err_word(int e)
{
    static const char *const n[11] = {
        "ok", "transfer failed", "stalled", "timed out", "no endpoint", "busy",
        "bad argument", "no memory", "not supported", "no power", "no device",
    };
    return e <= 0 && e >= -10 ? n[-e] : "error";
}

/* "OS 11 not supported" / "transfer failed (-1)"; ok for 0. */
static void put_err(struct usbpad_text *t, int err, int step)
{
    if (err > 0) {
        if (err == 2 && (step == USBPAD_STEP_OUT || step == USBPAD_STEP_IN_OPEN || step == USBPAD_STEP_OUT_CB))
            put(t, "queued, ");
        put(t, "OS ");
        usbpad_text_dec(t, err);
        put(t, " ");
        put(t, os_status_word(err));
    } else if (err < 0) {
        put(t, drv_err_word(err));
        put(t, " (");
        usbpad_text_dec(t, err);
        put(t, ")");
    } else {
        put(t, "ok");
    }
}

static void put_hex2(struct usbpad_text *t, unsigned v)
{
    char h[3] = { "0123456789abcdef"[(v >> 4) & 15], "0123456789abcdef"[v & 15], 0 };
    put(t, h);
}

int usbpad_trace_text(const struct usbpad_trace *r, char *buf, unsigned size)
{
    struct usbpad_text t;
    char tk[2] = { 0, 0 };
    usbpad_text_init(&t, buf, size);
    if (!r)
        return 0;
    tk[0] = r->task ? r->task : '?';
    put(&t, tk);
    if (r->port >= 0) {
        put(&t, " p");
        usbpad_text_dec(&t, r->port);
    } else {
        put(&t, " p-");
    }
    put(&t, " ");
    put_ids(&t, r->vid, r->pid);
    put(&t, " ");
    put(&t, usbpad_step_name(r->step));
    if (r->ep) {
        put(&t, " ep");
        put_hex2(&t, r->ep);
    }
    switch (r->step) {
    case USBPAD_STEP_OUT:
    case USBPAD_STEP_SET_REPORT:
        put(&t, " ");
        usbpad_text_dec(&t, r->arg);
        put(&t, "B");
        break;
    case USBPAD_STEP_CONTROL:
        put(&t, " req ");
        put_hex2(&t, r->arg >> 8);
        put(&t, " ");
        put_hex2(&t, r->arg & 0xFF);
        break;
    case USBPAD_STEP_OUT_DONE:
    case USBPAD_STEP_IN_ERR:
        put(&t, " x");
        usbpad_text_dec(&t, r->arg);
        break;
    case USBPAD_STEP_START:
    case USBPAD_STEP_LIVE:
        put(&t, " ");
        put(&t, usbpad_kind_name(r->arg));
        break;
    case USBPAD_STEP_QUIET:
    case USBPAD_STEP_GAVE_UP:
        put(&t, " after ");
        put(&t, usbpad_step_name(r->arg));
        break;
    case USBPAD_STEP_IN_OPEN:
    case USBPAD_STEP_DESC:
        put(&t, " ");
        usbpad_text_dec(&t, r->arg);
        put(&t, "B packets");
        break;
    case USBPAD_STEP_DETACH:            /* backend_os.c, review F2 (2026-11-15) */
        if (r->arg & 1)
            put(&t, " quiet");
        if (r->arg & 2) {
            put(&t, " OUT in flight ");
            usbpad_text_dec(&t, r->arg >> 2);
            put(&t, " polls");
        }
        break;
    case USBPAD_STEP_CLOSE:
        if (r->arg & 2)
            put(&t, " OUT in flight aborted");
        put(&t, r->arg & 1 ? " (abort)" : r->arg & 2 ? "" : " (close)");
        break;
    case USBPAD_STEP_ABORT:             /* API 7 (R11w) */
        put(&t, r->arg & 1 ? " IN" : " OUT");
        if (r->arg & 2)
            put(&t, r->arg & 4 ? " in flight, called back" : " in flight, NO callback yet");
        else
            put(&t, " idle");
        break;
    case USBPAD_STEP_DETACH_END:
        if (r->arg & 1)
            put(&t, " IN kept");
        if (r->arg & 2)
            put(&t, " OUT kept");
        if (r->arg & 4)
            put(&t, " waiting OUT dropped");
        put(&t, " last IN ");
        usbpad_text_dec(&t, r->arg >> 3);
        put(&t, " polls ago, ");
        usbpad_text_dec(&t, r->err);
        put(&t, " reports");
        put(&t, ": ok");
        return (int) (t.len < t.size ? t.len : (t.size ? t.size - 1 : 0));
    case USBPAD_STEP_RETIRE:
        put(&t, r->arg & 1 ? " IN" : "");
        put(&t, r->arg & 2 ? " OUT" : "");
        break;
    case USBPAD_STEP_OUT_DEFER:
        put(&t, " ");
        usbpad_text_dec(&t, r->arg);
        put(&t, "B to the IN completion");
        break;
    case USBPAD_STEP_OUT_CB:
        put(&t, " x");
        usbpad_text_dec(&t, r->arg);
        put(&t, " from the IN completion");
        break;
    default:
        break;
    }
    put(&t, ": ");
    put_err(&t, r->err, r->step);
    return (int) (t.len < t.size ? t.len : (t.size ? t.size - 1 : 0));
}

int usbpad_event_detail(const struct usbpad_event *ev, char *buf, unsigned size)
{
    struct usbpad_text t;
    usbpad_text_init(&t, buf, size);
    if (!ev || (ev->type != USBPAD_EV_UNSUPPORTED && ev->type != USBPAD_EV_FAILED) || !ev->step)
        return 0;
    put(&t, usbpad_step_name(ev->step));
    put(&t, ": ");
    put_err(&t, ev->err, ev->step);
    if (ev->ep) {
        put(&t, " (ep ");
        put_hex2(&t, ev->ep);
        put(&t, ")");
    }
    return (int) (t.len < t.size ? t.len : (t.size ? t.size - 1 : 0));
}

void usbpad_trace_diag(struct usbpad_text *t, unsigned n)
{
    struct usbpad_trace got[16], tmp;
    unsigned k, cnt = 0, i, j;
    char line[96];
    if (n > 8)
        n = 8;
    for (k = 0; k < 2; k++) {
        const struct trace_ring *g = k ? &tr_main : &tr_usb;
        uint32_t h = g->head, idx = h > n ? h - n : 0;
        for (; idx != h; idx++)
            if (trace_copy(g, idx, &got[cnt]))
                cnt++;
    }
    for (i = 1; i < cnt; i++)               /* by poll; the USB ring first on a tie */
        for (j = i; j > 0 && (int32_t) (got[j - 1].poll - got[j].poll) > 0; j--) {
            tmp = got[j];
            got[j] = got[j - 1];
            got[j - 1] = tmp;
        }
    for (i = cnt > n ? cnt - n : 0; i < cnt; i++) {
        usbpad_trace_text(&got[i], line, sizeof line);
        put(t, "trace[");
        usbpad_text_dec(t, (long) got[i].poll);
        put(t, "]: ");
        put(t, line);
        put(t, "\n");
    }
}

int usbpad_detail(int player, char *buf, unsigned size)
{
    struct usbpad_text t;
    usbpad_text_init(&t, buf, size);
    if (!running)
        return 0;
    if (player < 0)
        put(&t, gave_up_brief);
    else if (player < USBPAD_PLAYERS && player_port[player] >= 0)
        class_line(&ports[player_port[player]], 1, &t);
    return (int) (t.len < t.size ? t.len : (t.size ? t.size - 1 : 0));
}
