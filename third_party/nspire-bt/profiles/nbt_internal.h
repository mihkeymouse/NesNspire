/* nspire-bt profiles: internal interfaces between the pure parts (report
 * decoders, the audio pipeline, CRC, class-of-device rules: no BTstack
 * state, unit-tested on the PC with no radio) and the BTstack glue
 * (nbt_core.c GAP/manager, nbt_hid.c HID host, nbt_a2dp.c A2DP/AVRCP).
 *
 * All of it runs in one task (gpSP's main loop, inside nspire_bt_poll()):
 * no locks. */
#ifndef NBT_INTERNAL_H
#define NBT_INTERNAL_H

#include <setjmp.h>
#include <stdint.h>
#include <stddef.h>
#include "nspire_bt.h"

#define NBT_STATIC_ASSERT(c, tag) typedef char nbt_sa_##tag[(c) ? 1 : -1]

/* The profiles' log lines go to the port's log (bt_port.h; gpsp_bt.txt.tns
 * at exit; the tests have a stub). Short lines (the port keeps ~100 chars),
 * every step once, repeating things rate-limited. */
#ifndef NBT_NO_LOG
#define NBT_LOG(...) bt_port_log(__VA_ARGS__)
#else
#define NBT_LOG(...) ((void) 0)     /* (-DNBT_NO_LOG: the size without the log lines) */
#endif

/* A public call that reaches BTstack runs under the port's guard
 * (bt_port.h bt_port_guard_push): a BTstack assert inside it comes back
 * here (the port has given the dongle up and BTstack is not called again
 * this run), the profiles go FAILED (nbt_dead) and the call does `fail`.
 *   int r; NBT_GUARDED(r = connect_(addr), return NSPIRE_BT_ESTATE); return r; */
void nbt_dead(void);
#define NBT_GUARDED(body, fail) do { \
        jmp_buf nbt_jb_; \
        jmp_buf *nbt_prev_; \
        if (bt_port_dead()) { nbt_dead(); fail; } \
        nbt_prev_ = bt_port_guard_push(&nbt_jb_); \
        if (setjmp(nbt_jb_)) { bt_port_guard_pop(nbt_prev_); nbt_dead(); fail; } \
        body; \
        bt_port_guard_pop(nbt_prev_); \
    } while (0)

/* ---- small pure helpers (nbt_util.c) ------------------------------------ */

/* CRC-32 (IEEE 802.3, reflected, init ~0, final ~), as Linux crc32_le with
 * the seed byte the PlayStation pads put in front: ~crc32_le(crc32_le(~0,
 * &seed, 1), data, len) (hid-playstation.c ps_check_crc32 :743-751, output
 * :2365-2383). Seeds: 0xA1 input, 0xA2 output, 0xA3 feature: the BT HID
 * transaction header byte the report travelled behind. */
uint32_t nbt_crc32(uint32_t crc, const uint8_t *p, unsigned n);  /* raw, crc = running ~value */
uint32_t nbt_ps_crc(uint8_t seed, const uint8_t *report, unsigned len);
void     nbt_put_le32(uint8_t *p, uint32_t v);
uint32_t nbt_get_le32(const uint8_t *p);

/* Class of device -> NSPIRE_BT_DEV_* (Assigned Numbers, Baseband: major
 * class bits 12-8, minor bits 7-2, service bits 23-13). name may be NULL;
 * it settles a COD that says nothing (0, or "uncategorized"). */
int nbt_cod_type(uint32_t cod, const char *name);
/* By name alone ("Pro Controller", "WH-1000XM4"); UNKNOWN when it says nothing. */
int nbt_name_type(const char *name);
/* LE: GAP appearance (0 = none), a HID service UUID (0x1812) advertised, name. */
int nbt_le_type(uint16_t appearance, int has_hid, const char *name);
/* NSPIRE_BT_KIND_* (r19-bt: the page's word): from the class of device, or
 * the LE appearance and HID service; NONE, then the type's word if usable */
