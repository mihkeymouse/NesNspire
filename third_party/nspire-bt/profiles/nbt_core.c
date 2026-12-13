/* nspire-bt profiles: the manager. Life cycle (start / power / stop / poll),
 * GAP (Classic inquiry + LE scan, remote names, pairing: SSP just works, a
 * fixed legacy PIN, LE Secure Connections just works), the device records
 * kept in the port's TLV store, the probe of an unknown device, auto-
 * reconnect, events and status text. HID pads: nbt_hid.c; headphones:
 * nbt_a2dp.c.
 *
 * Every device found is listed (owner, 2026-11-17): nothing filtered,
 * sorted pads, headphones, unknown, other; strongest first. */
#include <stdio.h>
#include <string.h>
#include "btstack.h"
#include "classic/btstack_link_key_db_tlv.h"
#ifdef NBT_LE_CONNECT
#include "ble/le_device_db_tlv.h"
#ifdef NBT_ATT_SERVER
#include "nbt_gatt.h"               /* our own GATT database: GAP + GATT service only */
#endif
#endif
#include "nbt_internal.h"

/* ---- state -------------------------------------------------------------- */

static bt_port_config_t port_cfg;           /* the last start's (the port's clock, OS sleep, folder) */
static uint8_t have_cfg;
static int state = NSPIRE_BT_OFF;
static uint8_t stack_up;                    /* the port started and the profiles set up, not stopped */
static uint8_t powered;                     /* HCI_STATE_WORKING seen since power-on */
static uint8_t want_flush;
static const btstack_tlv_t *tlv;
static void *tlv_ctx;
static btstack_packet_callback_registration_t hci_cb;
#ifdef NBT_LE_CONNECT
static btstack_packet_callback_registration_t sm_cb;
#endif
static char status_buf[96];
/* r19-bt: why LE controllers can't connect on this dongle ("" while they can): the run goes on Classic only */
static char le_problem[48];
static uint8_t attempt_of(const uint8_t *addr);    /* (the attempts: below) */
static int held_find(const uint8_t *addr);
static uint32_t n_events_dropped, n_pin, n_ssp, n_pair_ok, n_pair_fail;

uint32_t nbt_now(void)
{
    return btstack_run_loop_get_time_ms();
}

/* ---- events --------------------------------------------------------------- */

#define EVQ 16
static struct nspire_bt_event evq[EVQ];
static unsigned ev_rd, ev_wr;
static void att_ended(const uint8_t *addr);

void nbt_post(int type, int player, int kind, int dev_type, const uint8_t *addr, const char *name, int err)
{
    struct nspire_bt_event *e;
    if (ev_wr - ev_rd >= EVQ) {
        ev_rd++;                            /* drop the oldest */
        n_events_dropped++;
    }
    /* (r19-bt) a connect that fails because BTstack is going off under it while Bluetooth is wanted (the
     * watchdog's restart, the dongle gone; not the player's own off: RADIO_OFF first) says so */
    if (type == NSPIRE_BT_EV_CONNECT_FAILED && state == NSPIRE_BT_ON && stack_up &&
        hci_get_state() != HCI_STATE_WORKING)
        err = NSPIRE_BT_ERESTART;
    e = &evq[ev_wr++ % EVQ];
    memset(e, 0, sizeof *e);
    e->type = (uint8_t) type;
    e->player = (int8_t) player;
    e->kind = (uint8_t) kind;
    e->dev_type = (uint8_t) dev_type;
    if (addr)
        memcpy(e->addr, addr, 6);
    e->err = (int16_t) err;
    if (name)
        snprintf(e->name, sizeof e->name, "%s", name);
    if (addr && (type == NSPIRE_BT_EV_PAD_CONNECTED || type == NSPIRE_BT_EV_AUDIO_CONNECTED ||
                 type == NSPIRE_BT_EV_CONNECT_FAILED || type == NSPIRE_BT_EV_NOT_SUPPORTED ||
                 type == NSPIRE_BT_EV_PAD_REFUSED))
        att_ended(addr);                    /* (its outcome: the next one starts at the next poll) */
    /* (r19-le) the player's attempt's record: its end */
    if (addr && (type == NSPIRE_BT_EV_PAD_CONNECTED || type == NSPIRE_BT_EV_AUDIO_CONNECTED)) {
        if (!nbt_att_end(addr, NBT_AR_CONNECTED, 0))
            nbt_att_auto(1);
    } else if (addr && type == NSPIRE_BT_EV_CONNECT_FAILED) {
        nbt_att_end(addr, NBT_AR_FAILED, err);
    } else if (addr && type == NSPIRE_BT_EV_NOT_SUPPORTED) {
        nbt_att_end(addr, NBT_AR_NOT_SUPPORTED, err);
    } else if (addr && type == NSPIRE_BT_EV_PAD_REFUSED) {
        nbt_att_end(addr, NBT_AR_REFUSED, err);
    } else if (addr && type == NSPIRE_BT_EV_PAIRED) {
        nbt_att_stage(addr, NBT_AS_PAIRED);
    }
}

int nspire_bt_next_event(struct nspire_bt_event *ev)
{
    if (ev_rd == ev_wr)
        return 0;
    *ev = evq[ev_rd++ % EVQ];
    return 1;
}

/* ---- records (TLV): one per paired device ------------------------------------ */

#define NREC (NVM_NUM_LINK_KEYS + NVM_NUM_DEVICE_DB_ENTRIES)
#define REC_TAG(i) ((uint32_t) 'N' << 24 | (uint32_t) 'B' << 16 | (uint32_t) 'R' << 8 | (uint32_t) (i))
struct rec_disk {                           /* what is stored (versioned by size) */
    uint8_t addr[6], type, kind, last, le, addr_type, pad;
    char name[32];
};
static struct rec_mem {
    struct nbt_record r;
    uint8_t le, addr_type;
    uint8_t le_auto_fails;                  /* (r19-le) back by itself and not secured, in a row (not stored) */
} rec[NREC];

static void records_load(void)
{
    unsigned i;
    memset(rec, 0, sizeof rec);
    if (!tlv)
        return;
    for (i = 0; i < NREC; i++) {
        struct rec_disk d;
        if (tlv->get_tag(tlv_ctx, REC_TAG(i), (uint8_t *) &d, sizeof d) != (int) sizeof d)
            continue;
        memcpy(rec[i].r.addr, d.addr, 6);
        rec[i].r.type = d.type;
        rec[i].r.kind = d.kind;
        rec[i].r.last = d.last;
        rec[i].r.valid = 1;
        rec[i].le = d.le;
        rec[i].addr_type = d.addr_type;
        memcpy(rec[i].r.name, d.name, sizeof d.name);
        rec[i].r.name[sizeof rec[i].r.name - 1] = 0;
    }
}

void nbt_mark_dirty(void)
{
    want_flush = 1;
}

static void record_store(unsigned i)
{
    struct rec_disk d;
    if (!tlv)
        return;
    memset(&d, 0, sizeof d);
    memcpy(d.addr, rec[i].r.addr, 6);
    d.type = rec[i].r.type;
    d.kind = rec[i].r.kind;
    d.last = rec[i].r.last;
    d.le = rec[i].le;
    d.addr_type = rec[i].addr_type;
    memcpy(d.name, rec[i].r.name, sizeof d.name);
    tlv->store_tag(tlv_ctx, REC_TAG(i), (const uint8_t *) &d, sizeof d);
    nbt_mark_dirty();
}

struct nbt_record *nbt_record_find(const uint8_t *addr)
{
    unsigned i;
    for (i = 0; i < NREC; i++)
        if (rec[i].r.valid && memcmp(rec[i].r.addr, addr, 6) == 0)
            return &rec[i].r;
    return NULL;
}

static unsigned rec_index(const struct nbt_record *r)
{
    return (unsigned) ((const struct rec_mem *) (const void *) r - rec);
}

/* Stored (and the flush asked for) only when something changed: a pad that
 * reconnects writes nothing. */
struct nbt_record *nbt_record_add(const uint8_t *addr, int type, const char *name)
{
    struct nbt_record *r = nbt_record_find(addr);
    unsigned i, victim = 0;
    int changed = !r;
    if (!r) {
        for (i = 0; i < NREC && rec[i].r.valid; i++)
            ;
        if (i == NREC) {                    /* full: the first non-last one goes */
            for (i = 0; i < NREC && rec[i].r.last; i++)
                ;
            victim = i < NREC ? i : 0;
            i = victim;
        }
        memset(&rec[i], 0, sizeof rec[i]);
        memcpy(rec[i].r.addr, addr, 6);
        rec[i].r.valid = 1;
        r = &rec[i].r;
    }
    if (type != NSPIRE_BT_DEV_UNKNOWN && r->type != type) {
        r->type = (uint8_t) type;
        changed = 1;
    }
    if (name && *name && strncmp(r->name, name, sizeof r->name - 1)) {
        snprintf(r->name, sizeof r->name, "%s", name);
        changed = 1;
    }
    if (changed)
        record_store(rec_index(r));
    return r;
}

void nbt_record_save(struct nbt_record *r)
{
    if (r)
        record_store(rec_index(r));
}

static void record_drop(const uint8_t *addr)
{
    struct nbt_record *r = nbt_record_find(addr);
    if (!r)
        return;
    if (tlv)
        tlv->delete_tag(tlv_ctx, REC_TAG(rec_index(r)));
    memset(r, 0, sizeof *r);
    nbt_mark_dirty();
}

/* the last headphones: one record holds last = 1 */
static void set_last_headphones(const uint8_t *addr)
{
    unsigned i;
    for (i = 0; i < NREC; i++)
        if (rec[i].r.valid && rec[i].r.last && memcmp(rec[i].r.addr, addr, 6)) {
            rec[i].r.last = 0;
            record_store(i);
        }
}

/* ---- the scan list ---------------------------------------------------------- */

#define NSCAN 40
struct scan_entry {
    struct nspire_bt_device d;
    uint8_t  psrm;                          /* page scan repetition mode */
    uint16_t clock_offset;
    uint8_t  name_state;                    /* 0 to ask, 1 asked, 2 done */
    uint16_t appearance;
    uint8_t  has_hid;
    uint8_t  logged;                        /* bit 0 seen, bit 1 its name, bit 2 a controller, bit 3 a nameless one
                                               counted, bit 4 kept apart from its namesake: said */
    uint16_t company;                       /* LE manufacturer data's company id (0xFFFF none) */
    uint8_t  raw_logged;                    /* bit 0 its advertisement's bytes, bit 1 its scan response's */
    uint32_t heard_at;                      /* its last packet or inquiry result */
    /* (r19-le) one device, one row: */
    uint8_t  seen_br, seen_le;              /* heard by the inquiry / by the LE scan (a dual-mode device: both) */
    uint8_t  le_pad;                        /* its LE side says controller (the HID service, a gamepad appearance) */
    uint8_t  connectable;                   /* an LE connectable advertisement heard (ADV_IND, ADV_DIRECT_IND) */
    uint8_t  hidden;                        /* the same device as another row (dup): not listed */
    uint8_t  link_type;                     /* LE: the address type to connect with (link: the address) */
    uint8_t  link[6];                       /* LE: the address it advertises under now (an identity's row) */
};
/* (r19-bt) a search started again soon (the page searches on while it is open, as a phone does) keeps what the
 * last one heard this recently: its lines stay, its names are not asked again */
#define SCAN_KEEP_MS 15000
#ifdef ENABLE_BLE
#define NRAW 40                             /* raw advertisement lines a run, at most */
static unsigned n_raw;
#endif
static struct scan_entry scan[NSCAN];
static unsigned n_scan;
static uint8_t order[NSCAN], order_dirty;
static int scanning;                        /* 1 inquiry/LE scan, 2 asking names */
static int name_pending = -1;               /* NSCAN for an incoming pad outside the scan list */
static bd_addr_t name_addr;
static int cancel_name, scan_recover;
static uint32_t release_deadline;
static int inquiry_pending, inquiry_active, name_active, name_cancel_sent;
static int finish_inquiry_naturally;
static uint32_t inquiry_end;
static btstack_timer_source_t scan_timer;
/* (2026-12-04, later) The owner: "why it say search waits for the last search to end dont say that just do what
 * i wanna do i wanna search". A search asked for while the last one's inquiry is still ending (the TP-Link's is
 * left to end by itself) or a name is being asked runs from the ask: its LE scan at once, the last inquiry's
 * results its own, and its own inquiry joins the moment the radio is free (scan_inquiry_pump), the search then
 * running its whole time from there. Asked again while one runs: its time starts over. */
static uint8_t inq_due;                     /* the search's inquiry not begun yet: it joins when the radio is free */
static unsigned scan_secs;                  /* the search's length, its inquiry's */
static uint32_t scan_asked_at;              /* when it was asked (an inquiry that can't join in 15 s: LE only) */
#define INQ_JOIN_MS 15000u

static int rank(const struct nspire_bt_device *d)
{
    switch (d->type) {
    case NSPIRE_BT_DEV_PAD: return 0;
    case NSPIRE_BT_DEV_HEADPHONES: return 1;
    case NSPIRE_BT_DEV_UNKNOWN: return 2;
    default: return 3;
    }
}

static int before(const struct nspire_bt_device *a, const struct nspire_bt_device *b)
{
    if (rank(a) != rank(b))
        return rank(a) < rank(b);
    if (!a->name[0] != !b->name[0])
        return a->name[0] != 0;
    return a->rssi > b->rssi;
}

static unsigned n_shown;                   /* (r19-le) the rows listed: not the hidden doubles */
static void sort_scan(void)
{
    unsigned i, j;
    n_shown = 0;
    for (i = 0; i < n_scan; i++)
        if (!scan[i].hidden)
            order[n_shown++] = (uint8_t) i;
    for (i = 1; i < n_shown; i++) {
        uint8_t k = order[i];
        for (j = i; j > 0 && before(&scan[k].d, &scan[order[j - 1]].d); j--)
            order[j] = order[j - 1];
        order[j] = k;
    }
    order_dirty = 0;
}

static struct scan_entry *scan_find(const uint8_t *addr)
{
    unsigned i;
    for (i = 0; i < n_scan; i++)
        if (memcmp(scan[i].d.addr, addr, 6) == 0)
            return &scan[i];
    return NULL;
}

/* how the list found it, for the attempt's record: 1 inquiry, 2 LE scan, 4 both */
static int scan_found(const struct scan_entry *e)
{
    return e->seen_br && e->seen_le ? 4 : e->seen_le ? 2 : e->seen_br ? 1 : e->d.le ? 2 : 1;
}

/* Each device once in the log (and its name when it comes later, and once
 * more when a later packet makes it a controller). */
static unsigned n_nameless;                 /* (r19-le) nameless LE strangers heard: counted, not logged */
static void scan_log(struct scan_entry *e)
{
    uint8_t want = (uint8_t) (1 | (e->d.name[0] ? 2 : 0) | (e->d.type == NSPIRE_BT_DEV_PAD ? 4 : 0));
    if (e->d.le && !e->d.name[0] && e->d.type != NSPIRE_BT_DEV_PAD && !e->d.paired) {
        if (!(e->logged & 8)) {             /* (a crowd of beacons pushes nothing out of the log) */
            e->logged |= 8;
            n_nameless++;
        }
        return;
    }
    if ((e->logged & want) == want)
        return;
    if (e->d.le && e->company != 0xFFFF)
        NBT_LOG("scan %s LE app 0x%04X%s co 0x%04X rssi %d \"%s\" -> %s", bd_addr_to_str(e->d.addr), e->appearance,
                e->has_hid ? " HID" : "", e->company, e->d.rssi, e->d.name, nspire_bt_type_name(e->d.type));
    else if (e->d.le)
        NBT_LOG("scan %s LE app 0x%04X%s rssi %d \"%s\" -> %s", bd_addr_to_str(e->d.addr), e->appearance,
                e->has_hid ? " HID" : "", e->d.rssi, e->d.name, nspire_bt_type_name(e->d.type));
    else
        NBT_LOG("scan %s BR cod 0x%06lX rssi %d \"%s\" -> %s", bd_addr_to_str(e->d.addr), (unsigned long) e->d.cod,
                e->d.rssi, e->d.name, nspire_bt_type_name(e->d.type));
    e->logged |= want;
}

static void refresh_flags(struct scan_entry *e)
{
    struct nbt_record *r = nbt_record_find(e->d.addr);
    e->d.paired = r != NULL;
    if (r && e->d.type == NSPIRE_BT_DEV_UNKNOWN)
        e->d.type = r->type;
    if (!e->d.kind)
        e->d.kind = (uint8_t) (e->d.le ? nbt_le_kind(e->appearance, e->has_hid, e->d.type) :
                               nbt_cod_kind(e->d.cod, e->d.type));
    if (r && !e->d.name[0])
        snprintf(e->d.name, sizeof e->d.name, "%s", r->name);
    e->d.connected = (uint8_t) (nbt_hid_connected(e->d.addr) || nbt_a2dp_connected(e->d.addr));
    e->d.attempt = attempt_of(e->d.addr);
    e->d.held = (uint8_t) (held_find(e->d.addr) >= 0);
}

/* Admit named devices ahead of anonymous beacons, and an identified controller
 * ahead of unrelated named devices. Never recycle an entry in use. */
static struct scan_entry *scan_room(int8_t rssi, int priority)
{
    struct scan_entry *v = NULL;
    int best = 0;
    unsigned i;
    for (i = 0; i < n_scan; i++) {
        struct scan_entry *c = &scan[i];
        int rank = c->d.le && !c->d.name[0] ? 0 : 1;
        if ((int)i == name_pending || c->d.type == NSPIRE_BT_DEV_PAD || c->d.type == NSPIRE_BT_DEV_HEADPHONES ||
            nbt_record_find(c->d.addr) || attempt_of(c->d.addr) || held_find(c->d.addr) >= 0 ||
            nbt_hid_connected(c->d.addr) || nbt_a2dp_connected(c->d.addr))
            continue;
        if (rank >= priority && (rank || rssi <= c->d.rssi))
            continue;
        if (!v || rank < best || (rank == best && c->d.rssi < v->d.rssi)) {
            v = c;
            best = rank;
        }
    }
    if (!v)
        return NULL;
    NBT_LOG("scan: the list full: %s (rssi %d) makes room", bd_addr_to_str(v->d.addr), v->d.rssi);
    return v;
}

static struct scan_entry *scan_add(const uint8_t *addr, int8_t rssi, int worthy)
{
    struct scan_entry *e = scan_find(addr);
    if (e)
        return e;
    if (n_scan < NSCAN)
        e = &scan[n_scan++];
    else if (!(e = scan_room(rssi, worthy)))
        return NULL;
    memset(e, 0, sizeof *e);
    memcpy(e->d.addr, addr, 6);
    order_dirty = 1;
    return e;
}

/* (r19-le) One device, one row. A dual-mode device under one address is one
 * entry (scan_classic, scan_le). Under two addresses: a Classic row and an LE
 * row with the same name (a dual-mode chip's two addresses), or two LE rows
 * with the same name where one address is a resolvable private one (renewed
 * now and then), or one public and one random with the same maker and
 * appearance (a second advertising set): the row of the way it is connected
 * stays (LE
 * when its LE side says controller and takes connections, else Classic; of
 * two LE rows the connectable one, else the newer), the other is hidden; the
 * kept row is a controller if either said so. A row the player paired,
 * connected or is connecting is never the one hidden. */
