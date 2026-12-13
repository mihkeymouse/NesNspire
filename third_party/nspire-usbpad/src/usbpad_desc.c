/* Configuration-descriptor walker and class matching (see usbpad_desc.h).
 * Layouts: USB 2.0 spec ch. 9.6 (config 9 bytes, interface 9, endpoint 7),
 * HID 1.11 6.2.1 (HID descriptor: ..., bNumDescriptors at [5], then
 * {bDescriptorType, wDescriptorLength} triples from [6]). */
#include "usbpad_desc.h"

void usbpad_desc_walk_init(struct usbpad_desc_walk *w, const uint8_t *cfg, unsigned len)
{
    w->buf = cfg;
    w->len = cfg ? len : 0;
    w->off = 0;
    /* A config descriptor says how long the whole set is; a buffer fetched
     * bigger than that holds junk after it. */
    if (w->len >= 4 && cfg[1] == USBPAD_DT_CONFIG) {
        unsigned total = cfg[2] | (unsigned) cfg[3] << 8;
        if (total >= 2 && total < w->len)
            w->len = total;
    }
}

const uint8_t *usbpad_desc_next(struct usbpad_desc_walk *w)
{
    const uint8_t *d;
    if (w->off + 2 > w->len)
        return NULL;
    d = w->buf + w->off;
    if (d[0] < 2 || d[0] > w->len - w->off) {   /* bLength 0 would loop forever */
        w->off = w->len;
        return NULL;
    }
    w->off += d[0];
    return d;
}

int usbpad_desc_iface(const uint8_t *cfg, unsigned len, int number, int alt,
                      struct usbpad_iface *ifc)
{
    struct usbpad_desc_walk w;
    const uint8_t *d;
    int found = 0;

    if (!cfg || len < 9 || cfg[0] < 9 || cfg[1] != USBPAD_DT_CONFIG)
        return USBPAD_EINVAL;
    ifc->num_ifaces = cfg[4];
    ifc->max_power = cfg[8];
    ifc->number = ifc->alt = 0;
    ifc->cls = ifc->subclass = ifc->protocol = 0;
    ifc->hid_report_len = 0;
    ifc->in.addr = ifc->in.interval = 0;
    ifc->in.maxpkt = 0;
    ifc->out = ifc->in;
    ifc->cfg = cfg;
    ifc->cfg_len = (uint16_t) (len > 0xFFFF ? 0xFFFF : len);

    usbpad_desc_walk_init(&w, cfg, len);
    usbpad_desc_next(&w);                       /* the config descriptor itself */
    while ((d = usbpad_desc_next(&w)) != NULL) {
        if (d[1] == USBPAD_DT_INTERFACE) {
            if (found)
                break;                          /* the next interface ends ours */
            if (d[0] >= 9 && d[2] == number && d[3] == alt) {
                found = 1;
                ifc->number = d[2];
                ifc->alt = d[3];
                ifc->cls = d[5];
                ifc->subclass = d[6];
                ifc->protocol = d[7];
            }
            continue;
        }
        if (!found)
            continue;
        if (d[1] == USBPAD_DT_ENDPOINT && d[0] >= 7 && (d[3] & 3) == 3) {
            struct usbpad_ep *ep = (d[2] & 0x80) ? &ifc->in : &ifc->out;
            if (ep->addr == 0 && (d[2] & 0x0F) != 0) {
                ep->addr = d[2];
                ep->maxpkt = (uint16_t) ((d[4] | d[5] << 8) & 0x7FF);
                ep->interval = d[6];
            }
        } else if (d[1] == USBPAD_DT_HID && ifc->cls == 3 && d[0] >= 9) {
            unsigned i, n = d[5];
            for (i = 0; i < n && 8 + 3 * i < d[0]; i++)
                if (d[6 + 3 * i] == USBPAD_DT_REPORT) {
                    ifc->hid_report_len = (uint16_t) (d[7 + 3 * i] | d[8 + 3 * i] << 8);
                    break;
                }
        }
    }
    return found ? 0 : USBPAD_ENODEV;
}

/* Does the configuration (ifc->cfg, the whole set during match() and
 * start(); a synthesised one holds only this interface) already have an
 * audio-class interface (bInterfaceClass 1) or a dedicated Xbox pad
 * interface (XInput FF/5D/01, GIP FF/47/D0)? */