int nbt_cod_kind(uint32_t cod, int type);
int nbt_le_kind(uint16_t appearance, int has_hid, int type);

/* Normalisation helpers, copied from nspire-usbpad src/usbpad_core.c
 * (same owner; 7548741) so a Bluetooth pad reads exactly like a USB one. */
int8_t   nbt_axis_u8(uint8_t v);                 /* 0..255, centre 0x80 -> -127..127 */
int8_t   nbt_axis_s16(int32_t v);                /* -32768..32767 -> -127..127 */
int8_t   nbt_axis_range(int32_t v, int32_t min, int32_t max);
uint8_t  nbt_trigger_range(int32_t v, int32_t min, int32_t max);
uint32_t nbt_hat_bits(int dir);                  /* 0..7 = N..NW, else 0 */

/* A pad's decoded input before thresholds: usbpad_internal.h's struct
 * usbpad_input, field for field. */
struct nbt_input {
    uint32_t buttons;           /* USBPAD_*, hat mapped, L2/R2 only for digital triggers */
    uint32_t raw;
    int8_t   lx, ly, rx, ry;    /* -127..127, +y down */
    uint8_t  lt, rt;            /* 0..255 */
};

/* struct nbt_input -> struct usbpad_state, the usbpad core's publish():
 * left stick -> D-pad and triggers -> L2/R2 with on/off hysteresis. held
 * keeps the hysteresis bits between calls (zero it for a new pad). */
struct nbt_publish_held { uint32_t stick, trig; };
void nbt_publish(const struct nbt_input *in, const struct usbpad_config *cfg,
                 struct nbt_publish_held *held, struct usbpad_state *out);

/* ---- generic HID pads (nbt_hidgen.c): a layout compiled once from the
 * report descriptor with BTstack's btstack_hid_parser usage iterator, then
 * a cheap bit-field decode per report (BTstack's report iterator re-walks
 * the descriptor for every report: too slow at 250 reports a second on an
 * ARM9). Mapping policy as nspire-usbpad src/class_hid.c. */
#define NBT_HID_MAXF 48
struct nbt_hid_field {
    int32_t  lmin, lmax;
    uint16_t usage_page, usage;
    uint16_t bitpos;            /* after the report id byte */
    uint8_t  size, rid;         /* rid 0 = no report ids */
    uint8_t  role, target;
};
struct nbt_hid_layout {
    uint8_t nf, numbered, armed, pad;  /* pad: a Joystick/Gamepad/Multi-axis collection was found */
    uint8_t buttons_style;             /* NBT_BTN_* button-number table */
    struct nbt_hid_field f[NBT_HID_MAXF];
};
enum { NBT_BTN_DEFAULT, NBT_BTN_8BITDO, NBT_BTN_XBOX };
int nbt_hid_layout_has(const struct nbt_hid_layout *L, uint16_t page, uint16_t usage);
/* 0 = a pad layout with controls, <0 = not a pad / nothing usable. */
int nbt_hid_layout_build(struct nbt_hid_layout *L, const uint8_t *desc, unsigned len, int buttons_style);
/* r = report from its id byte (or the data if the descriptor has no ids).
 * 1 = an input report of the pad, 0 = another report. */
int nbt_hid_layout_decode(struct nbt_hid_layout *L, const uint8_t *r, unsigned len, struct nbt_input *in);
/* Input report ids the descriptor declares (bit i of ids[i / 32]). */
void nbt_hid_input_ids(const uint8_t *desc, unsigned len, uint32_t ids[8]);
#define NBT_HAS_ID(ids, i) (((ids)[(i) >> 5] >> ((i) & 31)) & 1u)

/* ---- pad drivers (nbt_pad.c): pure, I/O through nbt_pad_io ----------- */

enum { NBT_PROTO_GENERIC, NBT_PROTO_DS4, NBT_PROTO_DS, NBT_PROTO_SWITCH };