static int wants_le(const struct scan_entry *e)
{
    return e->le_pad && e->connectable;
}

/* a resolvable private address (random, its two top bits 01): one device's address renewed now and then */
static int rpa(const struct scan_entry *e)
{
    return e->d.le && e->d.addr_type == 1 && (e->d.addr[0] & 0xC0) == 0x40;
}

static int busy_row(const struct scan_entry *e)
{
    return e->d.paired || e->d.connected || e->d.attempt;
}

/* (2026-12-04) The owner: "why 8bitdo wireless show up twice" (Dec 4; the rows' lines were among the 412 the log's
 * ring dropped, so what kept them apart is not known, and a rule that merges more would also merge two pads of one
 * model, as the tests' Xbox pads are). Two rows of one name kept apart are said once, with what differs. */
static void dedup(struct scan_entry *e)
{
    unsigned i;
    if (!e->d.name[0] || e->hidden)
        return;
    for (i = 0; i < n_scan; i++) {
        struct scan_entry *o = &scan[i], *drop, *keep;
        if (o == e || o->hidden || strcmp(o->d.name, e->d.name))
            continue;
        if (o->d.le != e->d.le) {
            struct scan_entry *le = e->d.le ? e : o, *br = e->d.le ? o : e;
            drop = wants_le(le) ? br : le;
        } else if (e->d.le && (rpa(e) || rpa(o) || (e->d.addr_type != o->d.addr_type && e->company == o->company &&
                                                     e->appearance == o->appearance))) {
            drop = o->connectable && !e->connectable ? e : o;
        } else {
            if (!(e->logged & 16) || !(o->logged & 16)) { /* (two Classic rows, two LE ones heard together: two devices) */
                char ea[18];                /* (bd_addr_to_str: one static buffer) */
                snprintf(ea, sizeof ea, "%s", bd_addr_to_str(e->d.addr));
                NBT_LOG("scan %s and %s: one name, kept apart (%s):", ea, bd_addr_to_str(o->d.addr),
                        e->d.le ? "LE" : "Classic");
                NBT_LOG("  \"%s\": address types %u/%u, company %04X/%04X, appearance %04X/%04X, %lu ms apart",
                        e->d.name, e->d.addr_type, o->d.addr_type, e->company, o->company, e->appearance, o->appearance,
                        (unsigned long) (e->heard_at > o->heard_at ? e->heard_at - o->heard_at
                                                                   : o->heard_at - e->heard_at));
            }
            e->logged |= 16;
            o->logged |= 16;
            continue;
        }
        keep = drop == o ? e : o;
        if (busy_row(drop)) {
            if (busy_row(keep))
                continue;
            keep = drop;
            drop = drop == o ? e : o;
        }
        drop->hidden = 1;
        if (drop->d.type == NSPIRE_BT_DEV_PAD && keep->d.type != NSPIRE_BT_DEV_HEADPHONES) {
            keep->d.type = NSPIRE_BT_DEV_PAD;
            keep->d.kind = NSPIRE_BT_KIND_CONTROLLER;
        }
        keep->seen_br |= drop->seen_br;
        keep->seen_le |= drop->seen_le;
        {
            char da[18];                    /* (bd_addr_to_str: one static buffer) */
            snprintf(da, sizeof da, "%s", bd_addr_to_str(drop->d.addr));
            NBT_LOG("scan %s: the same device as %s (\"%s\"): one row, %s", da, bd_addr_to_str(keep->d.addr),
                    keep->d.name, keep->d.le ? "LE" : "Classic");
        }
        order_dirty = 1;
        if (drop == e)
            return;
    }
}

static void scan_classic(const uint8_t *packet)
{
    bd_addr_t addr;
    struct scan_entry *e;

    char name[sizeof e->d.name] = "";
    uint32_t cod = gap_event_inquiry_result_get_class_of_device(packet);
    int8_t rssi = gap_event_inquiry_result_get_rssi_available(packet) ? (int8_t)gap_event_inquiry_result_get_rssi(packet) : 0;
    if (gap_event_inquiry_result_get_name_available(packet)) {
        unsigned n = gap_event_inquiry_result_get_name_len(packet);
        if (n >= sizeof name)
            n = sizeof name - 1;
        memcpy(name, gap_event_inquiry_result_get_name(packet), n);
    }
    gap_event_inquiry_result_get_bd_addr(packet, addr);
    if (!(e = scan_add(addr, rssi, nbt_cod_type(cod, name) == NSPIRE_BT_DEV_PAD ? 2 : 1)))
        return;
    e->seen_br = 1;
    if (e->d.le && wants_le(e)) {
        /* (r19-le) a dual-mode device its LE scan found first, its LE side a controller: one row, LE; the
         * inquiry's class and name kept for its word */
        e->d.cod = cod;
        if (!e->d.name[0] && name[0])
            memcpy(e->d.name, name, sizeof name);
        e->name_state = 2;                  /* (no Classic name asked of an LE row) */
        e->heard_at = nbt_now();
        scan_log(e);
        dedup(e);
        order_dirty = 1;
        return;
    }
    e->d.le = 0;
    e->d.cod = cod;
    e->psrm = gap_event_inquiry_result_get_page_scan_repetition_mode(packet);
    e->clock_offset = gap_event_inquiry_result_get_clock_offset(packet);
    if (gap_event_inquiry_result_get_rssi_available(packet))
        e->d.rssi = (int8_t) gap_event_inquiry_result_get_rssi(packet);
    if (gap_event_inquiry_result_get_name_available(packet)) {
        memcpy(e->d.name, name, sizeof name);
        e->name_state = 2;
    }
    e->heard_at = nbt_now();
    e->d.type = (uint8_t) nbt_cod_type(e->d.cod, e->d.name);
    if (e->le_pad && e->d.type != NSPIRE_BT_DEV_HEADPHONES)
        e->d.type = NSPIRE_BT_DEV_PAD;      /* (its LE side said so: one row, a controller) */
    e->d.kind = (uint8_t) nbt_cod_kind(e->d.cod, e->d.type);
    refresh_flags(e);
    scan_log(e);
    dedup(e);
    order_dirty = 1;
}

#ifdef ENABLE_BLE
/* (r19-bt: a crowded room's nameless LE devices, a pad never heard) Each
 * LE device's packets once in the log as they came, bounded (NRAW a run):
 * its first advertisement, and the first scan response of one that is
 * named or a controller (where its name is). */
static void scan_raw(struct scan_entry *e, uint8_t evt, int8_t rssi, const uint8_t *data, uint8_t len)
{
    static const char *const kinds[] = { "ind", "dir", "scan", "nonconn", "rsp" };
    char hex[2 * 31 + 1];
    uint8_t bit = (uint8_t) (evt == 4 ? 2 : 1);
    unsigned i;
    if ((e->raw_logged & bit) || n_raw >= NRAW || (!e->d.name[0] && e->d.type != NSPIRE_BT_DEV_PAD))
        return;                             /* (r19-le: a nameless stranger's bytes are not kept) */
    e->raw_logged |= bit;
    n_raw++;
    for (i = 0; i < len && i < 31; i++)
        snprintf(hex + 2 * i, 3, "%02X", data[i]);
    hex[2 * i] = 0;
    NBT_LOG("adv %s %s %d: %s", bd_addr_to_str(e->d.addr), evt < 5 ? kinds[evt] : "?", rssi, hex);
}

static void scan_le(const uint8_t *packet)
{
    bd_addr_t addr;
    struct scan_entry *e;
    ad_context_t it;
    const uint8_t *data = gap_event_advertising_report_get_data(packet);
    uint8_t len = gap_event_advertising_report_get_data_length(packet);
    uint8_t evt = gap_event_advertising_report_get_advertising_event_type(packet);
    int8_t rssi = (int8_t) gap_event_advertising_report_get_rssi(packet);
    char name[sizeof e->d.name];
    int name_full = 0, has_hid = 0;
    uint16_t appearance = 0, company = 0xFFFF;

    name[0] = 0;
    for (ad_iterator_init(&it, len, data); ad_iterator_has_more(&it); ad_iterator_next(&it)) {
        uint8_t t = ad_iterator_get_data_type(&it), n = ad_iterator_get_data_len(&it), i;
        const uint8_t *v = ad_iterator_get_data(&it);
        switch (t) {
        case BLUETOOTH_DATA_TYPE_SHORTENED_LOCAL_NAME:
        case BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME:
            if (n >= sizeof name)
                n = sizeof name - 1;
            memcpy(name, v, n);
            name[n] = 0;
            name_full = t == BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME;
            break;
        case BLUETOOTH_DATA_TYPE_APPEARANCE:
            if (n >= 2)
                appearance = (uint16_t) (v[0] | v[1] << 8);
            break;
        case BLUETOOTH_DATA_TYPE_INCOMPLETE_LIST_OF_16_BIT_SERVICE_CLASS_UUIDS:
        case BLUETOOTH_DATA_TYPE_COMPLETE_LIST_OF_16_BIT_SERVICE_CLASS_UUIDS:
            for (i = 0; i + 1 < n; i += 2)
                if ((v[i] | v[i + 1] << 8) == ORG_BLUETOOTH_SERVICE_HUMAN_INTERFACE_DEVICE)
                    has_hid = 1;
            break;
        case BLUETOOTH_DATA_TYPE_MANUFACTURER_SPECIFIC_DATA:
            if (n >= 2)
                company = (uint16_t) (v[0] | v[1] << 8);    /* (0x0006 Microsoft: the Xbox pad's, a PC's too) */
            break;
        default:
            break;
        }
    }
    gap_event_advertising_report_get_address(packet, addr);
    e = scan_find(addr);
    if (e && !e->d.le) {
        /* (r19-le) a dual-mode device the inquiry found, its LE side under the same address: one row; LE once
         * its LE side says controller and takes connections (the way such a pad is used), else Classic */
        e->seen_le = 1;
        if (has_hid || nbt_le_type(appearance, has_hid, name) == NSPIRE_BT_DEV_PAD)
            e->le_pad = 1;
        if (evt == 0 || evt == 1)
            e->connectable = 1;
        if (!e->d.name[0] && name[0])
            memcpy(e->d.name, name, sizeof e->d.name);   /* (its Classic name is still asked) */
        if (!wants_le(e) || e->d.connected || e->d.attempt) {
            if (e->le_pad && e->d.type != NSPIRE_BT_DEV_HEADPHONES)
                e->d.type = NSPIRE_BT_DEV_PAD;
            refresh_flags(e);
            order_dirty = 1;
            return;
        }
        NBT_LOG("scan %s: Classic and LE under one address: LE (its LE side is a controller)", bd_addr_to_str(addr));
        e->d.le = 1;
        e->company = 0xFFFF;
    }
    if (!e) {
        int worthy = nbt_le_type(appearance, has_hid, name) == NSPIRE_BT_DEV_PAD ? 2 : !!name[0];
        if (!(e = scan_add(addr, rssi, worthy)))
            return;
    }
    if (!e->d.le) {                         /* (new) */
        e->d.le = 1;
        e->company = 0xFFFF;
    }
    e->seen_le = 1;
    if (evt == 0 || evt == 1)
        e->connectable = 1;                 /* (ADV_IND, ADV_DIRECT_IND: it takes a connection) */
    if (has_hid || nbt_le_type(appearance, has_hid, name) == NSPIRE_BT_DEV_PAD)
        e->le_pad = 1;
    e->d.addr_type = gap_event_advertising_report_get_address_type(packet);
    e->d.rssi = rssi;
    e->heard_at = nbt_now();
    /* (what one packet says is kept: the name, once heard, stays; a complete one over a shortened one) */
    if (name[0] && (name_full || e->name_state != 2)) {
        memcpy(e->d.name, name, sizeof e->d.name);
        e->name_state = (uint8_t) (name_full ? 2 : 1);
    }
    if (appearance)
        e->appearance = appearance;
    if (has_hid)
        e->has_hid = 1;
    if (company != 0xFFFF)
        e->company = company;
    e->d.type = (uint8_t) nbt_le_type(e->appearance, e->has_hid, e->d.name);
    e->d.kind = (uint8_t) nbt_le_kind(e->appearance, e->has_hid, e->d.type);
    refresh_flags(e);
    scan_log(e);
    scan_raw(e, evt, rssi, data, len);
    dedup(e);
    order_dirty = 1;
}
#endif

void nbt_le_seen_as(const uint8_t *addr, int type)
{
    struct scan_entry *e = scan_find(addr);
    if (!e)
        return;
    e->d.type = (uint8_t) type;
    if (type == NSPIRE_BT_DEV_PAD && e->d.kind != NSPIRE_BT_KIND_KEYBOARD && e->d.kind != NSPIRE_BT_KIND_MOUSE)
        e->d.kind = NSPIRE_BT_KIND_CONTROLLER;
    order_dirty = 1;
}

static void forget_procedures(void)
{
    if (name_pending >= 0 && name_pending < NSCAN)
        scan[name_pending].name_state = 0;
    name_pending = -1;
    inquiry_pending = inquiry_active = finish_inquiry_naturally = name_active = name_cancel_sent = cancel_name = 0;
    release_deadline = 0;
}

/* The HID host can request a name for an incoming Classic connection even
 * without a Search row. Its pager is shared with discovery and connecting. */
void nbt_pad_request_name(const uint8_t *addr)
{
    if (name_pending >= 0 || inquiry_pending)
        return;
    memcpy(name_addr, addr, sizeof name_addr);
    name_pending = NSCAN;
    name_active = name_cancel_sent = cancel_name = 0;
    if (gap_remote_name_request(name_addr, 0x01, 0) != ERROR_CODE_SUCCESS)
        name_pending = -1;
}

static void wait_for_procedures(void)
{
    if (!inquiry_pending && name_pending < 0)
        return;
    cancel_name = name_pending >= 0;
    if (!release_deadline)
        release_deadline = (nbt_now() + 14000u) | 1u;
}

/* BTstack accepts Inquiry Cancel only after Inquiry command status. A remote
 * name request also occupies the pager until its completion (including a
 * cancelled one). Keep ownership while the controller acknowledges shutdown. */
static void scan_quiesce(void)
{
    if (!inquiry_pending && name_pending < 0) {
        release_deadline = 0;
        return;
    }
    if (state != NSPIRE_BT_ON || scanning == 1 || scan_recover)
        return;
    if (release_deadline && (int32_t)(nbt_now() - release_deadline) >= 0) {
        /* The command may have returned credits with no terminal event.
         * No new page is safe until a known fresh controller session. */
        NBT_LOG("scan: controller did not end discovery; restarting Bluetooth");
        scan_recover = 1;
        bt_port_power(0);
        return;
    }
    if (finish_inquiry_naturally && (int32_t)(nbt_now() - inquiry_end) >= 0)
        finish_inquiry_naturally = 0;
    if (!finish_inquiry_naturally && inquiry_pending && inquiry_active && gap_inquiry_stop() == ERROR_CODE_SUCCESS)
        inquiry_active = 0;
    if (cancel_name && name_pending >= 0 && name_active && !name_cancel_sent && hci_can_send_command_packet_now()) {
        name_cancel_sent = 1;
        if (hci_send_cmd(&hci_remote_name_request_cancel, name_addr) != ERROR_CODE_SUCCESS)
            name_cancel_sent = 0;
    }
}

static void scan_finish(void)
{
    btstack_run_loop_remove_timer(&scan_timer);
#ifdef ENABLE_BLE
    gap_stop_scan();
#endif
    scanning = 0;
    inq_due = 0;
    wait_for_procedures();
    scan_quiesce();
    NBT_LOG("scan done: %u devices (%u nameless LE devices heard, not listed or logged)", n_scan, n_nameless);
    n_nameless = 0;
    nbt_post(NSPIRE_BT_EV_SCAN_DONE, -1, 0, 0, NULL, NULL, 0);
}

/* Classic names after the inquiry, one request at a time. */
static void next_name(void)
{
    unsigned i;
    for (i = 0; i < n_scan; i++) {
        struct scan_entry *e = &scan[i];
        if (e->d.le || e->name_state != 0)
            continue;
        e->name_state = 1;
        name_pending = (int) i;
        memcpy(name_addr, e->d.addr, sizeof name_addr);
        name_active = name_cancel_sent = cancel_name = 0;
        if (gap_remote_name_request(e->d.addr, e->psrm, (uint16_t) (e->clock_offset | 0x8000)) == 0)
            return;
        name_pending = -1;
        e->name_state = 2;                  /* refused: give up on it */
    }
    scan_finish();
}

static void scan_timeout(btstack_timer_source_t *ts)
{
    (void) ts;
    if (scanning == 1 && inq_due && nbt_now() - scan_asked_at < INQ_JOIN_MS) {
        btstack_run_loop_set_timer(&scan_timer, 1000);  /* (its inquiry still to join: the LE scan goes on) */
        btstack_run_loop_add_timer(&scan_timer);
        return;
    }
    if (scanning == 1 && inq_due) {
        inq_due = 0;
        NBT_LOG("scan: its inquiry never got the radio (%lu ms): LE only", (unsigned long) (nbt_now() - scan_asked_at));
    }
    if (scanning == 1) {
#ifdef ENABLE_BLE
        gap_stop_scan();
#endif
        scanning = 2;
        scan_quiesce();
        /* the names: 10 s at most (a request the controller never answers
         * must not keep the scan going for good) */
        btstack_run_loop_set_timer(&scan_timer, 10000);
        btstack_run_loop_add_timer(&scan_timer);
        if (!inquiry_pending)
            next_name();
    } else if (scanning == 2) {
        NBT_LOG("scan: names too slow");
        scan_finish();
    }
}

static unsigned scan_wanted;               /* (r19-le) a search asked for, waiting: below, scan_start_ */
static const char *scan_why;
static int scan_now(unsigned seconds);

static void scan_inquiry_pump(void);

/* The search's inquiry, scan_secs long. 0: asked of BTstack. */
static int inquiry_now(void)
{
    uint8_t duration = (uint8_t)((scan_secs * 100 + 127) / 128);
    inquiry_end = nbt_now() + duration * 1280u + 1000;
    finish_inquiry_naturally = inquiry_active = 0;
    inquiry_pending = 1;
    release_deadline = 0;                   /* (a fresh inquiry: the last one's end is no longer awaited) */
    if (gap_inquiry_start(duration) != 0) {
        inquiry_pending = 0;
        return NSPIRE_BT_ESTACK;
    }
    return 0;
}

static void scan_timer_from_now(void)
{
    btstack_run_loop_remove_timer(&scan_timer);
    btstack_run_loop_set_timer_handler(&scan_timer, scan_timeout);
    btstack_run_loop_set_timer(&scan_timer, scan_secs * 1000 + 500);
    btstack_run_loop_add_timer(&scan_timer);
}

