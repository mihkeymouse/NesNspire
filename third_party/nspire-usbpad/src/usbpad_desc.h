/* USB descriptor walking and class matching. Pure functions over byte
 * buffers (ANY context, no OS calls), so backends call them from the USB
 * task's match/attach and tests feed them corpus vectors. */
#ifndef USBPAD_DESC_H
#define USBPAD_DESC_H

#include "usbpad_internal.h"

#define USBPAD_DT_DEVICE    0x01
#define USBPAD_DT_CONFIG    0x02
#define USBPAD_DT_INTERFACE 0x04
#define USBPAD_DT_ENDPOINT  0x05
#define USBPAD_DT_HID       0x21
#define USBPAD_DT_REPORT    0x22

#define USBPAD_VID_TI       0x0451  /* calculators / TI hardware: always rejected */

/* Walk a configuration descriptor by bLength. Stops (returns NULL) at the end
 * of the buffer, at wTotalLength if that is shorter, or at the first
 * malformed descriptor (bLength < 2 or running past the end). */
struct usbpad_desc_walk {
    const uint8_t *buf;
    unsigned len, off;
};
void usbpad_desc_walk_init(struct usbpad_desc_walk *w, const uint8_t *cfg, unsigned len);
const uint8_t *usbpad_desc_next(struct usbpad_desc_walk *w);

/* Fill the descriptor-derived fields of *ifc (number, alt, class triple,
 * num_ifaces, max_power, hid_report_len, in, out, cfg, cfg_len) for
 * interface `number`, alternate setting `alt`. vid/pid/release are left as
 * the caller set them. The HID descriptor is read only for interface class 3
 * (the Xbox 360's vendor 0x21 descriptor is not HID). Returns 0,
 * USBPAD_EINVAL (not a config descriptor / too short) or USBPAD_ENODEV. */
int usbpad_desc_iface(const uint8_t *cfg, unsigned len, int number, int alt,
                      struct usbpad_iface *ifc);

/* Best class for an interface: NULL + *score 0 for VID 0x0451, hubs
 * (class 9) and anything no class wants. score may be NULL. */
const struct usbpad_class *usbpad_match(const struct usbpad_iface *ifc, int *score);
/* Same over an explicit table (NULL entries skipped); used by tests. */
const struct usbpad_class *usbpad_match_table(const struct usbpad_class *const *tab,
                                              unsigned n,
                                              const struct usbpad_iface *ifc,
                                              int *score);

/* Try every interface of the configuration at alternate setting 0 and keep
 * the best-scoring one in *ifc (whose vid/pid/release the caller preset).
 * Returns the score (0 = nothing matched; *ifc then undefined) and the class
 * in *cls (may be NULL). For backends that see a whole device, not one
 * interface. */
int usbpad_desc_best(const uint8_t *cfg, unsigned len, struct usbpad_iface *ifc,
                     const struct usbpad_class **cls);
int usbpad_desc_best_table(const struct usbpad_class *const *tab, unsigned n,
                           const uint8_t *cfg, unsigned len,
                           struct usbpad_iface *ifc,
                           const struct usbpad_class **cls);

/* Known VID:PID table, for class match() functions. */
#define USBPAD_Q_DR_FIX 0x01        /* DragonRise 0079:0011: replace the broken
                                       101-byte report descriptor (hid-dr.c) */
struct usbpad_known {
    uint16_t vid, pid;
    uint8_t  kind;                  /* USBPAD_KIND_* the device is */
    uint8_t  quirks;                /* USBPAD_Q_* */
};
/* Entry for vid:pid, or NULL. */
const struct usbpad_known *usbpad_known_lookup(uint16_t vid, uint16_t pid);

/* Devices with an idle identity: a 2.4 GHz receiver that, with no
 * controller linked, enumerates as something that is not a pad and, once
 * its controller is switched on, leaves the bus and comes back under the
 * pad's own identity. Never claimed at the idle identity (every interface
 * answers 0): the controller's identity is offered by itself. name: what it
 * is, in a few words; wait: what the player does, as an imperative. */
struct usbpad_idle {
    uint16_t vid, pid;
    const char *name, *wait;
};
const struct usbpad_idle *usbpad_idle_lookup(uint16_t vid, uint16_t pid);

/* Devices of several interfaces of which one only is the pad: the others
 * answer 0 whatever the configuration the OS shows (a short copy of it hides
 * the pad's interface from the rules that look at the whole set). */
struct usbpad_one_iface {
    uint16_t vid, pid;
    uint8_t  cls, sub, proto;       /* the pad's interface */
};
const struct usbpad_one_iface *usbpad_one_iface_lookup(uint16_t vid, uint16_t pid);

#endif
