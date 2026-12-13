/* nspire-bt: single-producer single-consumer record rings for the USB HCI
 * transport (nspire_usb_hci.c). Header only, no OS, no BTstack: the host
 * tests use it as it is.
 *
 * A ring holds records, each contiguous: an 8-byte header (type, the
 * attach's generation, payload length, a sequence number) and the payload,
 * rounded up to 4 bytes. A record never wraps: when the end of the buffer
 * has no room, the producer leaves a WRAP marker there (or nothing, if not
 * even a header fits) and writes at the start.
 *
 * The producer reserves room (nring_reserve), writes the payload where it
 * says (possibly in several pieces: the reassembly of a packet that comes
 * in 16- or 64-byte USB packets), then publishes the record (nring_commit):
 * header first, a barrier, then the head index. Until the commit the
 * consumer sees nothing of it, so a reservation that is abandoned (a packet
 * cut short, the dongle pulled out) costs nothing.
 *
 * Who is who in the transport: the IN rings' producers are the OS's
 * completion callbacks, their consumer the main loop; the OUT ring's
 * producer is the main loop, its consumer the OUT completion callback or,
 * while no OUT transfer is in flight and with interrupts masked, the main
 * loop (ownership passes with the transport's out_busy flag). */
#ifndef NUSB_RING_H
#define NUSB_RING_H

#include <stdint.h>
#include <string.h>

#define NRING_HDR   8u
#define NRING_WRAP  0xFFu

#ifndef NRING_BARRIER
#define NRING_BARRIER() __asm__ volatile("" ::: "memory")
#endif

struct nring {
    uint8_t *buf;
    uint32_t size;                  /* a multiple of 4, >= 64 */
    volatile uint32_t head;         /* producer's: next record goes here */
    volatile uint32_t tail;         /* consumer's: oldest record is here */
};

struct nring_res {                  /* a reservation (producer only) */
    uint32_t at;                    /* the record's header offset */
    uint32_t total;                 /* header + payload, rounded to 4 */
    uint8_t wrap;                   /* the record goes at 0, a marker at the old head */
};

static inline uint32_t nring_total(uint32_t len)
{
    return (NRING_HDR + len + 3u) & ~3u;
}

static inline void nring_init(struct nring *r, uint8_t *buf, uint32_t size)
{
    r->buf = buf;
    r->size = size & ~3u;
    r->head = r->tail = 0;
}

/* Room for a record with len payload bytes: 1 and *res filled, or 0. The
 * head never catches up with the tail (head == tail means empty). */
static inline int nring_reserve(struct nring *r, uint32_t len, struct nring_res *res)
{
    uint32_t h = r->head, t = r->tail, need = nring_total(len);
    NRING_BARRIER();
    if (need > r->size / 2u)
        return 0;                   /* never a record that could block the ring */
    if (h >= t) {
        uint32_t end = r->size - h;
        /* filling exactly to the end is fine unless the tail sits at 0 */
        if (need < end || (need == end && t != 0)) {
            res->at = h; res->total = need; res->wrap = 0;
            return 1;
        }
        if (need < t) {             /* at the start, before the tail */
            res->at = 0; res->total = need; res->wrap = 1;
            return 1;
        }
        return 0;
    }
    if (need < t - h) {
        res->at = h; res->total = need; res->wrap = 0;
        return 1;
    }
    return 0;
}

static inline uint8_t *nring_payload(struct nring *r, const struct nring_res *res)
{
    return r->buf + res->at + NRING_HDR;
}

/* Publishes the reserved record. */
static inline void nring_commit(struct nring *r, const struct nring_res *res, uint8_t type,
                                uint8_t gen, uint16_t len, uint16_t seq)
{
    uint8_t *p = r->buf + res->at;
    uint32_t h = r->head, next;
    if (res->wrap && r->size - h >= NRING_HDR)
        r->buf[h] = NRING_WRAP;     /* else the consumer wraps by itself */
    p[0] = type;
    p[1] = gen;
    p[2] = (uint8_t) len;
    p[3] = (uint8_t) (len >> 8);
    p[4] = (uint8_t) seq;
    p[5] = (uint8_t) (seq >> 8);
    p[6] = p[7] = 0;
    next = res->at + res->total;
    if (next >= r->size)
        next = 0;
    NRING_BARRIER();
    r->head = next;
}

/* Consumer: the oldest record (1, its fields), or 0 when empty. Skips
 * WRAP markers and an end too short for a header. */
static inline int nring_peek(struct nring *r, uint8_t *type, uint8_t *gen, uint16_t *len,
                             uint16_t *seq, const uint8_t **payload)
{
    uint32_t t = r->tail, h;
    for (;;) {
        h = r->head;
        NRING_BARRIER();
        if (t == h)
            return 0;
        if (r->size - t < NRING_HDR || r->buf[t] == NRING_WRAP) {
            t = 0;
            r->tail = 0;
            continue;
        }
        break;
    }
    {
        const uint8_t *p = r->buf + t;
        *type = p[0];
        *gen = p[1];
        *len = (uint16_t) (p[2] | p[3] << 8);
        *seq = (uint16_t) (p[4] | p[5] << 8);
        *payload = p + NRING_HDR;
    }
    return 1;
}

/* Consumer: drops the record nring_peek() returned. */
static inline void nring_pop(struct nring *r, uint16_t len)
{
    uint32_t t = r->tail + nring_total(len);
    if (t >= r->size)
        t = 0;
    NRING_BARRIER();
    r->tail = t;
}

static inline int nring_empty(const struct nring *r)
{
    uint32_t t = r->tail, h = r->head;
    if (t == h)
        return 1;
    /* a WRAP marker or a short end with nothing after it */
    if ((r->size - t < NRING_HDR || r->buf[t] == NRING_WRAP) && h == 0)
        return 1;
    return 0;
}

/* Bytes in use, for the diagnostics (approximate while the producer works). */
static inline uint32_t nring_used(const struct nring *r)
{
    uint32_t t = r->tail, h = r->head;
    return h >= t ? h - t : r->size - t + h;
}

#endif