static int scan_now(unsigned seconds)
{
    unsigned i;
    if (seconds < 1)
        seconds = 1;
    if (seconds > 30)
        seconds = 30;
    scan_secs = seconds;
    scan_asked_at = nbt_now();
    /* keep what is connected or paired, and what the last search heard lately; drop the rest */
    for (i = 0; i < n_scan;) {
        refresh_flags(&scan[i]);
        if (!scan[i].d.connected && !scan[i].d.paired && nbt_now() - scan[i].heard_at > SCAN_KEEP_MS) {
            scan[i] = scan[--n_scan];
            continue;
        }
        i++;
    }
    order_dirty = 1;
    /* the last search's inquiry still ending, a name being asked, or BTstack's inquiry not idle yet: the LE scan
     * now, the inquiry the moment the radio is free */
    inq_due = inquiry_pending || name_pending >= 0 || inquiry_now() != 0;
#ifdef ENABLE_BLE
    gap_set_scan_parameters(1, 0x0060, 0x0030);     /* active (names in scan responses), 60/30 ms */
    gap_start_scan();
#endif
    scanning = 1;
    if (inq_due)
        NBT_LOG("scan: %u s, LE now, its inquiry when the radio is free (%s)", seconds,
                inquiry_pending ? "the last inquiry still ending" : name_pending >= 0 ? "a name being asked"
                                                                     : "BTstack's inquiry not idle");
    else
        NBT_LOG("scan: %u s, inquiry + LE", seconds);
    scan_timer_from_now();
    return 0;
}

static void scan_stop_(void)
{
    scan_wanted = 0;
    if (scanning)
        scan_finish();
}

int nspire_bt_scanning(void)
{
    return scanning != 0 || scan_wanted != 0;
}

const char *nspire_bt_scan_waits(void)
{
    return scan_wanted && !scanning && scan_why ? scan_why : "";
}

int nspire_bt_scan_count(void)
{
    if (order_dirty)
        sort_scan();
    return (int) n_shown;
}

const struct nspire_bt_device *nspire_bt_scan_result(int i)
{
    if (order_dirty)
        sort_scan();
    if (i < 0 || (unsigned) i >= n_shown)
        return NULL;
    refresh_flags(&scan[order[i]]);
    return &scan[order[i]].d;
}

const char *nspire_bt_type_name(int type)
{
    switch (type) {
    case NSPIRE_BT_DEV_PAD: return "Controller";
    case NSPIRE_BT_DEV_HEADPHONES: return "Headphones";
    case NSPIRE_BT_DEV_OTHER: return "Other";
    default: return "Unknown";
    }
}

const char *nbt_name_for(const uint8_t *addr)
{
    struct nbt_record *r = nbt_record_find(addr);
    struct scan_entry *e = scan_find(addr);
    if (r && r->name[0])
        return r->name;
    if (e && e->d.name[0])
        return e->d.name;
    return "";
}

int nbt_type_for(const uint8_t *addr)
{
    struct nbt_record *r = nbt_record_find(addr);
    struct scan_entry *e = scan_find(addr);
    if (e && e->d.type != NSPIRE_BT_DEV_UNKNOWN)
        return e->d.type;
    if (r)
        return r->type;
    return NSPIRE_BT_DEV_UNKNOWN;
}

/* ---- paired list -------------------------------------------------------------- */

static struct nspire_bt_device paired_list[NREC];
static unsigned n_paired;

static void build_paired(void)
{
    unsigned i;
    n_paired = 0;
    for (i = 0; i < NREC && n_paired < NREC; i++) {
        struct nspire_bt_device *d;
        if (!rec[i].r.valid)
            continue;
        d = &paired_list[n_paired++];
        memset(d, 0, sizeof *d);
        memcpy(d->addr, rec[i].r.addr, 6);
        snprintf(d->name, sizeof d->name, "%s", rec[i].r.name);
        d->type = rec[i].r.type;
        d->pad_kind = rec[i].r.kind;
        d->le = rec[i].le;
        d->addr_type = rec[i].addr_type;
        d->paired = 1;
        d->last = rec[i].r.last;
        d->connected = (uint8_t) (nbt_hid_connected(d->addr) || nbt_a2dp_connected(d->addr));
        d->attempt = attempt_of(d->addr);
        d->held = (uint8_t) (held_find(d->addr) >= 0);
    }
    /* link keys without a record (paired by an older build) */
    if (stack_up) {
        btstack_link_key_iterator_t it;
        bd_addr_t a;
        link_key_t key;
        link_key_type_t kt;
        if (gap_link_key_iterator_init(&it)) {
            while (n_paired < NREC && gap_link_key_iterator_get_next(&it, a, key, &kt)) {
                if (nbt_record_find(a))
                    continue;
                memset(&paired_list[n_paired], 0, sizeof paired_list[0]);
                memcpy(paired_list[n_paired].addr, a, 6);
                paired_list[n_paired].paired = 1;
                paired_list[n_paired].attempt = attempt_of(a);
                paired_list[n_paired].held = (uint8_t) (held_find(a) >= 0);
                n_paired++;
            }
            gap_link_key_iterator_done(&it);
        }
    }
}

int nspire_bt_paired_count(void)
{
    build_paired();
    return (int) n_paired;
}

const struct nspire_bt_device *nspire_bt_paired(int i)
{
    if (i == 0 || (unsigned) i >= n_paired)
        build_paired();
    return i >= 0 && (unsigned) i < n_paired ? &paired_list[i] : NULL;
}

/* ---- connect: pads, headphones, or a probe ---------------------------------- */

static struct {
    uint8_t active, addr[6];
    uint8_t step;                           /* 1 asking for HID, 2 asking for an audio sink */
    uint8_t found;
    uint32_t at;
} probe;
static btstack_context_callback_registration_t probe_reg;

static void probe_query(void *ctx);

static void probe_result(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void) packet_type; (void) channel; (void) size;
    switch (hci_event_packet_get_type(packet)) {
    case SDP_EVENT_QUERY_ATTRIBUTE_VALUE:
        probe.found = 1;
        break;
    case SDP_EVENT_QUERY_COMPLETE:
        if (!probe.active)
            break;
        if (sdp_event_query_complete_get_status(packet) != ERROR_CODE_SUCCESS) {
            probe.active = 0;
            NBT_LOG("probe %s: SDP failed 0x%02X", bd_addr_to_str(probe.addr), sdp_event_query_complete_get_status(packet));
            nbt_post(NSPIRE_BT_EV_CONNECT_FAILED, -1, 0, NSPIRE_BT_DEV_UNKNOWN, probe.addr,
                     nbt_name_for(probe.addr), sdp_event_query_complete_get_status(packet));
            break;
        }
        if (probe.found) {
            int type = probe.step == 1 ? NSPIRE_BT_DEV_PAD : NSPIRE_BT_DEV_HEADPHONES;
            struct scan_entry *e = scan_find(probe.addr);
            probe.active = 0;
            NBT_LOG("probe %s: %s", bd_addr_to_str(probe.addr), probe.step == 1 ? "HID: pad" : "sink: headphones");
            if (e) {
                e->d.type = (uint8_t) type;
                order_dirty = 1;
            }
            if (type == NSPIRE_BT_DEV_PAD)
                nbt_hid_connect(probe.addr);
            else
                nbt_a2dp_connect(probe.addr);
            break;
        }
        if (probe.step == 1) {
            probe.step = 2;
            probe.found = 0;
            probe_reg.callback = probe_query;
            sdp_client_register_query_callback(&probe_reg);
            break;
        }
        probe.active = 0;
        NBT_LOG("probe %s: neither", bd_addr_to_str(probe.addr));
        {
            struct scan_entry *e = scan_find(probe.addr);
            if (e) {
                e->d.type = NSPIRE_BT_DEV_OTHER;
                order_dirty = 1;
            }
        }
        nbt_post(NSPIRE_BT_EV_NOT_SUPPORTED, -1, 0, NSPIRE_BT_DEV_OTHER, probe.addr, nbt_name_for(probe.addr), 0);
        break;
    default:
        break;
    }
}

static void probe_query(void *ctx)
{
    (void) ctx;
    if (!probe.active)
        return;
    sdp_client_query_uuid16(probe_result, probe.addr, probe.step == 1
                            ? BLUETOOTH_SERVICE_CLASS_HUMAN_INTERFACE_DEVICE_SERVICE
                            : BLUETOOTH_SERVICE_CLASS_AUDIO_SINK);
}

static void probe_start(const uint8_t *addr)
{
    NBT_LOG("probe %s: SDP", bd_addr_to_str(addr));
    memset(&probe, 0, sizeof probe);
    probe.active = 1;
    probe.step = 1;
    memcpy(probe.addr, addr, 6);
    probe.at = nbt_now();
    probe_reg.callback = probe_query;
    sdp_client_register_query_callback(&probe_reg);
}

/* ---- attempts: one at a time (r19-bt) -------------------------------------------
 * The owner's CX II, 2026-11-21 (gpSP calc-logs/20261121-r19-evening): the
 * last headphones' reconnect paged them for 15.4 s of every 20 (AVDTP's SDP
 * query holding BTstack's one SDP client while it pages); the controller the
 * player asked for waited behind it (hid_host's own query queued, no page at
 * all), the 8 s watchdog gave up on it while hid_host still held it (its
 * disconnect does nothing before the query), and when the controller then
 * called by itself hid_host declined its HID channel (a connection for that
 * address was still there): "link closed, reason 0x13". So:
 *   - every connect we start is an attempt in one queue (atts), one runs at a
 *     time: the player's (nspire_bt_connect, the probe it starts) and the
 *     automatic ones (the last headphones' reconnect);
 *   - a player's attempt stops an automatic one under way first (tried again
 *     later, not counted), and no automatic one starts while a player's
 *     waits or runs; an automatic one's failure is only logged;
 *   - a stop (nspire_bt_cancel, the automatic one stopped for the player's,
 *     a watchdog's give-up) lets the links go under the profiles
 *     (nbt_stop_links, stops_tick): a page cancelled (HCI Create Connection
 *     Cancel: Connection Complete 0x02 follows, L2CAP fails the channels
 *     waiting on it, the SDP query fails, hid_host and avdtp let go), a link
 *     the attempt brought up dropped (Disconnect: its half-open channels go
 *     with it), a pairing it made dropped (key and record); a device that
 *     calls by itself meanwhile is left to connect. The next attempt starts
 *     once BTstack has let go (no link, the SDP client idle, hid_host's
 *     connection gone), 10 s at most;
 *   - a device the player stopped is held: no automatic reconnect to it
 *     until the player connects it or it calls by itself. */

#define NATT 4                              /* 2 pads, headphones, one more */
struct att {
    uint8_t addr[6];
    uint8_t player;                         /* asked (nspire_bt_connect), else the reconnect's */
    uint8_t had_key;                        /* paired when asked: a stop leaves it so */
    uint8_t running;
    uint8_t tries;                          /* starts refused "not now" (another set-up under way) */
    uint32_t at;                            /* asked, then started */
    /* (r19-le) a Classic pairing that failed, tried once more: */
    uint8_t retry;                          /* its failure is not the end: start it again */
    uint8_t rekeyed;                        /* its stored key refused (key missing): dropped, paired afresh */
    uint8_t saw_pin, pin_try;               /* a legacy PIN asked; the next PIN to give (0 "0000", 1 "1234") */
    /* (2026-12-02) the Classic link's handle once up, a stored key given at its Link Key Request, and its
     * authentication done: a link the device ends between the two is a key it refused without saying so */
    uint16_t handle;
    uint8_t key_sent, key_ok;
    /* (2026-12-04) listened for once (a paired Classic pad: its own call first); a failure tried once more */
    uint8_t listened, again;
    uint8_t wedge_restarted;                /* (2026-12-05) the dongle restarted for it once already */
};
static struct att atts[NATT];               /* atts[0] is the one running, when one runs */
static unsigned n_atts;

#define NHELD 4
static uint8_t held_addr[NHELD][6];
static unsigned n_held;

#define NSTOP 2
#define STOP_MIN_MS 250                     /* (a page L2CAP is about to send is caught too) */
#define STOP_MAX_MS 10000                   /* (hid_host's query may wait behind another's) */
#define STOP_RESEND_MS 1000
#define WAIT_TURN_MS 15000                  /* a start refused "not now" (another set-up) is tried again this long */
static struct stop {
    uint8_t on, addr[6], keep_key, cancels, dropped, called;
    uint32_t at, cancel_at;
} stops[NSTOP];

/* (2026-12-04) A paired Classic pad comes back by calling us (its Home button, PS on a PlayStation pad): it does
 * not answer a page while it sleeps, and our page or search keeps its call out. On Dec 4 the owner's Switch Pro,
 * paired, was paged for 15.75 s (no answer, 0x04), forgotten, paired again; its call at 260.563 came 18 ms after
 * the page's next search started, was accepted and never completed (0x08 at 281.992), and our page for it at
 * 271.813 collided with it (BTstack's error 11): "i gotta forget and pair again". On Nov 21 its calls completed
 * in 0.18 s, each the moment our page of the headphones ended. So the player's connect to such a pad listens
 * first (listen: NSPIRE_BT_LISTEN_MS, nothing paged or searched for), and a device calling in by itself keeps
 * the searches (and our pages) off until its set-up ends (callin: up to CALLIN_MS, while its HID set-up runs
 * up to CALLIN_MAX_MS). */
#define CALLIN_MS 12000u
#define CALLIN_MAX_MS 24000u
#define LISTEN_WAITS 15                     /* its page refused "not now" after the listen: tried each second */
static struct {
    uint8_t on, called, had_call, waits, addr[6];
    uint32_t start, at;                     /* the listen's start; its call's */
} listen;
static struct {
    uint8_t on, up, addr[6];
    uint16_t handle;
    uint32_t at;
} callin;

static void reconnect_later(void);

static int att_find(const uint8_t *addr)
{
    unsigned i;
    for (i = 0; i < n_atts; i++)
        if (!memcmp(atts[i].addr, addr, 6))
            return (int) i;
    return -1;
}

static void att_remove(unsigned i)
{
    if (i >= n_atts)
        return;
    memmove(&atts[i], &atts[i + 1], (n_atts - i - 1) * sizeof atts[0]);
    n_atts--;
}

static int att_any_player(void)
{
    unsigned i;
    for (i = 0; i < n_atts; i++)
        if (atts[i].player)
            return 1;
    return 0;
}

static int held_find(const uint8_t *addr)
{
    unsigned i;
    for (i = 0; i < n_held; i++)
        if (!memcmp(held_addr[i], addr, 6))
            return (int) i;
    return -1;
}

static void hold(const uint8_t *addr)
{
    if (held_find(addr) >= 0)
        return;
    if (n_held == NHELD) {                  /* (the oldest hold goes) */
        memmove(held_addr[0], held_addr[1], (NHELD - 1) * 6);
        n_held--;
    }
    memcpy(held_addr[n_held++], addr, 6);
}

static void unhold(const uint8_t *addr, const char *why)
{
    int i = held_find(addr);
    if (i < 0)
        return;
    memmove(held_addr[i], held_addr[i + 1], (n_held - (unsigned) i - 1) * 6);
    n_held--;
    NBT_LOG("%s: held no more (%s)", bd_addr_to_str(addr), why);
}

/* an LE bond with addr (le_device_db_tlv, the same key store): its index, or -1 */
static int le_bond(const uint8_t *addr)
{
#ifdef NBT_LE_CONNECT
    int i, max = stack_up ? le_device_db_max_count() : 0;
    for (i = 0; i < max; i++) {
        int t;
        bd_addr_t la;
        sm_key_t irk;
        le_device_db_info(i, &t, la, irk);
        if (t != BD_ADDR_TYPE_UNKNOWN && memcmp(la, addr, 6) == 0)
            return i;
    }
#else
    (void) addr;
#endif
    return -1;
}

#ifdef NBT_LE_CONNECT
/* An explicit connect whose established link ended while using the previous bond.
 * The native disconnect reason distinguishes rejection of the key from link loss. */
void nbt_le_key_rejected(const uint8_t *addr)
{
    int i = att_find(addr);
    int bond;
    if (i < 0 || !atts[i].player || atts[i].rekeyed)
        return;
    bond = le_bond(addr);
    if (bond < 0)
        return;
    le_device_db_remove(bond);
    nbt_mark_dirty();
    atts[i].rekeyed = 1;
    atts[i].retry = 1;
    nbt_att_stage(addr, NBT_AS_KEY_DROPPED);
}
#endif

static int has_key(const uint8_t *addr)
{
    bd_addr_t a;
    link_key_t k;
    link_key_type_t t;
    if (!stack_up)
        return 0;
    memcpy(a, addr, 6);
    return gap_get_link_key_for_bd_addr(a, k, &t) || le_bond(addr) >= 0 ? 1 : 0;
}

static int stop_find(const uint8_t *addr)
{
    unsigned i;
    for (i = 0; i < NSTOP; i++)
        if (stops[i].on && !memcmp(stops[i].addr, addr, 6))
            return (int) i;
    return -1;
}

int nbt_stopping(const uint8_t *addr)
{
    int i = stop_find(addr);
    return i >= 0 && !stops[i].called;
}

void nbt_stop_links(const uint8_t *addr, int keep_key)
{
    int i = stop_find(addr);
    struct stop *st;
    if (i < 0) {
        unsigned k, old = 0;
        for (k = 0; k < NSTOP && stops[k].on; k++)
            if (stops[k].at < stops[old].at)
                old = k;
        if (k == NSTOP) {                   /* (both busy: the older is left to itself) */
            NBT_LOG("stop %s: left to itself", bd_addr_to_str(stops[old].addr));
            k = old;
        }
        st = &stops[k];
        memset(st, 0, sizeof *st);
        st->on = 1;
        memcpy(st->addr, addr, 6);
        st->keep_key = (uint8_t) (keep_key != 0);
    } else {
        st = &stops[i];
        st->keep_key = (uint8_t) (st->keep_key && keep_key);
    }
    st->at = nbt_now();
}