struct nbt_pad_io {
    void *ctx;
    /* An output report on the HID interrupt channel: r[0] is the report id.
     * The glue copies it. 0 = queued, < 0 = busy now (try again next tick). */
    int (*output)(void *ctx, const uint8_t *r, unsigned len);
    /* GET_REPORT(Feature, id) on the control channel; the answer comes back
     * through nbt_pad_feature(). 0 = sent, < 0 = busy. */
    int (*get_feature)(void *ctx, uint8_t id);
};

struct nbt_pad {
    uint8_t  proto, kind;           /* NBT_PROTO_*, USBPAD_KIND_* */
    uint8_t  edge;                  /* DualSense Edge: paddles / Fn in raw */
    uint8_t  step, tries;
    uint8_t  asked;                 /* a GET_REPORT is out (since ask_at) */
    uint8_t  stale;                 /* released: a streaming pad went quiet */
    uint8_t  noted;                 /* log once: bit 0 refused, bit 1 first report */
    uint16_t fw;                    /* DualSense update version (feature 0x20), 0 unknown */
    uint8_t  player;                /* lights to show, 1..4 (0 = none) */
    uint8_t  shown;                 /* player the lights show now (0 = not set) */
    uint8_t  strong, weak;          /* rumble wanted */
    uint8_t  sent_strong, sent_weak;
    uint8_t  seq;                   /* DualSense output seq / Switch packet number */
    uint8_t  full;                  /* the full report (DS4 0x11, DS 0x31, Switch 0x30) seen */
    uint8_t  ds4_poll_ms;           /* DS4 BT report interval asked for */
    uint16_t vid, pid;
    uint32_t step_at, out_at, ask_at, in_at;   /* ms */
    uint32_t reports, crc_errors, other, feature_replies, outputs, stalls;
    struct nbt_input in;
    struct nbt_hid_layout hid;      /* generic only */
};

/* The family from the pad's ids (0 = unknown), its report descriptor and its
 * name; DS4 / DualSense / Switch Pro (8BitDo in Switch mode is one) by any
 * of them, else generic. */
int  nbt_pad_detect(uint16_t vid, uint16_t pid, const uint8_t *desc, unsigned desc_len,
                    const char *name, uint8_t *edge);
/* 0, or < 0 for a generic pad whose descriptor holds nothing usable. */
int  nbt_pad_init(struct nbt_pad *p, int proto, uint8_t edge, uint16_t vid, uint16_t pid,
                  const uint8_t *desc, unsigned desc_len, const char *name);
/* One input report from its id byte (BTstack's 0xA1 header taken off).
 * 1 = input decoded into p->in, 0 = not input (a reply, unknown, bad CRC). */
int  nbt_pad_input(struct nbt_pad *p, const uint8_t *r, unsigned len, uint32_t now_ms);
/* The answer to io->get_feature (status 0 = data, else the HID handshake
 * error); r from the report id. */
void nbt_pad_feature(struct nbt_pad *p, int status, const uint8_t *r, unsigned len, uint32_t now_ms);
/* Every poll: set-up steps, retries, lights and rumble; a streaming pad
 * (full reports) silent for NBT_STALE_MS is released. 1 = p->in changed
 * (publish it). */
#define NBT_STALE_MS 300
int  nbt_pad_tick(struct nbt_pad *p, uint32_t now_ms, const struct nbt_pad_io *io);
/* What the pad is doing, for the log: "DualSense: full report, 1234 reports". */
int  nbt_pad_detail(const struct nbt_pad *p, char *buf, unsigned size);

/* Output report builders (also what the tests check byte for byte). */
unsigned nbt_ds4_output(uint8_t out[78], uint8_t poll_ms, uint8_t strong, uint8_t weak,
                        const uint8_t rgb[3]);
#define NBT_DS_RESET 1              /* nbt_ds_output flags: the lightbar set-up "light out" only */
#define NBT_DS_V2    2              /* rumble as vibration v2 (firmware 2.21+, the Edge) */
unsigned nbt_ds_output(uint8_t out[78], uint8_t seq, int flags, uint8_t strong, uint8_t weak,
                       uint8_t player_leds, const uint8_t rgb[3]);