static int cfg_has_owner_iface(const struct usbpad_iface *ifc)
{
    struct usbpad_desc_walk w;
    const uint8_t *d;

    if (!ifc->cfg || ifc->cfg_len < 9)
        return 0;
    usbpad_desc_walk_init(&w, ifc->cfg, ifc->cfg_len);
    while ((d = usbpad_desc_next(&w)) != NULL) {
        if (d[1] != USBPAD_DT_INTERFACE || d[0] < 9)
            continue;
        if (d[5] == 1)
            return 1;
        if (d[5] == 0xFF &&
            ((d[6] == 0x5D && d[7] == 0x01) || (d[6] == 0x47 && d[7] == 0xD0)))
            return 1;
    }
    return 0;
}

/* (2026-11-15, R11u) A HID interface that is surely not a game controller,
 * told from the descriptors the OS already holds, no I/O: TI's OS stops
 * offering devices for the session after one attach that fails following a
 * nonzero match (backend_os.c, THE RULE), so what match can rule out it
 * answers 0 to (the OS then calls no attach). Boot keyboards and boot mice
 * (03/01/01, 03/01/02: TI's own driver keeps them), and the HID interface of
 * a device whose configuration also has an audio interface or a dedicated
 * Xbox (XInput/GIP) pad interface (2dc8:310b if2 03/00/00 hung
 * usbd_do_request on CX II OS 6.4), unless the known-pad table names it
 * (the DualShock 4 and DualSense are sound cards too, and known by id). Any
 * other HID interface is looked at in attach (its report descriptor), and
 * kept quiet if it is not a gamepad. */
static int surely_not_pad(const struct usbpad_iface *ifc)
{
    if (ifc->cls != 3)
        return 0;
    if (ifc->subclass == 1 && (ifc->protocol == 1 || ifc->protocol == 2))
        return 1;
    return !usbpad_known_lookup(ifc->vid, ifc->pid) && cfg_has_owner_iface(ifc);
}

const struct usbpad_class *usbpad_match_table(const struct usbpad_class *const *tab,
                                              unsigned n,
                                              const struct usbpad_iface *ifc,
                                              int *score)
{
    const struct usbpad_class *best = NULL;
    int best_score = 0;
    unsigned i;

    /* Never a calculator or other TI device (NavNet must keep those), never a
     * hub, never an interface we could not read input from, never a HID
     * interface that is surely not a pad (above). */
    const struct usbpad_one_iface *one = ifc ? usbpad_one_iface_lookup(ifc->vid, ifc->pid) : NULL;

    if (ifc && ifc->vid != USBPAD_VID_TI && ifc->cls != 9 && ifc->in.addr != 0 && !surely_not_pad(ifc) &&
        !usbpad_idle_lookup(ifc->vid, ifc->pid) &&
        (!one || (ifc->cls == one->cls && ifc->subclass == one->sub && ifc->protocol == one->proto)))
        for (i = 0; i < n; i++) {
            const struct usbpad_class *c = tab[i];
            int s;
            if (!c || !c->match)
                continue;
            s = c->match(ifc);
            if (s > best_score) {
                best_score = s;
                best = c;
            }
        }
    if (score)
        *score = best_score;
    return best;
}

const struct usbpad_class *usbpad_match(const struct usbpad_iface *ifc, int *score)
{
    return usbpad_match_table(usbpad_classes, usbpad_class_slots, ifc, score);
}

int usbpad_desc_best_table(const struct usbpad_class *const *tab, unsigned n,
                           const uint8_t *cfg, unsigned len,
                           struct usbpad_iface *ifc,
                           const struct usbpad_class **cls)
{
    struct usbpad_desc_walk w;
    const uint8_t *d;
    struct usbpad_iface t;
    const struct usbpad_class *best_cls = NULL;
    int best = 0;

    usbpad_desc_walk_init(&w, cfg, len);
    while ((d = usbpad_desc_next(&w)) != NULL) {
        const struct usbpad_class *c;
        int s;
        if (d[1] != USBPAD_DT_INTERFACE || d[0] < 9 || d[3] != 0)
            continue;
        t = *ifc;                               /* keeps vid/pid/release */
        if (usbpad_desc_iface(cfg, len, d[2], 0, &t) != 0)
            continue;
        c = usbpad_match_table(tab, n, &t, &s);
        if (s > best) {
            best = s;
            best_cls = c;
            *ifc = t;
        }
    }
    if (cls)
        *cls = best_cls;
    return best;
}