/* Each poll while a stop is on: what BTstack has of the device let go. */
static void stops_tick(uint32_t now)
{
    unsigned i;
    for (i = 0; i < NSTOP; i++) {
        struct stop *st = &stops[i];
        hci_connection_t *conn;
        bd_addr_t a;
        int linked = 0;
        if (!st->on)
            continue;
        memcpy(a, st->addr, 6);
        conn = hci_connection_for_bd_addr_and_type(a, BD_ADDR_TYPE_ACL);
#ifdef NBT_LE_CONNECT
        if (!conn && !(conn = hci_connection_for_bd_addr_and_type(a, BD_ADDR_TYPE_LE_PUBLIC)))
            conn = hci_connection_for_bd_addr_and_type(a, BD_ADDR_TYPE_LE_RANDOM);
        if (conn && conn->address_type != BD_ADDR_TYPE_ACL) {
            /* LE: we are always the one connecting (nbt_hid.c cancels a connect under way, gap_connect_cancel);
             * a link up is dropped, nothing else waited for */
            linked = conn->state != RECEIVED_DISCONNECTION_COMPLETE;
            if (conn->state == OPEN && !st->dropped) {
                gap_disconnect(conn->con_handle);
                st->dropped = 1;
                NBT_LOG("stop %s: link 0x%04X dropped", bd_addr_to_str(a), conn->con_handle);
            }
            conn = NULL;                    /* (the Classic cases below are not its) */
        } else
#endif
        if (conn) {
            switch (conn->state) {
            case SENT_CREATE_CONNECTION:    /* we page it: no more */
                linked = 1;
                if (st->cancels < 4 && (!st->cancels || now - st->cancel_at > STOP_RESEND_MS) &&
                    hci_can_send_command_packet_now()) {
                    hci_send_cmd(&hci_create_connection_cancel, a);
                    st->cancels++;
                    st->cancel_at = now;
                    NBT_LOG("stop %s: page cancelled", bd_addr_to_str(a));
                }
                break;
            case RECEIVED_CONNECTION_REQUEST:
            case ACCEPTED_CONNECTION_REQUEST:
                if (!st->called)
                    NBT_LOG("stop %s: it calls by itself: left to connect", bd_addr_to_str(a));
                st->called = 1;
                break;
            case OPEN:                      /* the link the attempt brought up */
                if (!st->called && !st->dropped) {
                    gap_disconnect(conn->con_handle);
                    st->dropped = 1;
                    NBT_LOG("stop %s: link 0x%04X dropped", bd_addr_to_str(a), conn->con_handle);
                }
                linked = !st->called;
                break;
            default:                        /* (about to page, or going) */
                linked = !st->called;
                break;
            }
        }
        if (!st->keep_key && !st->called && has_key(st->addr)) {
            int b = le_bond(st->addr);
            gap_drop_link_key_for_bd_addr(a);
#ifdef NBT_LE_CONNECT
            if (b >= 0)
                le_device_db_remove(b);
#else
            (void) b;
#endif
            record_drop(st->addr);
            NBT_LOG("stop %s: the pairing it made dropped", bd_addr_to_str(a));
        }
        if (now - st->at >= STOP_MIN_MS && !linked && !nbt_hid_letting_go(st->addr) && sdp_client_ready()) {
            NBT_LOG("stop %s: let go in %lu ms", bd_addr_to_str(a), (unsigned long) (now - st->at));
            st->on = 0;
        } else if (now - st->at > STOP_MAX_MS) {
            NBT_LOG("stop %s: not let go in %lu ms (link %d, hid %d, sdp %d): left", bd_addr_to_str(a),
                    (unsigned long) (now - st->at), conn ? (int) conn->state : -1, nbt_hid_letting_go(st->addr),
                    sdp_client_ready() ? 1 : 0);
            st->on = 0;
        }
    }
}

/* a profile works on an attempt to addr (NULL: to anything) */
static int busy_with(const uint8_t *addr)
{
    return nbt_hid_attempting(addr) || nbt_a2dp_attempting(addr) ||
           (probe.active && (!addr || !memcmp(probe.addr, addr, 6))) ||
           (listen.on && (!addr || !memcmp(listen.addr, addr, 6)));
}

static int radio_free(void)
{
    unsigned i;
    for (i = 0; i < NSTOP; i++)
        if (stops[i].on)
            return 0;
    if (callin.on)
        return 0;                           /* (a device calling in: no page of ours beside its set-up) */
    return !busy_with(NULL);
}

/* the profiles let go of an attempt, quietly (its links: nbt_stop_links) */
static void stop_profiles(const uint8_t *addr)
{
    nbt_hid_stop(addr);
    nbt_a2dp_stop(addr);
    if (listen.on && !memcmp(listen.addr, addr, 6)) {
        NBT_LOG("connect %s: no longer listened for", bd_addr_to_str(addr));
        listen.on = 0;
    }
    if (probe.active && !memcmp(probe.addr, addr, 6)) {
        NBT_LOG("probe %s: stopped", bd_addr_to_str(addr));
        probe.active = 0;
    }
}

static void att_ended(const uint8_t *addr)
{
    int i = att_find(addr);
    if (i >= 0 && atts[i].running)
        att_remove((unsigned) i);
}

/* (2026-12-04, later) Our page of a Classic pad that ended in nothing in READY_PAGE_MS: no link and no page
 * timeout either (nbt_hid's "never got ready" before its link). The owner's DualSense, twice: Dec 4 5fd1fbc
 * "paging +4.22 s", nothing for 35 s, then asked again by hand: link up 0.29 s later; 0e95c67 "paging +5.20 s,
 * failed +25.21 s (0x10)", not asked again ("dual sense dont work bt"). The player's connect is paged once more
 * by itself, as that second ask did. 1: it is (no failure to say). */
int nbt_note_page_stuck(const uint8_t *addr)
{
    int i = att_find(addr);
    if (i < 0 || !atts[i].player || atts[i].again)
        return 0;
    atts[i].again = 1;
    atts[i].running = 0;
    atts[i].tries = 0;
    atts[i].at = nbt_now();
    NBT_LOG("connect %s: its page ended in nothing (no link, no page timeout), paged once more", bd_addr_to_str(addr));
    nbt_att_stage(addr, NBT_AS_TRIED_AGAIN);
    return 1;
}

/* (2026-12-05) The player's LE connect refused (0x0C, Command Disallowed: a connect still running in the dongle)
 * after this library cancelled whatever ran there, twice: the dongle's initiator is stuck (the owner's CX II on
 * Dec 5, 3a201f3: every LE connect refused from 39.886 s on, "radio busy, try again" each time). Nothing but a
 * restart frees it: the dongle is restarted as the watchdog does it, and the connect resumes by itself once
 * Bluetooth is on again, the player never told no. Once per connect: refused again after the restart, it fails. */
static struct {
    uint8_t on;
    bd_addr_t addr;
} wedged;

int nbt_note_le_wedged(const uint8_t *addr)
{
    int i = att_find(addr);
    if (i < 0 || !atts[i].player || wedged.on || state != NSPIRE_BT_ON)
        return 0;
    if (atts[i].wedge_restarted)
        return 0;
    wedged.on = 1;
    memcpy(wedged.addr, addr, 6);
    NBT_LOG("connect %s: LE connects refused (the dongle's own stuck): dongle restarted", bd_addr_to_str(addr));
    nbt_att_stage(addr, NBT_AS_RESTARTED);
    scan_recover = 1;
    bt_port_power(0);
    return 1;
}

void nbt_note_connect_failed(const uint8_t *addr, int status)
{
    int i = att_find(addr);
    if (i >= 0 && atts[i].player && atts[i].retry) {
        /* (r19-le) its pairing failed in a way a second try fixes (its stale key dropped, the other PIN):
         * started again once its links are let go */
        atts[i].retry = 0;
        atts[i].running = 0;
        atts[i].tries = 0;
        atts[i].at = nbt_now();
        NBT_LOG("connect %s: failed 0x%02X, tried again (%s)", bd_addr_to_str(addr), (unsigned) status & 0xFF,
                atts[i].pin_try ? "PIN 1234" : "no stored key");
        nbt_att_stage(addr, NBT_AS_PAIR_AGAIN);
        return;
    }
    if (i >= 0 && atts[i].player && !atts[i].again && status == ERROR_CODE_CONNECTION_FAILED_TO_BE_ESTABLISHED) {
        /* (2026-12-04) its link did not hold through its first exchanges (the 8BitDo Ultimate 2 Wireless on Dec 4:
         * LE link up +4.55 s, 0x3E +4.62 s, never tried again): a radio's miss, which a second try gets past */
        atts[i].again = 1;
        atts[i].running = 0;
        atts[i].tries = 0;
        atts[i].at = nbt_now();
        NBT_LOG("connect %s: failed 0x3E (its link was not kept up), tried once more", bd_addr_to_str(addr));
        nbt_att_stage(addr, NBT_AS_TRIED_AGAIN);
        return;
    }
    if (i >= 0 && !atts[i].player) {        /* the reconnect's: nobody asked */
        NBT_LOG("reconnect %s failed, 0x%02X", bd_addr_to_str(addr), (unsigned) status & 0xFF);
        att_remove((unsigned) i);
        nbt_att_auto(0);
        return;
    }
    NBT_LOG("connect %s failed, 0x%02X", bd_addr_to_str(addr), (unsigned) status & 0xFF);
    nbt_post(NSPIRE_BT_EV_CONNECT_FAILED, -1, 0, nbt_type_for(addr), addr, nbt_name_for(addr), status);
}

/* (2026-12-04) The player's connect to a paired Classic pad, once: its call first (listen, above). Not when a
 * search heard it just now (discoverable: in pairing mode, and such a pad answers a page), nor when its stored
 * key is gone (paired afresh: by a page). */
static int listen_first(const uint8_t *addr, const struct scan_entry *e)
{
    struct att *t = n_atts && !memcmp(atts[0].addr, addr, 6) ? &atts[0] : NULL;
    if (!t || !t->player || t->listened || listen.on || !has_key(addr))
        return 0;
    if (e && e->seen_br && nbt_now() - e->heard_at < SCAN_KEEP_MS)
        return 0;
    t->listened = 1;
    memset(&listen, 0, sizeof listen);
    listen.on = 1;
    memcpy(listen.addr, addr, 6);
    listen.start = nbt_now();
    nbt_att_stage(addr, NBT_AS_LISTENING);
    NBT_LOG("connect %s: paired: its call waited for %u s (its Home / PS button), then paged", bd_addr_to_str(addr),
            (unsigned) (NSPIRE_BT_LISTEN_MS / 1000u));
    return 1;
}

int nspire_bt_listening(const uint8_t addr[6])
{
    return addr && listen.on && !listen.called && !memcmp(listen.addr, addr, 6);
}

/* The listen's end: its call reached the HID host (an attempt of the HID side's now), or the time is up (paged,
 * as before), or its call ended before its channels opened (the rest of the time, then paged). */
static void listen_tick(uint32_t now)
{
    int r;
    if (!listen.on)
        return;
    if (nbt_hid_attempting(listen.addr) || nbt_hid_connected(listen.addr)) {
        listen.on = 0;
        return;
    }
    if (listen.called) {
        if (callin.on && !memcmp(callin.addr, listen.addr, 6))
            return;
        listen.called = 0;
        listen.had_call = 1;
        NBT_LOG("connect %s: its call ended before its channels opened", bd_addr_to_str(listen.addr));
    }
    if (now - listen.start < NSPIRE_BT_LISTEN_MS)
        return;
    if (!listen.waits && listen.had_call)
        NBT_LOG("connect %s: its call came to nothing: paged", bd_addr_to_str(listen.addr));
    else if (!listen.waits)
        NBT_LOG("connect %s: no call in %u s: paged", bd_addr_to_str(listen.addr),
                (unsigned) (NSPIRE_BT_LISTEN_MS / 1000u));
    r = nbt_hid_connect(listen.addr);
    if (r == NSPIRE_BT_ESTATE && listen.waits < LISTEN_WAITS) {
        listen.waits++;                     /* (another set-up still under way: again in a second) */
        listen.start = now - NSPIRE_BT_LISTEN_MS + 1000u;
        return;
    }
    listen.on = 0;
    if (r == 0)
        nbt_att_stage(listen.addr, NBT_AS_PAGING);
    else if (r != NSPIRE_BT_ESTACK)         /* (ESTACK: the profile said it) */
        nbt_note_connect_failed(listen.addr, ERROR_CODE_COMMAND_DISALLOWED);
}

/* A device calling in by itself (HCI's Connection Request; BTstack accepts it): the page's search stopped (its
 * LE scan and names at once, its inquiry left to end by itself: the TP-Link's Inquiry Cancel goes unanswered),
 * none started and none of our pages until its set-up ends. */
static void call_in(const uint8_t *addr)
{
    memcpy(callin.addr, addr, 6);
    callin.on = 1;
    callin.up = 0;
    callin.handle = HCI_CON_HANDLE_INVALID;
    callin.at = nbt_now();
    NBT_LOG("%s calls in: no search or page until its set-up ends", bd_addr_to_str(addr));
    if (listen.on && !memcmp(listen.addr, addr, 6)) {
        listen.called = 1;
        listen.at = callin.at;
        nbt_att_stage(addr, NBT_AS_CALLED_IN);
    }
    if (scanning) {
        if (inquiry_pending) {
            int32_t left = (int32_t) (inquiry_end - nbt_now());
            finish_inquiry_naturally = left > 0 && left <= 12000;
        }
        NBT_LOG("scan: stopped for its call");
        scan_finish();
    }
}

static void callin_tick(uint32_t now)
{
    uint32_t dt = now - callin.at;
    if (!callin.on)
        return;
    if (nbt_hid_connected(callin.addr) || nbt_a2dp_connected(callin.addr)) {
        NBT_LOG("%s: its call set up in %lu ms", bd_addr_to_str(callin.addr), (unsigned long) dt);
        callin.on = 0;
    } else if (dt >= CALLIN_MAX_MS || (dt >= CALLIN_MS && !nbt_hid_attempting(callin.addr) &&
                                       !nbt_a2dp_attempting(callin.addr))) {
        NBT_LOG("%s: its call not set up in %lu ms: searches and pages again", bd_addr_to_str(callin.addr),
                (unsigned long) dt);
        callin.on = 0;
    }
}

/* The attempt's first step: pads by the HID host, headphones by A2DP, an LE
 * device by HID over GATT, anything else probed. */
static int att_start(const uint8_t *addr, int quiet)
{
    struct scan_entry *e = scan_find(addr);
    struct nbt_record *r = nbt_record_find(addr);
    int type, le = 0, addr_type = 0;

    if (nbt_hid_connected(addr) || nbt_a2dp_connected(addr))
        return 0;
    if (inquiry_pending || name_pending >= 0)
        return NSPIRE_BT_ESTATE;
    if (e) {
        le = e->d.le;
        addr_type = e->d.addr_type;
    } else if (r) {
        le = rec[rec_index(r)].le;
        addr_type = rec[rec_index(r)].addr_type;
    }
    type = nbt_type_for(addr);
    if (!quiet)
        NBT_LOG("connect %s: %s %s", bd_addr_to_str(addr), le ? "LE" : "Classic", nspire_bt_type_name(type));
#ifdef NBT_LE_CONNECT
    if (le) {
        int r = nbt_hid_le_connect(addr, addr_type, type != NSPIRE_BT_DEV_PAD);   /* (not one by what it says: looked at first) */
        if (!r)
            nbt_att_stage(addr, type != NSPIRE_BT_DEV_PAD ? NBT_AS_PROBE : NBT_AS_LE_CONNECTING);
        return r;
    }
#else
    (void) addr_type;
#endif
    switch (type) {
    case NSPIRE_BT_DEV_PAD: {
        int r;
        if (listen_first(addr, e))
            return 0;
        r = nbt_hid_connect(addr);
        if (!r)
            nbt_att_stage(addr, NBT_AS_PAGING);
        return r;
    }
    case NSPIRE_BT_DEV_HEADPHONES: {
        int r = nbt_a2dp_connect(addr);
        if (!r)
            nbt_att_stage(addr, NBT_AS_PAGING);
        return r;
    }
    default:
        if (probe.active)
            return NSPIRE_BT_ESTATE;
        probe_start(addr);
        nbt_att_stage(addr, NBT_AS_PROBE);
        return 0;
    }
}

/* Ends the running attempt once the profiles are done with it, and starts
 * the next one (the first asked, else the first automatic) once the radio is
 * free. sync: the address nspire_bt_connect is starting now (its refusal is
 * its return, no event); a later start's refusal is a CONNECT_FAILED. A
 * start refused "not now" (another pad's set-up, an LE connect under way)
 * waits and is tried again, WAIT_TURN_MS at most. */
static int att_pump(const uint8_t *sync)
{
    unsigned i;
    int r, k;
    struct att t;

    if (n_atts && atts[0].running && !busy_with(atts[0].addr))
        att_remove(0);                      /* (connected, failed, refused: the profiles said so) */
    if (!n_atts || atts[0].running || !radio_free())
        return 0;
    for (i = 0; i < n_atts && !atts[i].player; i++)
        ;
    if (i == n_atts) {
        /* A reconnect timer can fire while a search is already in progress. */
        if (nspire_bt_scanning())
            return 0;
        i = 0;
    }
    t = atts[i];
    memmove(&atts[1], &atts[0], i * sizeof atts[0]);
    atts[0] = t;
    atts[0].running = 1;
    nbt_att_stage(t.addr, NBT_AS_TURN);
    if (!(sync && !memcmp(sync, t.addr, 6)) && !t.tries) {
        char line[64];
        snprintf(line, sizeof line, "connect %s: its turn now", bd_addr_to_str(t.addr));
        bt_port_start_step(line);           /* (a waiting connect starting: in the trail) */
    }
    r = att_start(t.addr, t.tries != 0);
    if (r == NSPIRE_BT_ESTATE && nbt_now() - t.at < WAIT_TURN_MS) {
        atts[0].running = 0;                /* (the next poll tries again) */
        if (atts[0].tries < 255)
            atts[0].tries++;
        return 0;
    }
    atts[0].at = nbt_now();
    if (r != 0) {
        if (!(sync && !memcmp(sync, t.addr, 6)) && r != NSPIRE_BT_ESTACK)
            nbt_note_connect_failed(t.addr, ERROR_CODE_COMMAND_DISALLOWED);
        /* (ESTACK: the profile said it, nbt_note_connect_failed; asked now:
         * nspire_bt_connect returns it) */
        if ((k = att_find(t.addr)) >= 0)
            att_remove((unsigned) k);
        return r;
    }
    if (!busy_with(t.addr)) {
        /* (nothing to do: it is connected; r19-le: else nothing was started for it, and that is said) */
        if (nbt_hid_connected(t.addr) || nbt_a2dp_connected(t.addr))
            nbt_att_end(t.addr, NBT_AR_CONNECTED, 0);
        else if (atts[0].player)
            nbt_note_connect_failed(t.addr, ERROR_CODE_COMMAND_DISALLOWED);
        if ((k = att_find(t.addr)) >= 0)
            att_remove((unsigned) k);
    }
    return 0;
}

static int att_add(const uint8_t *addr, int player)
{
    struct att *t;
    if (n_atts == NATT)
        return NSPIRE_BT_ENOMEM;
    t = &atts[n_atts++];
    memset(t, 0, sizeof *t);
    memcpy(t->addr, addr, 6);
    t->player = (uint8_t) player;
    t->had_key = (uint8_t) (has_key(addr) || nbt_record_find(addr) != NULL);
    t->at = nbt_now();
    return 0;
}

/* (r19-le) A search asked for when it can't start now waits and starts by
 * itself (nspire_bt_scan_waits says for what): Bluetooth still starting, a
 * stop's links still going, the player's connect in progress (an inquiry
 * beside a page: some controllers refuse it), BTstack's last inquiry not
 * ended yet (its cancel unanswered: a hardware log's Realtek once took 3 s).
 * An automatic reconnect is no reason: it is stopped for the search (tried
 * again later). */
static uint32_t scan_wanted_at;

static const char *scan_blocked(void)
{
    unsigned i;
    if (state == NSPIRE_BT_STARTING)
        return "Bluetooth to start";
    if (state != NSPIRE_BT_ON)
        return NULL;
    for (i = 0; i < NSTOP; i++)
        if (stops[i].on)
            return "a stopped connect to let go";
    if (callin.on)
        return "a device calling in";
    for (i = 0; i < n_atts; i++)
        if (atts[i].player)
            return "the connect";
    return "";
}