unsigned nbt_switch_subcmd(uint8_t out[49], uint8_t pnum, uint8_t subcmd, const uint8_t *args, unsigned nargs);

/* ---- audio pipeline (nbt_audio.c): pure, virtual-time testable -------- */

#ifndef NBT_RING_FRAMES
#define NBT_RING_FRAMES 16384u      /* power of two: 0.37 s at 44.1 kHz */
#endif

struct nbt_resampler {              /* linear, Q16 phase: nspire-usbaudio pcm.c's */
    uint32_t step, phase;
    int16_t  prev[2], cur[2];
    uint8_t  primed;
};
void     nbt_rs_init(struct nbt_resampler *r, uint32_t in_rate, uint32_t out_rate);

#define NBT_RC_ONE 65536
#define NBT_RC_WIN 32
#define NBT_FADE   64               /* frames of a fade in / out (1.5 ms at 44.1 kHz) */
struct nbt_audio {
    /* configuration */
    uint32_t in_rate, out_rate;
    uint32_t target_frames;         /* ring fill the rate control holds */
    uint32_t lead_frames;           /* sent ahead of the media clock */
    uint32_t lead_extra;            /* of it, a media packet's frames (full packets only: nbt_a2dp.c) */
    uint16_t volume;                /* 0..256 */
    uint8_t  channels;              /* the link's: 1 or 2 */
    /* producer side */
    int      mode;                  /* 0 pause, 1 normal, 2 fast forward */
    struct nbt_resampler rs;
    uint32_t base_step;
    int32_t  rc_i;                  /* drift term, Q16 */
    uint32_t rc_speed, rc_game;     /* Q16 */
    uint32_t rc_fill;               /* ring fill averaged, Q4 */
    uint8_t  rc_fill_valid, rc_slow, ff_seeded, rc_hold_high;
    uint16_t rc_hold;
    uint32_t win_t[NBT_RC_WIN], win_f[NBT_RC_WIN];  /* (ms, input frames so far) per write */
    uint32_t win_n, in_total;
    /* ring of output-rate stereo frames */
    int16_t  ring[NBT_RING_FRAMES * 2] __attribute__((aligned(4)));   /* (a frame is a word) */
    uint32_t wr, rd;
    /* consumer side */
    uint8_t  playing;               /* 0 = priming (silence until the target fill) */
    uint16_t fade_in;               /* frames of fade-in left (consumer) */
    uint16_t wfade;                 /* frames of fade-in left after a splice (producer) */
    uint16_t fade_out;              /* frames of fade-out left (consumer, after a stop) */
    uint16_t xfade;                 /* frames of cross-fade left after frames dropped from the head */
    int16_t  xold[NBT_FADE * 2];    /* (its old side: the frames that would have played) */
    int16_t  last[2];               /* the last frame played (fade-out start) */
    /* media clock */
    uint8_t  clock_running;
    uint32_t t0;                    /* ms the media clock started */
    uint64_t sent;                  /* frames produced (or skipped) since t0: 64 bits, never rebased */
    uint32_t skipped;               /* frames dropped as late, in all */
    uint32_t max_backlog;           /* frames due beyond which the backlog is dropped */
    /* counters */
    uint32_t underruns, dropped, late, silent_blocks, trims;
    uint32_t head_dropped;          /* frames dropped from the ring's head (late skips, the bounded trim) */
};
void nbt_audio_init(struct nbt_audio *a, uint32_t in_rate, uint32_t out_rate, uint8_t channels,
                    unsigned latency_ms);
void nbt_audio_set_latency(struct nbt_audio *a, unsigned latency_ms);
void nbt_audio_reset(struct nbt_audio *a);              /* empty ring, priming */
void nbt_audio_set_mode(struct nbt_audio *a, int mode);  /* nspire_bt_audio_frame_begin */
/* Producer: the game's frames at in_rate at time now_ms (one call a GBA
 * frame: the rate control's measure); returns frames taken. */