int usbpad_desc_best(const uint8_t *cfg, unsigned len, struct usbpad_iface *ifc,
                     const struct usbpad_class **cls)
{
    return usbpad_desc_best_table(usbpad_classes, usbpad_class_slots, cfg, len, ifc, cls);
}

/* IDs from Linux hid-ids.h (torvalds/linux@d48723711bae, lines 436, 1120,
 * 1125, 1360-1369) via the pad-protocols survey. Xbox pads match by
 * interface class instead, so clones work too. */
static const struct usbpad_known known[] = {
    { 0x054c, 0x05c4, USBPAD_KIND_DS4,       0 },   /* DualShock 4 v1 */
    { 0x054c, 0x09cc, USBPAD_KIND_DS4,       0 },   /* DualShock 4 v2 */
    { 0x054c, 0x0ba0, USBPAD_KIND_DS4,       0 },   /* DS4 USB Wireless Adaptor */
    { 0x054c, 0x0ce6, USBPAD_KIND_DUALSENSE, 0 },   /* DualSense */
    { 0x054c, 0x0df2, USBPAD_KIND_DUALSENSE, 0 },   /* DualSense Edge */
    { 0x057e, 0x2009, USBPAD_KIND_SWITCHPRO, 0 },   /* Switch Pro Controller */
    { 0x0079, 0x0011, USBPAD_KIND_HID, USBPAD_Q_DR_FIX }, /* DragonRise SNES-style */
};

/* 2dc8:6013: the 8BitDo Ultimate 2's 2.4 GHz receiver with its controller
 * off or not linked: product "Ultimate 2", bcdDevice 2.00, one interface,
 * HID 03/00/00, interrupt IN 0x84 (64, interval 4) and OUT 0x05 (64,
 * interval 1), bMaxPower 500 mA, a vendor report descriptor (usage page
 * FFA0, input report 0x02 and output report 0x81 of 63 bytes each: no
 * joystick or gamepad). Once its controller is on it leaves the bus and is
 * enumerated again as 2dc8:310b (tests/corpus/cfg_8bitdo_rx.h). */
static const struct usbpad_idle idle_ids[] = {
    { 0x2dc8, 0x6013, "8BitDo receiver", "switch its controller on (2.4 GHz mode)" },
};

const struct usbpad_idle *usbpad_idle_lookup(uint16_t vid, uint16_t pid)
{
    unsigned i;
    for (i = 0; i < sizeof idle_ids / sizeof idle_ids[0]; i++)
        if (idle_ids[i].vid == vid && idle_ids[i].pid == pid)
            return &idle_ids[i];
    return NULL;
}

/* 2dc8:310b: the 8BitDo Ultimate 2 in X-input mode (its receiver with the
 * controller linked, or the controller on its cable): if0 FF/5D/01 the pad
 * (IN 0x84, OUT 0x05, 32 bytes), if1 a boot keyboard 03/01/01 (IN 0x82),
 * if2 HID 03/00/00 (IN 0x83, OUT 0x06, 64 bytes: the vendor's own, not
 * input; R11u: its report descriptor's GET_DESCRIPTOR hung TI's
 * usbd_do_request). Linux's xpad takes if0 alone. */
static const struct usbpad_one_iface one_ifaces[] = {
    { 0x2dc8, 0x310b, 0xFF, 0x5D, 0x01 },
};

const struct usbpad_one_iface *usbpad_one_iface_lookup(uint16_t vid, uint16_t pid)
{
    unsigned i;
    for (i = 0; i < sizeof one_ifaces / sizeof one_ifaces[0]; i++)
        if (one_ifaces[i].vid == vid && one_ifaces[i].pid == pid)
            return &one_ifaces[i];
    return NULL;
}

const struct usbpad_known *usbpad_known_lookup(uint16_t vid, uint16_t pid)
{
    unsigned i;
    for (i = 0; i < sizeof known / sizeof known[0]; i++)
        if (known[i].vid == vid && known[i].pid == pid)
            return &known[i];
    return NULL;
}

int usbpad_known_kind(uint16_t vid, uint16_t pid)
{
    const struct usbpad_known *k = usbpad_known_lookup(vid, pid);
    return k ? k->kind : USBPAD_KIND_NONE;
}