static void scan_pump(void)
{
    const char *why;
    if (!scan_wanted || scanning)
        return;
    why = scan_blocked();
    if (!why) {                             /* (Bluetooth off: the search asked for is dropped) */
        scan_wanted = 0;
        return;
    }
    if (*why) {
        scan_why = why;
        return;
    }
    if (scan_now(scan_wanted) == 0) {
        if (nbt_now() - scan_wanted_at > 50)
            NBT_LOG("scan: started after waiting %lu ms", (unsigned long) (nbt_now() - scan_wanted_at));
        scan_wanted = 0;
    }
}

/* The search's inquiry joins: the last inquiry ended, no name asked, nobody calling in. Its search's time
 * starts over from here (the LE scan ran meanwhile). */
static void scan_inquiry_pump(void)
{
    if (!inq_due || scanning != 1 || state != NSPIRE_BT_ON)
        return;
    if (name_pending >= 0 && name_active && !name_cancel_sent && hci_can_send_command_packet_now()) {
        name_cancel_sent = 1;               /* (the name asked is the radio's: given up for the search) */
        if (hci_send_cmd(&hci_remote_name_request_cancel, name_addr) != ERROR_CODE_SUCCESS)
            name_cancel_sent = 0;
    }
    if (inquiry_pending || name_pending >= 0 || callin.on)
        return;
    if (inquiry_now() != 0)
        return;                             /* (BTstack's inquiry not idle yet: the next poll) */
    inq_due = 0;
    NBT_LOG("scan: its inquiry joined %lu ms after the ask (%u s from now)",
            (unsigned long) (nbt_now() - scan_asked_at), scan_secs);
    scan_timer_from_now();
}

static int scan_start_(unsigned seconds)
{
    const char *why;
    if (scanning == 1) {
        /* (one runs: that is the search, its time from now; an inquiry that already ended joins again) */
        scan_secs = seconds < 1 ? 1 : seconds > 30 ? 30 : seconds;
        inq_due = 1;                        /* (one running: another after it; ended: another now) */
        scan_asked_at = nbt_now();
        NBT_LOG("scan: asked again: %u s from now", scan_secs);
        scan_timer_from_now();
        scan_inquiry_pump();
        return 0;
    }
    if (scanning == 2) {
        /* (the last one's names: given up, they are asked in this one's) */
        btstack_run_loop_remove_timer(&scan_timer);
        scanning = 0;
        inq_due = 0;
        NBT_LOG("scan: asked again during its names: searching again");
    }
    why = scan_blocked();
    if (!why)
        return NSPIRE_BT_ESTATE;            /* (Bluetooth off) */
    /* the player's search first: an automatic reconnect under way stops (tried again later) */
    if (n_atts && atts[0].running && !atts[0].player) {
        NBT_LOG("reconnect %s: stopped for the player's search", bd_addr_to_str(atts[0].addr));
        stop_profiles(atts[0].addr);
        nbt_stop_links(atts[0].addr, 1);
        reconnect_later();
        att_remove(0);
        why = scan_blocked();
    }
    if (name_pending >= 0)
        wait_for_procedures();
    if (!scan_wanted)
        scan_wanted_at = nbt_now();
    scan_wanted = seconds ? seconds : 1;
    scan_why = why;
    if (*why) {
        NBT_LOG("scan: asked, waits for %s", why);
        return 0;
    }
    (void) scan_now(seconds);               /* (never refused now: its inquiry joins when it can) */
    scan_wanted = 0;
    return 0;
}

static int connect_(const uint8_t addr[6])
{
    unsigned j;
    int i;

    if (!addr)
        return NSPIRE_BT_EINVAL;
    {
    struct scan_entry *e = scan_find(addr);
    struct nbt_record *r = nbt_record_find(addr);
    int le = e ? e->d.le : r ? rec[rec_index(r)].le : 0;
    /* (r19-le) the attempt's record: the device as the list has it */
    nbt_att_begin(addr, le, nbt_type_for(addr), e ? scan_found(e) : r ? 3 : 0, e ? e->d.rssi : 0, nbt_name_for(addr));
    if (state != NSPIRE_BT_ON) {
        nbt_att_end(addr, NBT_AR_REFUSED, NSPIRE_BT_ESTATE);
        return NSPIRE_BT_ESTATE;
    }
    if (nbt_hid_connected(addr) || nbt_a2dp_connected(addr)) {
        nbt_att_end(addr, NBT_AR_CONNECTED, 0);
        return 0;
    }
    /* (2026-12-11) a third pad: refused here, not after its link is up (an LE pad's link, its encryption and
     * its services took 13 s on Dec 11 at 7.5 ms beside two Classic pads, whose reports stalled 300 ms or
     * more nine times meanwhile, then it was refused anyway) */
    if (nbt_type_for(addr) == NSPIRE_BT_DEV_PAD && nbt_hid_count() >= NSPIRE_BT_PADS) {
        NBT_LOG("connect %s: %d pads already: refused", bd_addr_to_str(addr), NSPIRE_BT_PADS);
        nbt_att_end(addr, NBT_AR_REFUSED, NSPIRE_BT_ENOMEM);
        return NSPIRE_BT_ENOMEM;
    }
#ifndef NBT_LE_CONNECT
    if (le) {
        NBT_LOG("connect %s: LE %s", bd_addr_to_str(addr), nspire_bt_type_name(nbt_type_for(addr)));
        NBT_LOG("connect: an LE device: this build connects none (NSPIRE_BT_LE_SCAN_ONLY or NO_LE)");
        nbt_att_end(addr, NBT_AR_REFUSED, NSPIRE_BT_ENOTSUP);
        return NSPIRE_BT_ENOTSUP;
    }
#else
    /* r19-bt: any LE device is tried, as a phone's list does: one that does not
     * say it is a controller is connected without pairing and looked at for a HID service first
     * (nbt_hid_le_connect's probe), a neighbour's TV is asked nothing and let go; only while LE works */
    if (le && le_problem[0]) {
        NBT_LOG("connect %s: LE off: %s", bd_addr_to_str(addr), le_problem);
        nbt_att_end(addr, NBT_AR_REFUSED, NSPIRE_BT_ENOTSUP);
        return NSPIRE_BT_ENOTSUP;
    }
#endif
    }
    unhold(addr, "asked");
    wait_for_procedures();
    scan_wanted = 0;
    if (scanning && inquiry_pending) {
        bt_port_info_t info;
        bt_port_info(&info);
        /* On this TP-Link adapter, Inquiry Cancel during a selected connect
         * went unanswered and the watchdog restarted the radio. Allow a
         * normal-length inquiry to expire before using the command as fallback.
         * (2026-12-05) Only with a page out: the unanswered ones all had one (DEVNOTES Nov 22 freeze3, "a
         * Realtek controller may hold the answer to Inquiry Cancel until the page ends"); with none it was
         * answered in 0.58 and 0.72 s on Dec 5 (3a201f3), and waiting for the inquiry's end cost the
         * DualSense up to 5 s a connect ("dualsense takes too long to connect"). */
        int32_t left = (int32_t)(inquiry_end - nbt_now());
        finish_inquiry_naturally = info.vid == 0x2357 && info.pid == 0x0604 && left > 0 && left <= 12000 &&
                                   nbt_classic_page_out();
        if (finish_inquiry_naturally)
            NBT_LOG("connect: waiting for the TP-Link inquiry to finish (a page is out)");
        else if (left > 0)
            NBT_LOG("connect: the search's inquiry cancelled for it");
    }
    if (scanning) {                         /* paging while inquiring (or asking names) is slow */
        scan_finish();
        nbt_att_stage(addr, NBT_AS_SCAN_STOPPED);
    }
    if ((i = att_find(addr)) >= 0) {        /* under way, or waiting: the player's now */
        if (!atts[i].player)
            NBT_LOG("connect %s: the reconnect under way is the player's now", bd_addr_to_str(addr));
        atts[i].player = 1;
        return 0;
    }
    /* the player's connect first: an automatic one under way stops (tried again later) */
    for (j = 0; j < n_atts;) {
        if (atts[j].player) {
            j++;
            continue;
        }
        if (atts[j].running) {
            NBT_LOG("reconnect %s: stopped for the player's connect", bd_addr_to_str(atts[j].addr));
            stop_profiles(atts[j].addr);
            nbt_stop_links(atts[j].addr, 1);
            reconnect_later();
        }
        att_remove(j);
    }
    if (att_add(addr, 1) != 0) {
        nbt_att_end(addr, NBT_AR_REFUSED, NSPIRE_BT_ENOMEM);
        return NSPIRE_BT_ENOMEM;
    }
    if (n_atts > 1 || !radio_free()) {
        NBT_LOG("connect %s: waits its turn", bd_addr_to_str(addr));
        nbt_att_stage(addr, NBT_AS_WAITS);
    }
    {
        int r = att_pump(addr);
        if (r)
            nbt_att_end(addr, NBT_AR_REFUSED, r);
        return r;
    }
}

static int cancel_(const uint8_t addr[6])
{
    int i, running, had_key, player;

    if (!addr)
        return NSPIRE_BT_EINVAL;
    if (state != NSPIRE_BT_ON)
        return NSPIRE_BT_ESTATE;
    i = att_find(addr);
    if (i < 0 && !busy_with(addr))
        return NSPIRE_BT_ENOTFOUND;
    running = i < 0 || atts[i].running;
    had_key = i < 0 || atts[i].had_key;
    player = i < 0 || atts[i].player;
    NBT_LOG("stop %s: asked (%s, %s)", bd_addr_to_str(addr), running ? "under way" : "waiting its turn",
            player ? "the player's" : "automatic");
    if (i >= 0)
        att_remove((unsigned) i);
    if (running) {
        stop_profiles(addr);
        nbt_stop_links(addr, had_key);
    }
    hold(addr);
    nbt_att_end(addr, NBT_AR_STOPPED, 0);
    return 0;
}

static uint8_t attempt_of(const uint8_t *addr)
{
    int i = att_find(addr);
    if (i < 0)
        return NSPIRE_BT_ATTEMPT_NONE;
    return atts[i].player ? NSPIRE_BT_ATTEMPT_ASKED : NSPIRE_BT_ATTEMPT_AUTO;
}

static void atts_clear(void)
{
    n_atts = 0;
    memset(stops, 0, sizeof stops);
    memset(&listen, 0, sizeof listen);
    memset(&callin, 0, sizeof callin);
}

/* (r19-bt) BTstack went off under the attempts (the watchdog's restart, the dongle gone): each one ends here,
 * queued or running, the player's said (CONNECT_FAILED, NSPIRE_BT_ERESTART: the page shows the device as it
 * was and says why), the automatic ones quietly; nothing of them is carried to the next power-on */
static void atts_end_all(const char *why)
{
    unsigned i;
    for (i = 0; i < n_atts; i++) {
        if (wedged.on && !memcmp(atts[i].addr, wedged.addr, 6)) {
            NBT_LOG("connect %s: held over the dongle's restart", bd_addr_to_str(atts[i].addr));
            continue;
        }
        NBT_LOG("connect %s: ended (%s)%s", bd_addr_to_str(atts[i].addr), why,
                atts[i].player ? "" : " (automatic)");
        if (atts[i].player)
            nbt_post(NSPIRE_BT_EV_CONNECT_FAILED, -1, 0, nbt_type_for(atts[i].addr), atts[i].addr,
                     nbt_name_for(atts[i].addr), NSPIRE_BT_ERESTART);
    }
    atts_clear();
}

static int disconnect_(const uint8_t addr[6])
{
    int r = NSPIRE_BT_ENOTFOUND, i;
    if (!addr)
        return NSPIRE_BT_EINVAL;
    if ((i = att_find(addr)) >= 0 || busy_with(addr)) {
        /* (an attempt under way: stopped as nspire_bt_cancel does, not held) */
        int keep = i < 0 || atts[i].had_key, running = i < 0 || atts[i].running;
        if (i >= 0)
            att_remove((unsigned) i);
        if (running) {
            stop_profiles(addr);
            nbt_stop_links(addr, keep);
        }
        r = 0;
    }
    if (nbt_hid_disconnect(addr) == 0)
        r = 0;
    if (nbt_a2dp_disconnect(addr) == 0)
        r = 0;
    return r;
}

static int forget_(const uint8_t addr[6])
{
    bd_addr_t a;
    if (!addr)
        return NSPIRE_BT_EINVAL;
    memcpy(a, addr, 6);
    disconnect_(addr);
    unhold(addr, "forgotten");
    if (stack_up) {
        gap_drop_link_key_for_bd_addr(a);
#ifdef NBT_LE_CONNECT
        {
            int i;
            int k;   /* (bounded: a store that will not delete an entry finds it again) */
            for (k = 0; k < 4 && (i = le_bond(addr)) >= 0; k++)
                le_device_db_remove(i);
        }
#endif
    }
    record_drop(addr);
    nbt_mark_dirty();
    NBT_LOG("forgot %s", bd_addr_to_str(a));
    nbt_le_rearm();                         /* (no longer waited for) */
    return 0;
}

/* ---- auto-reconnect: the last headphones, bonded BLE pads --------------------- */

static btstack_timer_source_t reconnect_timer;
static uint8_t reconnect_tries;

/* The bonded BLE pads are waited for with a whitelist connect (hci.c's
 * gap_auto_connection_*), which puts the controller's LE connect in
 * whitelist mode: gap_connect() is refused while it runs (hci.c:9474), and
 * the first pad that connects ends it for the others (hci.c:3851). So: it
 * is stopped before an explicit connect (nbt_le_direct) and armed again,
 * for the bonded pads not connected, after every LE connection event and
 * every disconnection (nbt_le_rearm). Its scan runs at 20 ms in 320 (6%:
 * hci.c's default is 30 in 60 for as long as a pad stays off, air time
 * A2DP needs); an explicit connect scans at 30 in 60. */
#ifdef NBT_LE_CONNECT
static uint8_t le_armed, le_direct, le_set[NREC];
static uint32_t le_direct_at;

/* Set the initial connection parameters before LE Create Connection. Some Xbox
 * firmware waits for its preferred 7.5 ms interval and 3 s supervision timeout
 * during bonding without requesting the update itself (xpadneo issue 449).
 * A whitelist of mixed devices shares a range until the peer requests its own. */
static int xbox_wireless(const char *name)
{
    return strcmp(name, "Xbox Wireless Controller") == 0;
}

static void le_scan_params(int fast, int xbox)
{
    gap_set_connection_parameters(fast ? 0x0060 : 0x0200, fast ? 0x0030 : 0x0020,
                                  0x0006, xbox ? 0x0006 : 0x000C, 0, xbox ? 300 : 0x0048, 0, 0);
}

void nbt_le_rearm(void)
{
    uint8_t want[NREC];
    unsigned i, n = 0, xbox = 0;
    int full;
    if (state != NSPIRE_BT_ON || le_direct)
        return;
    /* (2026-12-11) both pad slots taken: no bonded pad waited for (the scan's air time is the live pads'; one
     * that came would only be refused); armed again when a pad leaves */
    full = nbt_hid_count() >= NSPIRE_BT_PADS;
    /* (r19-bt: not a pad the player stopped, none while a player's connect waits or runs, none when LE does
     * not work on this dongle) */
    for (i = 0; i < NREC; i++) {
        want[i] = (uint8_t) (rec[i].r.valid && rec[i].le && rec[i].r.type == NSPIRE_BT_DEV_PAD &&
                             !nbt_hid_busy(rec[i].r.addr) && held_find(rec[i].r.addr) < 0 &&
                             !att_any_player() && !le_problem[0] && !full);
        n += want[i];
        if (want[i] && xbox_wireless(rec[i].r.name))
            xbox++;
    }
    if (le_armed == (n != 0) && !memcmp(want, le_set, sizeof want))
        return;                             /* as it is */
    gap_auto_connection_stop_all();
    memcpy(le_set, want, sizeof want);
    if (!n) {
        if (le_armed)
            NBT_LOG(full ? "LE: none waited for: both pad slots taken" :
                    att_any_player() ? "LE: none waited for while a connect runs" : "LE: no bonded pad to wait for");
        le_armed = 0;
        return;
    }
    le_scan_params(0, xbox == n);
    for (i = 0; i < NREC; i++)
        if (want[i] && gap_auto_connection_start((bd_addr_type_t) rec[i].addr_type, rec[i].r.addr) != 0)
            NBT_LOG("LE: auto-connect refused");
    le_armed = 1;
    NBT_LOG("LE: waiting for %u bonded pad(s)", n);
}

void nbt_le_auto_failed(const uint8_t *addr, int at_once)
{
    struct nbt_record *r = nbt_record_find(addr);
    struct rec_mem *m = r ? &rec[rec_index(r)] : NULL;
    if (!m)
        return;
    if (m->le_auto_fails < 255)
        m->le_auto_fails++;
    if (!at_once && m->le_auto_fails < LE_AUTO_TRIES)
        return;
    NBT_LOG("LE %s: not waited for until asked (%u back by itself, not secured)", bd_addr_to_str(addr),
            m->le_auto_fails);
    m->le_auto_fails = 0;
    hold(addr);
    nbt_le_rearm();
}

void nbt_le_auto_ok(const uint8_t *addr)
{
    struct nbt_record *r = nbt_record_find(addr);
    if (r)
        rec[rec_index(r)].le_auto_fails = 0;
}

void nbt_le_direct(const uint8_t *addr)
{
    if (addr) {
        if (le_armed)
            gap_auto_connection_stop_all();
        le_armed = 0;
        memset(le_set, 0, sizeof le_set);
        le_direct = 1;
        le_direct_at = nbt_now();
        le_scan_params(1, xbox_wireless(nbt_name_for(addr)));
    } else {
        le_direct = 0;
        nbt_le_rearm();
    }
}

static void le_off(void)
{
    le_armed = le_direct = 0;
    memset(le_set, 0, sizeof le_set);
}
#else
void nbt_le_rearm(void) {}
void nbt_le_direct(const uint8_t *addr) { (void) addr; }
void nbt_le_auto_failed(const uint8_t *addr, int at_once) { (void) addr; (void) at_once; }
void nbt_le_auto_ok(const uint8_t *addr) { (void) addr; }
#define le_off() ((void) 0)
#endif

static void reconnect(btstack_timer_source_t *ts)
{
    unsigned i;
    int waits = 0;
    (void) ts;
    if (state != NSPIRE_BT_ON)
        return;
    for (i = 0; i < NREC; i++) {
        if (!rec[i].r.valid || !rec[i].r.last || rec[i].r.type != NSPIRE_BT_DEV_HEADPHONES)
            continue;
        if (nbt_a2dp_connected(rec[i].r.addr) || att_find(rec[i].r.addr) >= 0)
            continue;
        if (held_find(rec[i].r.addr) >= 0) {
            NBT_LOG("reconnect %s: held (the player stopped it)", bd_addr_to_str(rec[i].r.addr));
            continue;
        }
        if (att_any_player()) {
            waits = 1;                      /* (the player's connect first) */
            NBT_LOG("reconnect %s: after the player's connect", bd_addr_to_str(rec[i].r.addr));
            continue;
        }
        if (!nbt_a2dp_busy() && att_add(rec[i].r.addr, 0) == 0)
            NBT_LOG(nspire_bt_scanning() ? "reconnect %s: after the player's search" : "reconnect %s",
                    bd_addr_to_str(rec[i].r.addr));
    }
    att_pump(NULL);
    /* again after 20 s, three times: earbuds turned on later usually page
     * us themselves. A try the player's connect held back is not counted:
     * again 5 s later. */
    if (waits) {
        btstack_run_loop_set_timer(&reconnect_timer, 5000);
        btstack_run_loop_add_timer(&reconnect_timer);
    } else if (++reconnect_tries < 4) {
        btstack_run_loop_set_timer(&reconnect_timer, 20000);
        btstack_run_loop_add_timer(&reconnect_timer);
    }
}