unsigned nbt_audio_write(struct nbt_audio *a, const int16_t *lr, unsigned frames, uint32_t now_ms);
/* The same from gpSP's mixer, in place: words L | R << 16 of 12-bit samples
 * in two spans (w2 the part after the mixer's wrap), NSPIRE_BT_MIX_* flags */
unsigned nbt_audio_write_mix(struct nbt_audio *a, uint32_t *w1, unsigned n1, uint32_t *w2, unsigned n2,
                             unsigned flags, uint32_t now_ms);
/* frames sent ahead beyond the latency's lead (a media packet's: nbt_a2dp.c sends only full ones) */
void nbt_audio_set_lead_extra(struct nbt_audio *a, unsigned frames, unsigned latency_ms);
unsigned nbt_audio_ring_used(const struct nbt_audio *a);
/* Media clock: start at now_ms (stream started). */
void nbt_audio_clock_start(struct nbt_audio *a, uint32_t now_ms);
void nbt_audio_clock_stop(struct nbt_audio *a);
/* Blocks of block_frames due now (the media clock plus the lead, minus what
 * was produced). A backlog over max_backlog is dropped (late) and the clock
 * moves on, so a long stall of the caller does not burst. */
unsigned nbt_audio_due_blocks(struct nbt_audio *a, uint32_t now_ms, unsigned block_frames);
/* Consumer: one block of frames for the encoder, interleaved by channels
 * (1: the L/R mean). Underrun: fade to silence, then silence until the ring
 * holds the target again, then fade in. Returns 1 if the block is all
 * silence (the caller may send a cached silent SBC frame). */
int  nbt_audio_pull(struct nbt_audio *a, int16_t *out, unsigned frames);
/* ms in the ring / sent ahead of the clock, at now_ms. */
uint32_t nbt_audio_ring_ms(const struct nbt_audio *a);
uint32_t nbt_audio_ahead_ms(const struct nbt_audio *a, uint32_t now_ms);

/* ---- glue between the BTstack modules (nbt_core.c, nbt_hid.c, nbt_a2dp.c) */

struct nbt_record {                 /* one paired device, in the TLV store */
    uint8_t addr[6];                /* little-endian? no: bd_addr_t order (as printed) */
    uint8_t type, kind, last, valid;
    char    name[32];
};

void nbt_post(int type, int player, int kind, int dev_type, const uint8_t *addr,
              const char *name, int err);
uint32_t nbt_now(void);
/* records */
struct nbt_record *nbt_record_find(const uint8_t *addr);
struct nbt_record *nbt_record_add(const uint8_t *addr, int type, const char *name);
void nbt_record_save(struct nbt_record *r);
void nbt_mark_dirty(void);
const char *nbt_name_for(const uint8_t *addr);   /* record / scan list / "" */
int  nbt_type_for(const uint8_t *addr);
/* A connect that failed: CONNECT_FAILED for an asked one; an automatic
 * reconnect's, or a stopped one's, only in the log. Ends its attempt. */
void nbt_note_connect_failed(const uint8_t *addr, int status);
/* r19-bt: the links of an attempt given up on (a stop, a watchdog) let go
 * honestly (nbt_core.c "attempts"): a page to addr cancelled, a link it
 * brought up dropped, and, unless keep_key, a link key it made dropped
 * (with its record); nothing else starts until BTstack has let go. */
void nbt_stop_links(const uint8_t *addr, int keep_key);
/* 1 while addr's links are being let go and it has not called by itself:
 * whatever comes up for it is closed again */
int  nbt_stopping(const uint8_t *addr);

/* nbt_attlog.c (r19-le): the player's attempts, kept whole for the exit's
 * log. found: 0 not in the list, 1 inquiry, 2 LE scan, 3 a paired record,
 * 4 both. A stage said twice in a row is kept once; stage 0 is the end. */
