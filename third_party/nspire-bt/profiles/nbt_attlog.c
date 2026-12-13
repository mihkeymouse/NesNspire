/* nspire-bt profiles: the record of the player's attempts (r19-le).
 *
 * The port's log keeps its first lines and its latest; a long session's
 * middle (where the player tried a pad, a pairing) scrolls out of it. Each
 * connect or pairing the player asks for gets an entry here instead, kept
 * whole for the last NATTLOG attempts: what was asked, the device as the list
 * had it (Classic or LE, its type, how it was found, its signal, its name),
 * each stage it reached with its time since the ask, and its end (connected,
 * failed, refused, not a controller, stopped) with the code. gpSP writes it
 * with the exit's log (nspire_bt_attempt_text). The automatic reconnects are
 * counted, not kept (one every 20 s would push the player's out). */
#include <stdio.h>
#include <string.h>
#include "btstack.h"
#include "nbt_internal.h"

#define NATTLOG 40
#define NSTAGE 14

struct att_entry {
    uint8_t addr[6], le, type, found, n_st, result, used;
    int8_t rssi;
    int16_t err;
    uint32_t t0;
    char name[28];
    struct { uint8_t code; uint16_t dt; } st[NSTAGE];   /* dt: 10 ms units since the ask */
};
static struct att_entry ents[NATTLOG];
static unsigned n_ent, next_ent;
static uint32_t n_auto_ok, n_auto_fail;

static const char *const stage_words[] = {
    "", "asked", "waits its turn", "its turn", "paging", "LE connecting", "link up", "pairing (SSP)",
    "pairing (PIN)", "LE pairing", "paired", "encrypted", "pairing failed", "stale key dropped", "paired again",
    "its services read", "probed", "a pad", "audio", "search stopped for it", "repeated",
    "listening for its call", "it called in", "tried once more",
    "the dongle restarted for it"
};
static const char *const result_words[] = {
    "running", "connected", "failed", "refused", "not a controller or headphones", "stopped"
};
static const char *const found_words[] = { "not in the list", "found by inquiry", "found by LE scan",
                                           "paired before", "both inquiry and LE scan" };

static struct att_entry *open_for(const uint8_t *addr)
{
    unsigned k;
    for (k = 0; k < n_ent; k++) {
        struct att_entry *e = &ents[(next_ent + NATTLOG - 1 - k) % NATTLOG];
        if (e->used && e->result == NBT_AR_RUNNING && !memcmp(e->addr, addr, 6))
            return e;
    }
    return NULL;
}

void nbt_att_begin(const uint8_t *addr, int le, int type, int found, int rssi, const char *name)
{
    struct att_entry *e = open_for(addr);
    if (e) {                                /* (asked again while it runs: one entry) */
        nbt_att_stage(addr, NBT_AS_REPEATED);
        return;
    }
    e = &ents[next_ent];
    next_ent = (next_ent + 1) % NATTLOG;
    if (n_ent < NATTLOG)
        n_ent++;
    memset(e, 0, sizeof *e);
    e->used = 1;
    memcpy(e->addr, addr, 6);
    e->le = (uint8_t) le;
    e->type = (uint8_t) type;
    e->found = (uint8_t) found;
    e->rssi = (int8_t) rssi;
    e->t0 = nbt_now();
    snprintf(e->name, sizeof e->name, "%s", name ? name : "");
    nbt_att_stage(addr, NBT_AS_ASKED);
}

void nbt_att_stage(const uint8_t *addr, int stage)
{
    struct att_entry *e = addr ? open_for(addr) : NULL;
    uint32_t dt;
    if (!e)
        return;
    if (e->n_st && e->st[e->n_st - 1].code == stage)
        return;                             /* (said once) */
    if (e->n_st == NSTAGE)
        e->n_st--;                          /* (the last slot keeps the latest) */
    dt = (nbt_now() - e->t0) / 10u;
    e->st[e->n_st].code = (uint8_t) stage;
    e->st[e->n_st].dt = (uint16_t) (dt > 0xFFFF ? 0xFFFF : dt);
    e->n_st++;
}

int nbt_att_end(const uint8_t *addr, int result, int err)
{
    struct att_entry *e = addr ? open_for(addr) : NULL;
    if (!e)
        return 0;
    nbt_att_stage(addr, 0);                 /* (its end's time: stage 0, printed as the end) */
    e->result = (uint8_t) result;
    e->err = (int16_t) err;
    return 1;
}

void nbt_att_auto(int ok)
{
    if (ok)
        n_auto_ok++;
    else
        n_auto_fail++;
}

int nspire_bt_attempt_count(void)
{
    return (int) n_ent;
}

/* attempt i (0 the oldest kept) as one line; 0 when there is none */
int nspire_bt_attempt_text(int i, char *buf, unsigned size)
{
    const struct att_entry *e;
    unsigned k, n;
    if (i < 0 || (unsigned) i >= n_ent || !buf || size < 2)
        return 0;
    e = &ents[(next_ent + NATTLOG - n_ent + (unsigned) i) % NATTLOG];
    n = (unsigned) snprintf(buf, size, "attempt at %lu.%01lu s %s %s %s \"%s\" (%s, %d dBm):",
                            (unsigned long) (e->t0 / 1000), (unsigned long) (e->t0 % 1000 / 100),
                            bd_addr_to_str(e->addr), e->le ? "LE" : "Classic", nspire_bt_type_name(e->type),
                            e->name, found_words[e->found < 5 ? e->found : 0], e->rssi);
    for (k = 0; k < e->n_st && n < size; k++) {
        unsigned c = e->st[k].code, dt = e->st[k].dt;
        const char *w = c == 0 ? result_words[e->result < 6 ? e->result : 0] :
                        c < sizeof stage_words / sizeof stage_words[0] ? stage_words[c] : "?";
        n += (unsigned) snprintf(buf + n, size - n, "%s %s +%u.%02u s", k ? "," : "", w, dt / 100, dt % 100);
        if (c == 0 && e->err && n < size)
            n += (unsigned) snprintf(buf + n, size - n, " (0x%02X)", (unsigned) e->err & 0xFFFF);
    }
    if (e->result == NBT_AR_RUNNING && n < size)
        n += (unsigned) snprintf(buf + n, size - n, "%s", " ... (still running)");
    return (int) (n < size ? n : size - 1);
}

int nbt_att_diag(char *buf, unsigned size)
{
    int n = snprintf(buf, size, "attempts kept=%u reconnects ok=%lu failed=%lu\n", n_ent,
                     (unsigned long) n_auto_ok, (unsigned long) n_auto_fail);
    return n < 0 ? 0 : n;
}