/* An automatic try stopped for the player's connect: not counted, the timer
 * kept (or set again, if that was the last try). */
static void reconnect_later(void)
{
    if (reconnect_tries)
        reconnect_tries--;
    btstack_run_loop_remove_timer(&reconnect_timer);
    btstack_run_loop_set_timer_handler(&reconnect_timer, reconnect);
    btstack_run_loop_set_timer(&reconnect_timer, 20000);
    btstack_run_loop_add_timer(&reconnect_timer);
}

#ifndef NBT_FIRST_RECONNECT_MS
#define NBT_FIRST_RECONNECT_MS 2000
#endif
static void on_working(void)
{
    bt_port_start_step("the library's start: page scan on, LE, the reconnect in 2 s");
    powered = 1;
    forget_procedures();
    state = NSPIRE_BT_ON;
    gap_connectable_control(1);             /* paired pads connect by themselves */
    NBT_LOG("Bluetooth on: %d paired", nspire_bt_paired_count());
    le_problem[0] = 0;
#ifdef NBT_LE_CONNECT
    if (!hci_le_supported()) {
        snprintf(le_problem, sizeof le_problem, "the dongle has no Bluetooth LE");
        NBT_LOG("LE: %s: Classic only", le_problem);
    }
#endif
    le_off();
    nbt_le_rearm();
    reconnect_tries = 0;
    btstack_run_loop_set_timer_handler(&reconnect_timer, reconnect);
    /* (r19-bt) the first page 2 s after WORKING, not 0.5 s: in a hardware log a bus-powered hub fell off the
     * port 0.3 s into the reconnect's page that followed a bring-up by 0.5 s, and a later run stopped 0.02 s
     * into the same page; the dongle's own start (its configuration, the firmware) is given time first */
    btstack_run_loop_set_timer(&reconnect_timer, NBT_FIRST_RECONNECT_MS);
    btstack_run_loop_add_timer(&reconnect_timer);
    nbt_post(NSPIRE_BT_EV_ON, -1, 0, 0, NULL, NULL, 0);
    if (wedged.on) {
        /* (the player's LE connect the dongle was restarted for: asked again, as the player would) */
        int r, k;
        wedged.on = 0;
        r = connect_(wedged.addr);
        k = att_find(wedged.addr);
        if (k >= 0)
            atts[k].wedge_restarted = 1;
        NBT_LOG("connect %s: resumed after the dongle's restart (%d)", bd_addr_to_str(wedged.addr), r);
        if (r != 0)
            nbt_post(NSPIRE_BT_EV_CONNECT_FAILED, -1, 0, nbt_type_for(wedged.addr), wedged.addr,
                     nbt_name_for(wedged.addr), NSPIRE_BT_ERESTART);
    }
}

/* ---- the ATT server we answer with (r19-bt) -----------------------------------------
 * A BLE pad may ask the central's GATT server things (its name, its database
 * hash) and drop a link whose questions go unanswered (BTstack's
 * hog_host_demo runs a server for that reason; so did this library, with
 * BTstack's att_server and att_db: 14 KB of code for a GAP name). Every
 * request is answered here with an error (no attribute: what an empty
 * server says), the MTU exchange with our MTU (and gatt_client told the
 * result); commands and confirmations get none, as ATT has it. Logged: the
 * first refusals of a run. -DNBT_ATT_SERVER: BTstack's server instead. */
#if defined(NBT_LE_CONNECT) && !defined(NBT_ATT_SERVER)
#define NATTP 4
static struct { hci_con_handle_t h; uint8_t len, pdu[5]; } att_pend[NATTP];
static unsigned att_answered;

static void att_min_send(hci_con_handle_t h, const uint8_t *pdu, uint8_t len)
{
    unsigned i, free_at = NATTP;
    if (att_dispatch_server_can_send_now(h) &&
        l2cap_send_connectionless(h, L2CAP_CID_ATTRIBUTE_PROTOCOL, (uint8_t *) pdu, len) == ERROR_CODE_SUCCESS)
        return;
    for (i = 0; i < NATTP; i++) {           /* (ATT: one request out at a time per link) */
        if (att_pend[i].len && att_pend[i].h == h)
            free_at = i;
        else if (!att_pend[i].len && free_at == NATTP)
            free_at = i;
    }
    if (free_at == NATTP)
        return;
    att_pend[free_at].h = h;
    att_pend[free_at].len = len;
    memcpy(att_pend[free_at].pdu, pdu, len);
    att_dispatch_server_request_can_send_now_event(h);
}

static void att_min_gone(hci_con_handle_t h)
{
    unsigned i;
    for (i = 0; i < NATTP; i++)
        if (att_pend[i].h == h)
            att_pend[i].len = 0;
}

static void att_min_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    hci_con_handle_t h = (hci_con_handle_t) channel;
    uint8_t r[5], op;
    unsigned i;

    if (packet_type == HCI_EVENT_PACKET) {
        if (hci_event_packet_get_type(packet) != L2CAP_EVENT_CAN_SEND_NOW)
            return;
        for (i = 0; i < NATTP; i++)
            if (att_pend[i].len && att_dispatch_server_can_send_now(att_pend[i].h) &&
                l2cap_send_connectionless(att_pend[i].h, L2CAP_CID_ATTRIBUTE_PROTOCOL, att_pend[i].pdu,
                                          att_pend[i].len) == ERROR_CODE_SUCCESS)
                att_pend[i].len = 0;
        for (i = 0; i < NATTP; i++)
            if (att_pend[i].len)
                att_dispatch_server_request_can_send_now_event(att_pend[i].h);
        return;
    }
    if (packet_type != ATT_DATA_PACKET || size < 1)
        return;
    op = packet[0];
    if (op == ATT_EXCHANGE_MTU_REQUEST && size >= 3) {
        uint16_t theirs = little_endian_read_16(packet, 1), ours = l2cap_max_le_mtu(), mtu;
        mtu = theirs < ours ? theirs : ours;
        if (mtu < ATT_DEFAULT_MTU)
            mtu = ATT_DEFAULT_MTU;
        r[0] = ATT_EXCHANGE_MTU_RESPONSE;
        little_endian_store_16(r, 1, ours);
        att_min_send(h, r, 3);
        att_dispatch_server_mtu_exchanged(h, mtu);
        return;
    }
    if ((op & 0x40) || op == ATT_HANDLE_VALUE_CONFIRMATION || (op & 1))
        return;                             /* (commands, a confirmation, a response sent to the wrong side) */
    r[0] = ATT_ERROR_RESPONSE;
    r[1] = op;
    little_endian_store_16(r, 2, size >= 3 ? little_endian_read_16(packet, 1) : 0);
    switch (op) {
    case ATT_FIND_INFORMATION_REQUEST:
    case ATT_FIND_BY_TYPE_VALUE_REQUEST:
    case ATT_READ_BY_TYPE_REQUEST:
    case ATT_READ_BY_GROUP_TYPE_REQUEST:
        r[4] = ATT_ERROR_ATTRIBUTE_NOT_FOUND;
        break;
    case ATT_READ_REQUEST:
    case ATT_READ_BLOB_REQUEST:
    case ATT_WRITE_REQUEST:
    case ATT_PREPARE_WRITE_REQUEST:
        r[4] = ATT_ERROR_INVALID_HANDLE;
        break;
    default:
        r[4] = ATT_ERROR_REQUEST_NOT_SUPPORTED;
        break;
    }
    if (att_answered++ < 8)
        NBT_LOG("ATT 0x%04X: req 0x%02X -> err 0x%02X", h, op, r[4]);
    att_min_send(h, r, 5);
}
#else
#define att_min_gone(h) ((void) 0)
#endif

/* ---- HCI / SM events ------------------------------------------------------------ */

/* (r19-le) the player's Classic pairing or authentication failed: a stored key the device refused (PIN or
 * Key Missing: it was paired elsewhere since, or reset) is dropped (BTstack keeps it) and the connect is tried
 * once more, which pairs afresh; a legacy PIN refused: "1234" on the next try */
static void classic_auth_failed(const uint8_t *addr, int st)
{
    int k = att_find(addr);
    if (k < 0 || !atts[k].player)
        return;
    if (st == ERROR_CODE_PIN_OR_KEY_MISSING && !atts[k].rekeyed) {
        bd_addr_t a;
        memcpy(a, addr, 6);
        gap_drop_link_key_for_bd_addr(a);
        atts[k].rekeyed = 1;
        atts[k].retry = 1;
        nbt_att_stage(addr, NBT_AS_KEY_DROPPED);
        NBT_LOG("pairing %s: its stored key refused: dropped, paired afresh next", bd_addr_to_str(addr));
    } else if (atts[k].saw_pin && !atts[k].pin_try) {
        atts[k].pin_try = 1;
        atts[k].retry = 1;
        NBT_LOG("pairing %s: PIN 0000 refused: 1234 next", bd_addr_to_str(addr));
    }
}

static int att_by_handle(uint16_t handle)
{
    unsigned i;
    for (i = 0; i < n_atts; i++)
        if (atts[i].handle == handle && handle != 0 && handle != HCI_CON_HANDLE_INVALID)
            return (int) i;
    return -1;
}

/* (2026-12-02) The player's Classic attempt whose link the device ended after we gave it our stored key and
 * before its authentication was done (reasons 05 authentication failure, 06 key missing, 13 remote user): taken
 * as a key it refused without the PIN-or-key-missing answer. The Switch Pro keeps one host, and the owner pairs
 * it with both calculators (the CX paired it afresh on Nov 21, 557.954). On the CX II that evening it called in
 * after our attempt had been given up, took our stored key and ended the link 0.18 s later with 0x13, no failure
 * event (340.091 -> 340.275): not proof of a stale key (nothing of ours was waiting for it), but such a key was
 * never dropped, and a stale one fails every try alike. Dropped now and paired afresh once, as for a key it says
 * is missing (classic_auth_failed); a wrong guess costs one fresh pairing. Before the HID side hears of the
 * close, so that its failure finds the retry. */
static void classic_key_silent(uint16_t handle, uint8_t reason)
{
    int k = att_by_handle(handle);
    if (k < 0)
        return;
    atts[k].handle = 0;
    if (!atts[k].player || !atts[k].key_sent || atts[k].key_ok || atts[k].rekeyed)
        return;
    if (reason != ERROR_CODE_AUTHENTICATION_FAILURE && reason != ERROR_CODE_PIN_OR_KEY_MISSING &&
        reason != ERROR_CODE_REMOTE_USER_TERMINATED_CONNECTION)
        return;
    NBT_LOG("pairing %s: ended 0x%02X before our key's auth: refused", bd_addr_to_str(atts[k].addr),
            (unsigned) reason);
    classic_auth_failed(atts[k].addr, ERROR_CODE_PIN_OR_KEY_MISSING);
}