enum { NBT_AS_ASKED = 1, NBT_AS_WAITS, NBT_AS_TURN, NBT_AS_PAGING, NBT_AS_LE_CONNECTING, NBT_AS_LINK_UP,
       NBT_AS_PAIRING_SSP, NBT_AS_PAIRING_PIN, NBT_AS_PAIRING_LE, NBT_AS_PAIRED, NBT_AS_ENCRYPTED,
       NBT_AS_PAIR_FAILED, NBT_AS_KEY_DROPPED, NBT_AS_PAIR_AGAIN, NBT_AS_SERVICE, NBT_AS_PROBE, NBT_AS_PAD,
       NBT_AS_AUDIO, NBT_AS_SCAN_STOPPED, NBT_AS_REPEATED,
       /* (2026-12-04) a paired Classic pad listened for (its own call), it called in; a failure tried once more */
       NBT_AS_LISTENING, NBT_AS_CALLED_IN, NBT_AS_TRIED_AGAIN,
       /* (2026-12-05) the dongle restarted for it (its LE initiator stuck: nbt_note_le_wedged) */
       NBT_AS_RESTARTED };
enum { NBT_AR_RUNNING, NBT_AR_CONNECTED, NBT_AR_FAILED, NBT_AR_REFUSED, NBT_AR_NOT_SUPPORTED, NBT_AR_STOPPED };
void nbt_att_begin(const uint8_t *addr, int le, int type, int found, int rssi, const char *name);
void nbt_att_stage(const uint8_t *addr, int stage);
int  nbt_att_end(const uint8_t *addr, int result, int err);   /* 1: the player's attempt ended */
void nbt_att_auto(int ok);
int  nbt_att_diag(char *buf, unsigned size);

/* nbt_core.c */
void nbt_set_last_headphones(const uint8_t *addr, const char *name);
void nbt_record_pad(const uint8_t *addr, int kind, const char *name, int le, int addr_type);
/* LE auto-connect of the bonded BLE pads (a whitelist connect at a low duty
 * cycle): on = an explicit LE connect is about to start (auto-connect
 * stopped, the normal scan), off = it ended without an LE connection event
 * (refused). Every LE connection event and every disconnection re-arms it
 * for the bonded pads not connected (nbt_le_rearm). */
void nbt_gap_reset_discovery(void);
#define NBT_PAGE_TIMEOUT 0x3000          /* (2026-12-05) 7.68 s, in 0.625 ms slots (nbt_core.c's start) */
int nbt_classic_page_out(void);
/* (2026-12-05, nbt_core.c) the dongle refused the player's LE connect after our cancels too (a connect of its own
 * stuck in it): 1 if the dongle is restarted for it and the connect resumes after (it is not failed), else 0 */
int nbt_note_le_wedged(const uint8_t *addr);         /* (port/nbt_hci_stack.c) a Classic page sent, its end to come */
#ifdef NBT_LE_CONNECT
/* (2026-12-05, port/nbt_hci_stack.c) one LE Create Connection at a time: a direct connect waits ("parked") for
 * the controller's connect or cancel under way; after a refusal 0x0C one cancelled first */
uint8_t nbt_gap_connect_le(const uint8_t *addr, int addr_type);
uint8_t nbt_gap_connect_le_after_refusal(const uint8_t *addr, int addr_type);
uint8_t nbt_gap_connect_cancel_le(void);
int nbt_gap_le_parked(void);
void nbt_le_cancel_answered(uint8_t status);
int nbt_le_park_tick(void);
#endif
void nbt_pad_request_name(const uint8_t *addr);
void nbt_le_direct(const uint8_t *addr);
void nbt_le_rearm(void);
/* (r19-le) a bonded LE pad that came back by itself and could not be
 * secured (no key for this host on it, or its link dropped before it was
 * encrypted, LE_AUTO_TRIES times in a row): held, off the white list, until
 * the player asks for it (no connect, refuse, connect, ... for as long as it
 * advertises); nbt_le_auto_ok: it was secured, the count starts again */
#define LE_AUTO_TRIES 3
void nbt_le_auto_failed(const uint8_t *addr, int at_once);
void nbt_le_auto_ok(const uint8_t *addr);
void nbt_le_key_rejected(const uint8_t *addr);