static void hci_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    bd_addr_t addr;
    (void) channel;
    if (packet_type != HCI_EVENT_PACKET)
        return;
    switch (hci_event_packet_get_type(packet)) {
    case BTSTACK_EVENT_STATE:
        switch (btstack_event_state_get_state(packet)) {
        case HCI_STATE_INITIALIZING:
            nbt_gap_reset_discovery();
            forget_procedures();
            break;
        case HCI_STATE_WORKING:
            /* (the port may bring BTstack up in the poll that also saw the
             * dongle come: NO_DONGLE, or FAILED before a replug) */
            if (state == NSPIRE_BT_STARTING || state == NSPIRE_BT_NO_DONGLE || state == NSPIRE_BT_FAILED)
                on_working();
            break;
        case HCI_STATE_OFF:
            /* The port powers BTstack off when the dongle leaves (and on
             * again when one comes), and power-cycles a start-up that hangs:
             * Bluetooth is still wanted, so this waits (STARTING) for the
             * port to bring it up again; only the port says it gave up
             * (nspire_bt_poll: FAILED). */
            if (state == NSPIRE_BT_ON) {
                state = NSPIRE_BT_STARTING; /* it went away (unplugged) */
                powered = 0;
                le_off();
                NBT_LOG("Bluetooth went off");
                if (scanning)
                    scan_finish();
                probe.active = 0;
                atts_end_all("BTstack went off");
                btstack_run_loop_remove_timer(&reconnect_timer);
                nbt_hid_reset();
                nbt_a2dp_reset();
                nbt_post(NSPIRE_BT_EV_FAILED, -1, 0, 0, NULL, NULL,
                         bt_port_state() == BT_PORT_NO_DONGLE ? NSPIRE_BT_ENODONGLE : 0);
            }
            if (scan_recover) {
                scan_recover = 0;
                if (state == NSPIRE_BT_STARTING)
                    bt_port_power(1);
            }
            break;
        default:
            break;
        }
        break;
    case GAP_EVENT_INQUIRY_RESULT:
        if (scanning == 1)
            scan_classic(packet);
        break;
    case GAP_EVENT_INQUIRY_COMPLETE:
        inquiry_pending = inquiry_active = 0;
        if (name_pending < 0)
            release_deadline = 0;           /* (the radio given back) */
        if (scanning == 1 && inq_due) {
            scan_inquiry_pump();            /* (the last search's inquiry ended: this search's joins) */
            break;
        }
        if (scanning && name_pending < 0) {
            /* the inquiry ended before the LE scan's time: names now, the
             * LE scan runs on until the timer */
            scanning = 2;
            next_name();
        }
        break;
    case HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE:
        hci_event_remote_name_request_complete_get_bd_addr(packet, addr);
        {
            struct scan_entry *e = scan_find(addr);
            uint8_t st = hci_event_remote_name_request_complete_get_status(packet);
            char name[32];
            snprintf(name, sizeof name, "%s", st ? "" :
                     (const char *) hci_event_remote_name_request_complete_get_remote_name(packet));
            if (e) {
                if (!st) {
                    snprintf(e->d.name, sizeof e->d.name, "%s", name);
                    if (e->d.type == NSPIRE_BT_DEV_UNKNOWN || e->d.type == NSPIRE_BT_DEV_OTHER) {
                        int t = nbt_cod_type(e->d.cod, e->d.name);
                        if (t != NSPIRE_BT_DEV_UNKNOWN)
                            e->d.type = (uint8_t) t;
                    }
                    order_dirty = 1;
                    scan_log(e);
                    dedup(e);
                } else {
                    NBT_LOG("name %s: failed 0x%02X", bd_addr_to_str(addr), st);
                }
                e->name_state = 2;
            } else if (!st) {
                NBT_LOG("name %s: \"%s\"", bd_addr_to_str(addr), name);
            }
            nbt_hid_pad_name_known(addr, name);     /* (a pad that connected without a scan too) */
        }
        if (name_pending >= 0 && !memcmp(name_addr, addr, 6)) {
            if (name_pending < NSCAN && name_cancel_sent && hci_event_remote_name_request_complete_get_status(packet))
                scan[name_pending].name_state = 0;
            name_pending = -1;
            name_active = name_cancel_sent = 0;
            if (scanning == 2)
                next_name();
            else if (scanning == 1 && inq_due)
                scan_inquiry_pump();
        }
        break;
#ifdef ENABLE_BLE
    case GAP_EVENT_ADVERTISING_REPORT:
        if (scanning)
            scan_le(packet);
        break;
#endif
#ifdef NBT_LE_CONNECT
    case HCI_EVENT_META_GAP:
        if (hci_event_gap_meta_get_subevent_code(packet) == GAP_SUBEVENT_LE_CONNECTION_COMPLETE) {
            gap_subevent_le_connection_complete_get_peer_address(packet, addr);
            if (!gap_subevent_le_connection_complete_get_status(packet)) {
                uint16_t iv = gap_subevent_le_connection_complete_get_conn_interval(packet);
                NBT_LOG("LE 0x%04X: every %u.%02u ms, %u skipped at most, timeout %u ms",
                        gap_subevent_le_connection_complete_get_connection_handle(packet),
                        (unsigned) (iv * 125u / 100u), (unsigned) (iv * 125u % 100u),
                        gap_subevent_le_connection_complete_get_conn_latency(packet),
                        (unsigned) (gap_subevent_le_connection_complete_get_supervision_timeout(packet) * 10u));
            }
            if (!gap_subevent_le_connection_complete_get_status(packet))
                nbt_att_stage(addr, NBT_AS_LINK_UP);
            nbt_hid_le_connected(addr, gap_subevent_le_connection_complete_get_peer_address_type(packet),
                                 gap_subevent_le_connection_complete_get_connection_handle(packet),
                                 gap_subevent_le_connection_complete_get_status(packet));
            /* hci.c's LE connect is idle again (success, or cancelled):
             * wait for the bonded pads not connected */
            le_armed = le_direct = 0;
            nbt_le_rearm();
        }
        break;
#endif
#ifdef NBT_LE_CONNECT
    case HCI_EVENT_LE_META:
        /* (2026-12-04, later) an LE link's timing, each time it is set: the owner, "8bitdo got way too much
         * latency" (its Ultimate 2 Wireless asks for 15 ms with 59 events skipped; nbt_hid's go_live asks for
         * 7.5 ms once it is a pad) */
        if (hci_event_le_meta_get_subevent_code(packet) == HCI_SUBEVENT_LE_CONNECTION_UPDATE_COMPLETE) {
            uint16_t iv = hci_subevent_le_connection_update_complete_get_conn_interval(packet);
            if (hci_subevent_le_connection_update_complete_get_status(packet))
                NBT_LOG("LE 0x%04X: timing not changed 0x%02X",
                        hci_subevent_le_connection_update_complete_get_connection_handle(packet),
                        hci_subevent_le_connection_update_complete_get_status(packet));
            else
                NBT_LOG("LE 0x%04X: every %u.%02u ms, %u skipped at most, timeout %u ms",
                        hci_subevent_le_connection_update_complete_get_connection_handle(packet),
                        (unsigned) (iv * 125u / 100u), (unsigned) (iv * 125u % 100u),
                        hci_subevent_le_connection_update_complete_get_conn_latency(packet),
                        (unsigned) (hci_subevent_le_connection_update_complete_get_supervision_timeout(packet) * 10u));
        }
        break;
#endif
#ifdef NBT_LE_CONNECT
    case HCI_EVENT_COMMAND_COMPLETE:
        /* (2026-12-05) an LE Create Connection Cancel refused (its connect ended meanwhile): hci.c would wait in
         * LE_CONNECTING_CANCEL for an event that does not come (port/nbt_hci_stack.c) */
        if (hci_event_command_complete_get_command_opcode(packet) == HCI_OPCODE_HCI_LE_CREATE_CONNECTION_CANCEL &&
            size >= 6 && packet[5]) {
            NBT_LOG("LE: nothing to cancel (0x%02X)", packet[5]);
            nbt_le_cancel_answered(packet[5]);
        }
        break;
#endif
    case HCI_EVENT_QOS_SETUP_COMPLETE:
        /* (2026-12-11) status 2, handle 3, flags 5, service 6, token rate 7, peak 11, latency 15, delay var. 19 */
        if (size >= 23)
            nbt_hid_qos_answer(little_endian_read_16(packet, 3), packet[2], packet[6],
                               little_endian_read_32(packet, 15));
        break;
    case HCI_EVENT_MODE_CHANGE:
        /* (2026-12-11) status 2, handle 3, mode 5 (0 active, 2 sniff), interval 6 (slots): a pad's sniff is its
         * reports' pace */
        if (size >= 8) {
            unsigned slots = little_endian_read_16(packet, 6);
            NBT_LOG("link 0x%04X: %s%s, interval %u.%02u ms", little_endian_read_16(packet, 3),
                    packet[5] == 0 ? "active" : packet[5] == 2 ? "sniff" : packet[5] == 1 ? "hold" : "park",
                    packet[2] ? " (refused)" : "", slots * 625u / 1000u, (slots * 625u % 1000u) / 10u);
            nbt_hid_mode_change(little_endian_read_16(packet, 3), packet[2], packet[5], (uint16_t) slots);
        }
        break;
    case HCI_EVENT_COMMAND_STATUS:
        if (hci_event_command_status_get_command_opcode(packet) == HCI_OPCODE_HCI_QOS_SETUP &&
            hci_event_command_status_get_status(packet) != ERROR_CODE_SUCCESS)
            nbt_hid_qos_answer(0xFFFF, hci_event_command_status_get_status(packet), 0, 0);
        if (hci_event_command_status_get_command_opcode(packet) == HCI_OPCODE_HCI_EXIT_SNIFF_MODE &&
            hci_event_command_status_get_status(packet) != ERROR_CODE_SUCCESS)
            nbt_hid_mode_change(0xFFFF, hci_event_command_status_get_status(packet), 0xFF, 0);
        if (hci_event_command_status_get_command_opcode(packet) == HCI_OPCODE_HCI_INQUIRY && inquiry_pending) {
            inquiry_active = hci_event_command_status_get_status(packet) == ERROR_CODE_SUCCESS;
            inquiry_pending = inquiry_active;
        }
        if (hci_event_command_status_get_command_opcode(packet) == HCI_OPCODE_HCI_REMOTE_NAME_REQUEST && name_pending >= 0)
            name_active = hci_event_command_status_get_status(packet) == ERROR_CODE_SUCCESS;
#ifdef NBT_LE_CONNECT
        /* A busy controller can accept a subsequent command. Only an unknown opcode rules
         * out this initiating procedure for the rest of the session. */
        if (hci_event_command_status_get_command_opcode(packet) == HCI_OPCODE_HCI_LE_CREATE_CONNECTION &&
            hci_event_command_status_get_status(packet) != ERROR_CODE_SUCCESS) {
            uint8_t status = hci_event_command_status_get_status(packet);
            NBT_LOG("LE: connect refused by the dongle 0x%02X", status);
            if (status == ERROR_CODE_UNKNOWN_HCI_COMMAND && !le_problem[0]) {
                snprintf(le_problem, sizeof le_problem, "the dongle lacks LE Create Connection");
                NBT_LOG("LE: %s: Classic only", le_problem);
                nbt_le_rearm();
            }
            nbt_hid_le_refused(status);
        }
#endif
        break;
    case HCI_EVENT_AUTHENTICATION_COMPLETE_EVENT:
        /* (r19-le) a stored key's authentication has no pairing event of BTstack's (it reports only pairings it
         * ran): a refused key is seen here */
        if (size >= 5 && packet[2]) {
            hci_connection_t *conn = hci_connection_for_handle(little_endian_read_16(packet, 3));
            if (conn)
                classic_auth_failed(conn->address, packet[2]);
        } else if (size >= 5) {
            int k = att_by_handle(little_endian_read_16(packet, 3));
            if (k >= 0)
                atts[k].key_ok = 1;
        }
        break;
    case HCI_EVENT_LINK_KEY_REQUEST:
        /* (2026-12-02) BTstack answers it (with the stored key, or none): noted when a key goes */
        hci_event_link_key_request_get_bd_addr(packet, addr);
        {
            int k = att_find(addr);
            if (k >= 0 && has_key(addr))
                atts[k].key_sent = 1;
        }
        break;
    case HCI_EVENT_CONNECTION_REQUEST:      /* a device calls by itself: held no more */
        hci_event_connection_request_get_bd_addr(packet, addr);
        unhold(addr, "it called");
        call_in(addr);
        break;
    case HCI_EVENT_CONNECTION_COMPLETE:
        hci_event_connection_complete_get_bd_addr(packet, addr);
        if (callin.on && !callin.up && !memcmp(callin.addr, addr, 6)) {
            if (hci_event_connection_complete_get_status(packet)) {
                NBT_LOG("%s: its call failed 0x%02X", bd_addr_to_str(addr),
                        hci_event_connection_complete_get_status(packet));
                callin.on = 0;
            } else {
                callin.up = 1;
                callin.handle = hci_event_connection_complete_get_connection_handle(packet);
            }
        }
        if (!hci_event_connection_complete_get_status(packet)) {
            int k = att_find(addr);
            nbt_att_stage(addr, NBT_AS_LINK_UP);
            if (k >= 0) {
                atts[k].handle = hci_event_connection_complete_get_connection_handle(packet);
                atts[k].key_sent = atts[k].key_ok = 0;
            }
            nbt_hid_link_up(addr);
        }
        NBT_LOG("ACL %s: status 0x%02X, 0x%04X", bd_addr_to_str(addr), hci_event_connection_complete_get_status(packet),
                hci_event_connection_complete_get_connection_handle(packet));
        break;
    case HCI_EVENT_DISCONNECTION_COMPLETE:
        NBT_LOG("link 0x%04X closed, reason 0x%02X", hci_event_disconnection_complete_get_connection_handle(packet),
                hci_event_disconnection_complete_get_reason(packet));
        if (callin.on && callin.up && callin.handle == hci_event_disconnection_complete_get_connection_handle(packet))
            callin.on = 0;                  /* (its call ended: the next tick of the listen says so) */
        classic_key_silent(hci_event_disconnection_complete_get_connection_handle(packet),
                           hci_event_disconnection_complete_get_reason(packet));
        att_min_gone(hci_event_disconnection_complete_get_connection_handle(packet));
        nbt_hid_acl_closed(hci_event_disconnection_complete_get_connection_handle(packet),
                           hci_event_disconnection_complete_get_reason(packet));
        nbt_le_rearm();
        break;
    case HCI_EVENT_PIN_CODE_REQUEST:
        /* Legacy pairing: pads without SSP take "0000" (the usual fixed
         * PIN of HID devices that have no keypad) */
        hci_event_pin_code_request_get_bd_addr(packet, addr);
        nbt_att_stage(addr, NBT_AS_PAIRING_PIN);
        {
            /* (r19-le) "0000", then on the player's second try "1234" (the other usual fixed PIN) */
            int k = att_find(addr), second = k >= 0 && atts[k].pin_try;
            if (k >= 0)
                atts[k].saw_pin = 1;
            gap_pin_code_response(addr, second ? "1234" : "0000");
            NBT_LOG("pairing %s: legacy PIN %s", bd_addr_to_str(addr), second ? "1234" : "0000");
        }
        n_pin++;
        break;
    case HCI_EVENT_USER_CONFIRMATION_REQUEST:
        /* SSP just works: hci.c confirms it (gap_ssp_set_auto_accept) */
        hci_event_user_confirmation_request_get_bd_addr(packet, addr);
        nbt_att_stage(addr, NBT_AS_PAIRING_SSP);
        NBT_LOG("pairing %s: SSP just works", bd_addr_to_str(addr));
        n_ssp++;
        break;
    case HCI_EVENT_LINK_KEY_NOTIFICATION:      /* (no getters: addr at 2, key, its type at 24) */
        if (size >= 25) {
            reverse_bd_addr(packet + 2, addr);
            NBT_LOG("link key %s, type %u", bd_addr_to_str(addr), packet[24]);
        }
        break;
    case GAP_EVENT_PAIRING_COMPLETE:
        gap_event_pairing_complete_get_bd_addr(packet, addr);
        if (gap_event_pairing_complete_get_status(packet) == ERROR_CODE_SUCCESS &&
            nbt_stopping(addr) && !stops[stop_find(addr)].keep_key) {
            NBT_LOG("paired %s after its stop: not kept", bd_addr_to_str(addr));   /* (stops_tick drops it) */
        } else if (gap_event_pairing_complete_get_status(packet) == ERROR_CODE_SUCCESS) {
            int type = nbt_type_for(addr);
            n_pair_ok++;
            NBT_LOG("paired %s", bd_addr_to_str(addr));
            nbt_record_add(addr, type, nbt_name_for(addr));
            nbt_post(NSPIRE_BT_EV_PAIRED, -1, 0, type, addr, nbt_name_for(addr), 0);
        } else {
            n_pair_fail++;
            nbt_att_stage(addr, NBT_AS_PAIR_FAILED);
            classic_auth_failed(addr, gap_event_pairing_complete_get_status(packet));
            NBT_LOG("pairing %s failed 0x%02X", bd_addr_to_str(addr), gap_event_pairing_complete_get_status(packet));
        }
        break;
    default:
        break;
    }
}

#ifdef NBT_LE_CONNECT
static void sm_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void) channel; (void) size;
    if (packet_type != HCI_EVENT_PACKET)
        return;
    switch (hci_event_packet_get_type(packet)) {
    case SM_EVENT_JUST_WORKS_REQUEST: {
        bd_addr_t a;
        sm_event_just_works_request_get_address(packet, a);
        uint16_t handle = sm_event_just_works_request_get_handle(packet);
        int sc = sm_event_just_works_request_get_secure_connection(packet);
        nbt_att_stage(a, NBT_AS_PAIRING_LE);
        /* (2026-12-02) legacy Just Works for any LE pad the player asked for (until then only the 8BitDo
         * Ultimate 2 by its exact name: an Xbox pad or another 8BitDo offering legacy pairing was refused, and
         * no Xbox pad has ever reached its LE pairing on hardware to say which it offers) */
        if (!sc && attempt_of(a) != NSPIRE_BT_ATTEMPT_ASKED) {
            NBT_LOG("LE pairing 0x%04X: Secure Connections required", handle);
            sm_bonding_decline(handle);
            break;
        }
        NBT_LOG("LE pairing 0x%04X: just works (%s)", handle, sc ? "SC" : "legacy");
        sm_just_works_confirm(handle);
        break;
    }
    case SM_EVENT_NUMERIC_COMPARISON_REQUEST:
        NBT_LOG("LE pairing 0x%04X: numeric", sm_event_numeric_comparison_request_get_handle(packet));
        sm_numeric_comparison_confirm(sm_event_numeric_comparison_request_get_handle(packet));
        break;
    case SM_EVENT_PAIRING_COMPLETE:
        nbt_hid_le_security(sm_event_pairing_complete_get_handle(packet),
                            sm_event_pairing_complete_get_status(packet), 1);
        break;
    case SM_EVENT_REENCRYPTION_COMPLETE:
        nbt_hid_le_security(sm_event_reencryption_complete_get_handle(packet),
                            sm_event_reencryption_complete_get_status(packet), 0);
        break;
    default:
        break;
    }
}
#endif

/* ---- life cycle -------------------------------------------------------------------- */

/* After bt_port_start(): BTstack's memory, run loop, HCI (with the port's
 * transport), the key store as BTstack's TLV are the port's; the chipset
 * and the link-key database are set by the port before each power-on. */
static int power_(int on);

static void stack_init(void)
{
    const void *impl = NULL;
    void *ctx = NULL;
    bt_port_tlv(&impl, &ctx);
    tlv = (const btstack_tlv_t *) impl;
    tlv_ctx = ctx;
#ifdef NBT_LE_CONNECT
    if (tlv)
        le_device_db_tlv_configure(tlv, tlv_ctx);
#endif
    records_load();

    hci_cb.callback = hci_handler;
    hci_add_event_handler(&hci_cb);
    hci_set_inquiry_mode(INQUIRY_MODE_RSSI_AND_EIR);
    hci_set_master_slave_policy(HCI_ROLE_MASTER);   /* pads and headphones as slaves */
    /* (2026-12-02) sniff mode allowed again (221ccae, Nov 24, had refused it for input latency): the Switch Pro
     * asks for it right after its first subcommand (the Mode Change event in both hardware logs where it worked,
     * r16 68.908 and the CX's r19 evening 559.166, both before 221ccae); no Switch Pro connect has been logged
     * since, and the Switch, Linux and Windows all allow it. In sniff it still sent 65 reports a second (r16
     * 128.795). The DualSense never asks. */
    gap_set_default_link_policy_settings(LM_LINK_POLICY_ENABLE_ROLE_SWITCH | LM_LINK_POLICY_ENABLE_SNIFF_MODE);
    gap_set_local_name("TI-Nspire gpSP");
    gap_set_class_of_device(0x280110);      /* audio + capturing; computer, handheld */
    gap_set_security_level(LEVEL_2);
    gap_set_bondable_mode(1);
    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    gap_ssp_set_authentication_requirement(SSP_IO_AUTHREQ_MITM_PROTECTION_NOT_REQUIRED_GENERAL_BONDING);
    gap_ssp_set_auto_accept(1);
    gap_discoverable_control(0);
    /* a pad or headphones out of range: noticed in 2 s, not BTstack's 20
     * (written on the links we are central of, pads and headphones are) */
    gap_set_link_supervision_timeout(0x0C80);
    /* (2026-12-05) a page ends with no answer in 7.68 s, not BTstack's 15.36: a pad's own call is not taken while
     * our page is out, and a sleeping pad's "press Home / PS" comes sooner (the slowest page that worked in the
     * owner's logs took 5.74 s: the Switch Pro, Nov 24) */
    gap_set_page_timeout(NBT_PAGE_TIMEOUT);

    l2cap_init();
    sdp_init();
#ifdef NBT_LE_CONNECT
    sm_init();
    /* Negotiate SC whenever the peer offers it. The Ultimate 2 Wireless can
     * answer with legacy Just Works. Legacy confirmation is scoped below. */
    sm_set_secure_connections_only_mode(false);
    sm_set_encryption_key_size_range(16, 16);
    sm_set_io_capabilities(IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    sm_set_authentication_requirements(SM_AUTHREQ_SECURE_CONNECTION | SM_AUTHREQ_BONDING);
    sm_cb.callback = sm_handler;
    sm_add_event_handler(&sm_cb);
    /* an ATT server with the bare GAP/GATT services: some peripherals read
     * the central's name or database hash and drop a link that never
     * answers (BTstack's hog_host_demo runs one for the same reason) */
#ifdef NBT_ATT_SERVER
    att_server_init(profile_data, NULL, NULL);
#else
    memset(att_pend, 0, sizeof att_pend);
    att_answered = 0;
    att_dispatch_register_server(att_min_handler);
#endif
    gatt_client_init();
#endif
    nbt_hid_setup();
    nbt_a2dp_setup();
    stack_up = 1;
}

/* STARTING / NO_DONGLE / FAILED from the port's state while Bluetooth is
 * wanted and BTstack is not WORKING. */
static void follow_port(void)
{
    enum bt_port_state ps;
    if (state != NSPIRE_BT_STARTING && state != NSPIRE_BT_NO_DONGLE && state != NSPIRE_BT_FAILED)
        return;
    ps = bt_port_state();
    if (ps == BT_PORT_FAILED) {
        if (state != NSPIRE_BT_FAILED) {
            state = NSPIRE_BT_FAILED;
            nbt_post(NSPIRE_BT_EV_FAILED, -1, 0, 0, NULL, NULL, NSPIRE_BT_EPORT);
        }
    } else if (ps == BT_PORT_NO_DONGLE) {
        state = NSPIRE_BT_NO_DONGLE;
    } else if (ps != BT_PORT_READY) {
        state = NSPIRE_BT_STARTING;     /* (READY: on_working moves it to ON) */
    }
}

int nspire_bt_start(const bt_port_config_t *cfg)
{
    if (state == NSPIRE_BT_ON || state == NSPIRE_BT_STARTING || state == NSPIRE_BT_NO_DONGLE)
        return 0;
    if (state == NSPIRE_BT_RADIO_OFF)
        return power_(1);
    if (state == NSPIRE_BT_STOPPING)
        return NSPIRE_BT_ESTATE;
    if (cfg) {
        port_cfg = *cfg;
        have_cfg = 1;
    }
    if (!have_cfg || !port_cfg.now_ms)
        return NSPIRE_BT_ENOPORT;
    if (bt_port_dead())
        return NSPIRE_BT_EPORT;             /* (an assert gave the dongle up: not again this run) */
    if (!stack_up) {
        bt_port_config_t c = port_cfg;
        c.no_hci_init = 0;              /* the port's hci_init, its transport */
        volatile int failed = 0;    /* (volatile: set after a longjmp) */
        if (bt_port_start(&c) < 0) {    /* (-5: an assert in its set-up; the stop still stops its USB) */
            state = NSPIRE_BT_FAILED;
            nbt_post(NSPIRE_BT_EV_FAILED, -1, 0, 0, NULL, NULL, NSPIRE_BT_EPORT);
            return NSPIRE_BT_EPORT;
        }
        NBT_GUARDED(stack_init(), failed = 1);
        if (failed)
            return NSPIRE_BT_EPORT;     /* (nbt_dead: FAILED, its event) */
    }
    state = NSPIRE_BT_STARTING;
    powered = 0;
    bt_port_power(1);                   /* (never hci_power_control: the port powers BTstack) */
    follow_port();
    return 0;
}

static void drop_all(void)
{
    if (scanning)
        scan_finish();
    probe.active = 0;
    atts_clear();
    btstack_run_loop_remove_timer(&reconnect_timer);
    nbt_hid_disconnect_all();
    nbt_a2dp_disconnect_all();
}

static int power_(int on)
{
    if (!stack_up || state == NSPIRE_BT_STOPPING || state == NSPIRE_BT_OFF)
        return NSPIRE_BT_ESTATE;
    if (on) {
        if (state != NSPIRE_BT_RADIO_OFF && state != NSPIRE_BT_FAILED)
            return 0;
        state = NSPIRE_BT_STARTING;
        powered = 0;
        bt_port_power(1);
        follow_port();
        return 0;
    }
    if (state == NSPIRE_BT_RADIO_OFF)
        return 0;
    scan_recover = 0;
    drop_all();
    state = NSPIRE_BT_RADIO_OFF;
    le_off();
    NBT_LOG("Bluetooth: radio off");
    bt_port_power(0);                   /* the port powers BTstack off at its next poll */
    nbt_hid_reset();
    nbt_a2dp_reset();
    nbt_post(NSPIRE_BT_EV_OFF, -1, 0, 0, NULL, NULL, 0);
    return 0;
}

int nspire_bt_flush(void)
{
    want_flush = 0;
    if (!stack_up)
        return 0;
    return bt_port_flush();
}

/* The polite part of the stop (drop_all's disconnects out while the dongle
 * answers): a third of the time at most, and not at all when the exit is
 * short of time (under NBT_POLITE_MIN_MS) or the port's commands were
 * failing or slow: one HCI command is one control request, which TI's stack
 * may hold up to 5 s, past an exit's budget. Bounded by polls too (ms / 5:
 * with gpSP's timer stopped its clock moves only in its waits). */
#define NBT_POLITE_MIN_MS 600u

static void remove_handlers(void)
{
    hci_remove_event_handler(&hci_cb);
#ifdef NBT_LE_CONNECT
    sm_remove_event_handler(&sm_cb);
    /* (r19-bt, found by test_le) sm_init() and btstack_crypto_init() do nothing the second time, while the
     * next start's hci_init and l2cap_init have dropped their handlers: the Security Manager deaf, every AES
     * and P-256 operation waiting, no LE pairing or re-encryption after a stop and a start. Both told they
     * may set up again (here: the run loop still runs, sm_deinit removes its timer). */
    sm_deinit();
    btstack_crypto_deinit();
#endif
}

static void teardown(void)
{
    nbt_hid_teardown();
    nbt_a2dp_teardown();
}
static void stop_polite(unsigned ms)
{
    uint32_t t0 = nbt_now();
    unsigned polls = 0;
    bt_port_info_t in;
    int polite;

    bt_port_info(&in);
    polite = ms >= NBT_POLITE_MIN_MS && !in.cmd_failures && in.cmd_last_ms < 250 &&
             bt_port_state() == BT_PORT_READY;
    if (!polite) {
        /* nothing asked of the radio (no inquiry cancel, no disconnect: the
         * links end with the port's stop); the library's own state let go */
        NBT_LOG("stop: no disconnects sent (%u ms, commands failing %lu, the last %lu ms, port state %d)", ms,
                (unsigned long) in.cmd_failures, (unsigned long) in.cmd_last_ms, (int) bt_port_state());
        if (scanning) {
            btstack_run_loop_remove_timer(&scan_timer);
            scanning = 0;
            forget_procedures();
            nbt_post(NSPIRE_BT_EV_SCAN_DONE, -1, 0, 0, NULL, NULL, 0);
        }
        probe.active = 0;
        atts_clear();
        btstack_run_loop_remove_timer(&reconnect_timer);
        return;
    }
    drop_all();
    /* (r19-bt) Every turn is bounded on gpSP's clock (ms / 3) and by a
     * count (a clock that stands); a dongle that stops answering (a command
     * failed, or ran to the request's limit) ends the wait at once: each
     * further command would cost a request's limit too. Said in the log. */
    while (polite && hci_get_state() == HCI_STATE_WORKING &&
           (nbt_hid_busy(NULL) || nbt_a2dp_busy() || nbt_a2dp_connected(NULL))) {
        bt_port_info_t now_in;
        if (nbt_now() - t0 >= ms / 3 || polls++ >= ms / 5) {
            NBT_LOG("stop: links up after %lu ms, %u polls (bounds %u ms, %u polls): HCI's close ends them",
                    (unsigned long) (nbt_now() - t0), polls - 1, ms / 3, ms / 5);
            break;
        }
        bt_port_poll();
        bt_port_info(&now_in);
        if (now_in.cmd_failures != in.cmd_failures || now_in.cmd_last_ms >= 250) {
            NBT_LOG("stop: the dongle stopped answering (a command %s, %lu ms): no more waiting for its links",
                    now_in.cmd_failures != in.cmd_failures ? "failed" : "slow", (unsigned long) now_in.cmd_last_ms);
            break;
        }
        if (port_cfg.sleep_tick)
            port_cfg.sleep_tick();
    }
}

/* One of the stop's BTstack parts under a guard of its own (an assert in it:
 * the rest of the stop goes on without BTstack); apart, so no local of the
 * stop's lives across a setjmp. */
static unsigned polite_ms;
static void polite_now(void) { stop_polite(polite_ms); }
static void guard_run(void (*fn)(void))
{
    if (!bt_port_dead())
        NBT_GUARDED(fn(), (void) 0);
}

int nspire_bt_stop_within(unsigned ms)
{
    uint32_t t0, spent;
    int r;

    if (!stack_up) {
        /* (never started, or the port's start failed: an assert in its own
         * set-up leaves its USB driver up; an unstarted port's stop only
         * answers whether a callback is still inside) */
        state = NSPIRE_BT_OFF;
        return bt_port_stop_within(ms);
    }
    state = NSPIRE_BT_STOPPING;
    NBT_LOG("stop (within %u ms)", ms);
    t0 = nbt_now();
    polite_ms = ms;
    bt_port_stop_step(NULL);
    bt_port_stop_step("the links dropped (disconnects, the scan stopped; waited for ms / 3 at most)");
    guard_run(polite_now);
    bt_port_stop_step("the profiles let go (controllers, LE HID, headphones)");
    guard_run(nbt_hid_reset);
    nbt_a2dp_reset();
    bt_port_stop_step("the Security Manager and crypto let go");
    guard_run(remove_handlers);
    spent = nbt_now() - t0;
    /* BTstack off, USB closed; HCI closed (set up again by the next
     * bt_port_start). After an assert the port stops USB alone. The key
     * store is not written here: the caller flushes before (nspire_bt_flush). */
    r = bt_port_stop_within(spent < ms ? ms - spent : 0);
    guard_run(teardown);
    stack_up = 0;
    want_flush = 0;
    state = NSPIRE_BT_OFF;
    nbt_post(NSPIRE_BT_EV_OFF, -1, 0, 0, NULL, NULL, 0);
    return r;
}

int nspire_bt_switching(void)
{
    return stack_up ? bt_port_switching() : 0;
}

const char *nspire_bt_le_problem(void)
{
    return le_problem;
}

unsigned nspire_bt_features(void)
{
    unsigned f = 0;
#ifdef ENABLE_BLE
    f |= NSPIRE_BT_FEAT_LE_SCAN;
#endif
#ifdef NBT_LE_CONNECT
    f |= NSPIRE_BT_FEAT_LE_CONNECT;
#endif
#ifndef NSPIRE_BT_NO_AVRCP
    f |= NSPIRE_BT_FEAT_AVRCP;
#endif
    return f;
}

int nspire_bt_stop_pending(void)
{
    return bt_port_stop_pending();
}

void nspire_bt_stop(void)
{
    nspire_bt_stop_within(500);
}

int nspire_bt_state(void)
{
    return state;
}

static int poll_(void)
{
    unsigned w;
    int r = 0;
    if (!stack_up)
        return 0;
    w = bt_port_poll();
    follow_port();
    if (state != NSPIRE_BT_ON)
        bt_port_expect_in(0);
    if (state == NSPIRE_BT_ON) {
        uint32_t now = nbt_now();
        nbt_hid_tick(now);
        nbt_a2dp_tick(now);
        bt_port_expect_in(nbt_hid_streaming());     /* (the dongle watchdog: a pad's steady flow) */
        if (probe.active && now - probe.at > 30000) {
            probe.active = 0;
            NBT_LOG("probe: no answer");
            nbt_note_connect_failed(probe.addr, ERROR_CODE_PAGE_TIMEOUT);
            nbt_stop_links(probe.addr, 1);
        }
        stops_tick(now);
        callin_tick(now);
        listen_tick(now);
        scan_inquiry_pump();
        scan_quiesce();
        att_pump(NULL);
        scan_pump();
        nbt_le_rearm();                     /* (the player's attempts and holds move it: unchanged, nothing) */
#ifdef NBT_LE_CONNECT
        if (le_direct && now - le_direct_at > 30000) {
            NBT_LOG("LE: connect never ended");
            nbt_le_direct(NULL);           /* (hci.c never said: never stuck) */
        }
#endif
    }
    if (ev_rd != ev_wr)
        r |= NSPIRE_BT_EVENTS;
    if (want_flush || (w & BT_PORT_WANT_FLUSH))
        r |= NSPIRE_BT_WANT_FLUSH;
    if (nbt_a2dp_streaming())
        r |= NSPIRE_BT_AUDIO;
    if (w & BT_PORT_WANT_TASK)
        r |= NSPIRE_BT_WANT_TASK;
    if (w & BT_PORT_WANT_IRQ)
        r |= NSPIRE_BT_WANT_IRQ;
    return r;
}

/* ---- the public calls that reach BTstack, under the port's guard ------------------ */

/* A BTstack assert gave the dongle up (bt_port.h): Bluetooth is FAILED for
 * this run, nothing of BTstack is called again (the stop only stops USB). */
void nbt_dead(void)
{
    if (state == NSPIRE_BT_FAILED || state == NSPIRE_BT_OFF)
        return;
    NBT_LOG("Bluetooth stopped: %s", bt_port_problem());
    state = NSPIRE_BT_FAILED;
    scanning = 0;
    nbt_post(NSPIRE_BT_EV_FAILED, -1, 0, 0, NULL, NULL, NSPIRE_BT_EPORT);
}

int nspire_bt_scan_start(unsigned seconds)
{
    int r;
    NBT_GUARDED(r = scan_start_(seconds), return NSPIRE_BT_ESTATE);
    return r;
}

void nspire_bt_scan_stop(void)
{
    NBT_GUARDED(scan_stop_(), return);
}

int nspire_bt_connect(const uint8_t addr[6])
{
    int r;
    NBT_GUARDED(r = connect_(addr), return NSPIRE_BT_ESTATE);
    return r;
}

int nspire_bt_cancel(const uint8_t addr[6])
{
    int r;
    NBT_GUARDED(r = cancel_(addr), return NSPIRE_BT_ESTATE);
    return r;
}

int nspire_bt_disconnect(const uint8_t addr[6])
{
    int r;
    NBT_GUARDED(r = disconnect_(addr), return NSPIRE_BT_ESTATE);
    return r;
}

int nspire_bt_forget(const uint8_t addr[6])
{
    int r;
    NBT_GUARDED(r = forget_(addr), return NSPIRE_BT_ESTATE);
    return r;
}

int nspire_bt_power(int on)
{
    int r;
    NBT_GUARDED(r = power_(on), return NSPIRE_BT_ESTATE);
    return r;
}

int nspire_bt_poll(void)
{
    int r;
    nbt_hid_ahead_clear();              /* (r19-lat: what poll_input decoded is the pads' own from here) */
    if (!stack_up)
        return 0;
    NBT_GUARDED(r = poll_(), return 0);
    return r;
}

int nspire_bt_pad_set_player(int slot, int player)
{
    int r;
    NBT_GUARDED(r = nbt_hid_set_player(slot, player), return NSPIRE_BT_ESTATE);
    return r;
}

int nspire_bt_pad_rumble(int slot, uint8_t strong, uint8_t weak)
{
    int r;
    NBT_GUARDED(r = nbt_hid_rumble(slot, strong, weak), return NSPIRE_BT_ESTATE);
    return r;
}

/* ---- text ------------------------------------------------------------------------ */

const char *nspire_bt_kind_name(int kind)
{
    switch (kind) {
    case USBPAD_KIND_DS4: return "DualShock 4";
    case USBPAD_KIND_DUALSENSE: return "DualSense";
    case USBPAD_KIND_SWITCHPRO: return "Switch Pro";
    case USBPAD_KIND_GIP: return "Xbox One";      /* (usbpad's word for an Xbox pad on USB) */
    default: return "Bluetooth gamepad";
    }
}

static const char *port_problem(void)
{
    const char *p = stack_up || bt_port_state() == BT_PORT_FAILED ? bt_port_problem() : NULL;
    return p && *p ? p : NULL;
}

static void addr_text(const uint8_t *a, char *buf, unsigned size)
{
    snprintf(buf, size, "%02X:%02X:%02X:%02X:%02X:%02X", a[0], a[1], a[2], a[3], a[4], a[5]);
}

int nspire_bt_event_text(const struct nspire_bt_event *ev, char *buf, unsigned size)
{
    char who[40];
    const char *p;
    int n;

    if (ev->name[0])
        snprintf(who, sizeof who, "%s", ev->name);
    else
        addr_text(ev->addr, who, sizeof who);
    switch (ev->type) {
    case NSPIRE_BT_EV_ON:
        n = snprintf(buf, size, "Bluetooth on");
        break;
    case NSPIRE_BT_EV_OFF:
        n = snprintf(buf, size, "Bluetooth off");
        break;
    case NSPIRE_BT_EV_FAILED:
        p = port_problem();
        n = ev->err == NSPIRE_BT_ENODONGLE ? snprintf(buf, size, "Bluetooth: dongle unplugged")
            : snprintf(buf, size, "Bluetooth: %s", p ? p : "the dongle stopped answering");
        break;
    case NSPIRE_BT_EV_PAD_CONNECTED:
        n = snprintf(buf, size, "Controller %d: %s (Bluetooth)", ev->player + 1, nspire_bt_kind_name(ev->kind));
        break;
    case NSPIRE_BT_EV_PAD_DISCONNECTED:
        n = snprintf(buf, size, "Controller %d disconnected", ev->player + 1);
        break;
    case NSPIRE_BT_EV_PAD_REFUSED:
        n = snprintf(buf, size, "Two controllers already: %s not used", who);
        break;
    case NSPIRE_BT_EV_AUDIO_CONNECTED:
        n = snprintf(buf, size, "Headphones: %s", who);
        break;
    case NSPIRE_BT_EV_AUDIO_DISCONNECTED:
        n = snprintf(buf, size, "Headphones disconnected");
        break;
    case NSPIRE_BT_EV_PAIRED:
        n = snprintf(buf, size, "Paired: %s", who);
        break;
    case NSPIRE_BT_EV_CONNECT_FAILED:
        n = snprintf(buf, size, "Couldn't connect to %s", who);
        break;
    case NSPIRE_BT_EV_NOT_SUPPORTED:
        n = snprintf(buf, size, "%s: not a controller or headphones", who);
        break;
    case NSPIRE_BT_EV_SCAN_DONE:
        n = snprintf(buf, size, "Bluetooth: %u devices found", n_scan);
        break;
    default:
        n = snprintf(buf, size, "Bluetooth");
        break;
    }
    return n < 0 ? 0 : (n >= (int) size ? (int) size - 1 : n);
}

const char *nspire_bt_status(void)
{
    const char *p = port_problem();
    int i, n = 0;

    switch (state) {
    case NSPIRE_BT_OFF:
        snprintf(status_buf, sizeof status_buf, "Bluetooth: off");
        return status_buf;
    case NSPIRE_BT_STARTING:
        snprintf(status_buf, sizeof status_buf, p ? "Bluetooth: %s" : "Bluetooth: starting", p);
        return status_buf;
    case NSPIRE_BT_NO_DONGLE:
        snprintf(status_buf, sizeof status_buf, "%s", bt_port_status());
        return status_buf;
    case NSPIRE_BT_RADIO_OFF:
        snprintf(status_buf, sizeof status_buf, "Bluetooth: radio off");
        return status_buf;
    case NSPIRE_BT_STOPPING:
        snprintf(status_buf, sizeof status_buf, "Bluetooth: stopping");
        return status_buf;
    case NSPIRE_BT_FAILED:
        snprintf(status_buf, sizeof status_buf, "Bluetooth: %s", p ? p : "no dongle");
        return status_buf;
    default:
        break;
    }
    n = snprintf(status_buf, sizeof status_buf, "Bluetooth:");
    for (i = 0; i < NSPIRE_BT_PADS; i++) {
        const struct usbpad_state *s = nbt_hid_state(i);
        if (s->connected && n < (int) sizeof status_buf)
            n += snprintf(status_buf + n, sizeof status_buf - (unsigned) n, "%s P%d %s", n > 10 ? "," : "",
                          i + 1, nspire_bt_kind_name(s->kind));
    }
    if (nbt_a2dp_connected(NULL) && n < (int) sizeof status_buf)
        n += snprintf(status_buf + n, sizeof status_buf - (unsigned) n, "%s headphones %s", n > 10 ? "," : "",
                      nbt_a2dp_name());
    if (n <= 10)
        snprintf(status_buf + n, sizeof status_buf - (unsigned) n, " on, no devices");
    return status_buf;
}

int nspire_bt_diag(char *buf, unsigned size)
{
    int n = snprintf(buf, size, "bt_state=%d stack=%d scan=%u paired_records=%u events_dropped=%lu "
                     "pin=%lu ssp=%lu pair_ok=%lu pair_fail=%lu\n",
                     state, stack_up, n_scan, (unsigned) nspire_bt_paired_count(),
                     (unsigned long) n_events_dropped, (unsigned long) n_pin, (unsigned long) n_ssp,
                     (unsigned long) n_pair_ok, (unsigned long) n_pair_fail);
    if (n < 0)
        return 0;
    if ((unsigned) n < size)
        n += nbt_hid_diag(buf + n, size - (unsigned) n);
    if ((unsigned) n < size)
        n += nbt_a2dp_diag(buf + n, size - (unsigned) n);
    return n;
}

/* ---- pads and audio: the public calls forward ------------------------------------ */

/* Once the USB adapter leaves, the old link's input is invalid even before
 * the next main poll delivers its disconnect events and recycles its slot. */
static const struct usbpad_state no_pad;
const struct usbpad_state *nspire_bt_pad(int slot)
{
    return bt_port_state() == BT_PORT_READY ? nbt_hid_state(slot) : &no_pad;
}

/* (r19-lat) no BTstack call in it: no guard (nothing can assert) */
int nspire_bt_poll_input(void)
{
    if (!stack_up || bt_port_dead() || bt_port_state() != BT_PORT_READY || !nbt_hid_count())
        return 0;
    return nbt_hid_ahead();
}

const struct usbpad_state *nspire_bt_pad_ahead(int slot)
{
    return bt_port_state() == BT_PORT_READY ? nbt_hid_state_ahead(slot) : &no_pad;
}
int nspire_bt_pad_count(void) { return bt_port_state() == BT_PORT_READY ? nbt_hid_count() : 0; }
const char *nspire_bt_pad_name(int slot) { return nbt_hid_name(slot); }

int nspire_bt_set_pad_config(const struct usbpad_config *cfg)
{
    if (!cfg || cfg->on_pct < 1 || cfg->on_pct > 100 || cfg->off_pct >= cfg->on_pct)
        return NSPIRE_BT_EINVAL;
    nbt_hid_set_config(cfg);
    return 0;
}

void nbt_set_last_headphones(const uint8_t *addr, const char *name)
{
    struct nbt_record *r = nbt_record_add(addr, NSPIRE_BT_DEV_HEADPHONES, name);
    set_last_headphones(addr);
    if (!r->last) {
        r->last = 1;
        nbt_record_save(r);
    }
}

void nbt_record_pad(const uint8_t *addr, int kind, const char *name, int le, int addr_type)
{
    struct nbt_record *r = nbt_record_add(addr, NSPIRE_BT_DEV_PAD, name);
    unsigned i = rec_index(r);
    if (r->kind != kind || rec[i].le != le || rec[i].addr_type != addr_type) {
        r->kind = (uint8_t) kind;
        rec[i].le = (uint8_t) le;
        rec[i].addr_type = (uint8_t) addr_type;
        nbt_record_save(r);
    }
}