/* nbt_hid.c: Classic HID host and HID over GATT */
void nbt_hid_setup(void);
void nbt_hid_teardown(void);
void nbt_hid_reset(void);                 /* all slots empty (power off) */
void nbt_hid_tick(uint32_t now);
int  nbt_hid_connect(const uint8_t *addr);
int  nbt_hid_disconnect(const uint8_t *addr);
void nbt_hid_disconnect_all(void);
int  nbt_hid_streaming(void);            /* a pad streaming its reports is connected */
int  nbt_hid_connected(const uint8_t *addr);
int  nbt_hid_busy(const uint8_t *addr);         /* a connection (connecting, live, leaving); NULL: any */
int  nbt_hid_attempting(const uint8_t *addr);   /* an outgoing connect not live yet; NULL: any */
int  nbt_hid_stop(const uint8_t *addr);         /* that connect given up on, quietly: 1 if there was one */
int  nbt_hid_letting_go(const uint8_t *addr);   /* a stopped one hid_host still holds */
void nbt_hid_pad_name_known(const uint8_t *addr, const char *name);
void nbt_hid_acl_closed(uint16_t con_handle, int reason);
int nbt_note_page_stuck(const uint8_t *addr);   /* (2026-12-04) our Classic page that ended in nothing: 1 paged once more */
void nbt_hid_link_up(const uint8_t *addr);   /* (2026-12-02) our Classic connect's ACL up: its READY_MS from here */
/* probe: a device not known to be a pad: its HID service looked for before any pairing */
int  nbt_hid_le_connect(const uint8_t *addr, int addr_type, int probe);
/* what an LE device turned out to be when connected (its scan entry's type, kind) */
void nbt_le_seen_as(const uint8_t *addr, int type);
void nbt_hid_le_connected(const uint8_t *addr, int addr_type, uint16_t con_handle, int status);
void nbt_hid_le_security(uint16_t con_handle, int status, int paired);
void nbt_hid_le_refused(int status);      /* the dongle refused the LE connect under way */
int  nbt_hid_diag(char *buf, unsigned size);
const struct usbpad_state *nbt_hid_state(int slot);
/* (r19-lat) nspire_bt_poll_input: the reports waiting in the port decoded on
 * copies (the count of reports decoded); the slot's state with them until
 * nbt_hid_ahead_clear() (each poll), else nbt_hid_state(slot) */
int  nbt_hid_ahead(void);
void nbt_hid_ahead_clear(void);
const struct usbpad_state *nbt_hid_state_ahead(int slot);
const char *nbt_hid_name(int slot);
int  nbt_hid_count(void);
void nbt_hid_qos_answer(uint16_t handle, int status, uint8_t service, uint32_t latency_us);
void nbt_hid_mode_change(uint16_t handle, int status, uint8_t mode, uint16_t slots);
int  nbt_hid_set_player(int slot, int player);
int  nbt_hid_rumble(int slot, uint8_t strong, uint8_t weak);
void nbt_hid_set_config(const struct usbpad_config *cfg);

/* nbt_a2dp.c: A2DP source, SBC, AVRCP */
void nbt_a2dp_setup(void);
void nbt_a2dp_teardown(void);
void nbt_a2dp_reset(void);
void nbt_a2dp_tick(uint32_t now);
int  nbt_a2dp_connect(const uint8_t *addr);
int  nbt_a2dp_disconnect(const uint8_t *addr);
void nbt_a2dp_disconnect_all(void);
int  nbt_a2dp_connected(const uint8_t *addr);   /* NULL: any */
int  nbt_a2dp_streaming(void);
int  nbt_a2dp_busy(void);
int  nbt_a2dp_attempting(const uint8_t *addr);  /* our connect, not streaming yet; NULL: any */
int  nbt_a2dp_stop(const uint8_t *addr);        /* that connect given up on, quietly: 1 if there was one */
const char *nbt_a2dp_name(void);
int  nbt_a2dp_diag(char *buf, unsigned size);

#endif
