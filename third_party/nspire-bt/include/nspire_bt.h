/* nspire-bt: Bluetooth pads and headphones for gpSP on the TI-Nspire CX / CX II,
 * through a USB Bluetooth dongle (BTstack v1.8.3 underneath).
 *
 * The gpSP-facing API. Modelled on the two USB drivers gpSP already glues:
 * nspire-usbpad (pads: usbpad.h's state, kinds and buttons, so gpSP's
 * mapping and Controller page take a Bluetooth pad unchanged) and
 * nspire-usbaudio (sound: the game's mixed samples at gpSP's rate, with
 * pause / normal / fast-forward modes like nspire_audio_frame_begin).
 *
 * Everything runs in the caller's task (gpSP's main loop): BTstack's run
 * loop only advances inside nspire_bt_poll() (and the waits of
 * nspire_bt_stop_within()). Nothing here blocks.
 *
 *   nspire_bt_start(&cfg);                   once (or when the user turns it on):
 *                                            the port (bt_port.h) with gpSP's clock,
 *                                            OS sleep, folder and log hook
 *   each frame:
 *     nspire_bt_poll();                      run BTstack: HCI, pads, audio packets;
 *                                            its WANT_IRQ / WANT_TASK bits: the OS's
 *                                            time gpSP gives in its waits
 *     while (nspire_bt_next_event(&ev)) ...  toasts: nspire_bt_event_text()
 *     nspire_bt_pad(0)->buttons              like usbpad_state(0)
 *     nspire_bt_audio_frame_begin(mode); ... nspire_bt_audio_write(pcm, n);
 *   nspire_bt_flush(); nspire_bt_stop_within(1500);   before exit (< 0: stay loaded)
 *
 * Pads: up to NSPIRE_BT_PADS at once. A paired pad that is turned on
 * connects by itself (the dongle stays connectable while Bluetooth is on).
 * Headphones: the last ones used are connected when Bluetooth starts, and
 * whenever they turn on while Bluetooth is on (they page us, or we retry).
 *
 * Storage: link keys and this library's own records (name, kind, the last
 * headphones) live in the port's TLV store, which is written to its file
 * only by an explicit flush: nspire_bt_poll() returns NSPIRE_BT_WANT_FLUSH
 * after a pairing or a forget; call nspire_bt_flush() when a file write
 * suits (a menu, or before the exit's stop: nspire_bt_stop_within() writes
 * no file).
 *
 * A BTstack assert (an internal check that failed) never hangs: the port
 * gives the dongle up (bt_port.h: bt_port_dead()), the call it happened in
 * returns (NSPIRE_BT_ESTATE, or 0 from a poll), the state is FAILED with
 * one NSPIRE_BT_EV_FAILED (NSPIRE_BT_EPORT), and every call after it does
 * nothing (a start: NSPIRE_BT_EPORT) until the program is run again. An
 * assert outside the library's calls goes to the config's fatal hook.
 */
#ifndef NSPIRE_BT_H
#define NSPIRE_BT_H

#include <stdint.h>
#include "usbpad.h"         /* struct usbpad_state, USBPAD_KIND_*, button bits */
#include "bt_port.h"        /* bt_port_config_t, the port's state and log */

#ifdef __cplusplus
extern "C" {
#endif

/* 2 (r19-bt): nspire_bt_cancel(), struct nspire_bt_device's attempt and
 * held, one connect or pairing at a time (see nspire_bt_connect). */
/* 4: the attempts' record and a search that waits (r19-le); nspire_bt_poll_input(), nspire_bt_pad_ahead()
 * (r19-lat). */
#define NSPIRE_BT_API_LEVEL 5
#define NSPIRE_BT_PADS      2

/* Errors (negative returns). */
enum {
    NSPIRE_BT_OK       =  0,
    NSPIRE_BT_ENOPORT  = -1,    /* no config (nspire_bt_start(NULL) before any start) */
    NSPIRE_BT_EPORT    = -2,    /* the port could not start (the OS's USB: bt_port_problem()) */
    NSPIRE_BT_ESTATE   = -3,    /* not now (off, stopping, already doing it) */
    NSPIRE_BT_EINVAL   = -4,
    NSPIRE_BT_ENOMEM   = -5,    /* no free slot (3rd pad, list full) */
    NSPIRE_BT_ENOTFOUND= -6,    /* no such device */
    NSPIRE_BT_ETIMEDOUT= -7,
    NSPIRE_BT_ESTACK   = -8,    /* BTstack refused (its status in the event's err) */
    NSPIRE_BT_ENODONGLE= -9,    /* (an EV_FAILED's err) the dongle was pulled out */
    NSPIRE_BT_ENOTSUP  = -10,   /* not in this build (an LE device: NSPIRE_BT_LE_SCAN_ONLY, NO_LE) */
    NSPIRE_BT_ERESTART = -11    /* (a CONNECT_FAILED's err, API level 3) stopped: BTstack went off under it (the
                                   watchdog's restart, the dongle gone); the device is as it was */
};

/* ---- the platform ------------------------------------------------------------
 * The calculator port (bt_port.h: the dongle's HCI over the OS's USB, the
 * run loop and its time, the chipset and its firmware, the key store, the
 * log) is what nspire_bt_start() starts, with the host's config. On the PC
 * the same API is the host port's (bt_port_host.h: BTstack's libusb
 * transport in pc/, a scripted controller in the tests). The profiles call
 * nothing else of the platform: BTstack's own API and bt_port.h. */

/* ---- life cycle ------------------------------------------------------------ */

enum {
    NSPIRE_BT_OFF = 0,              /* not started, or stopped */
    NSPIRE_BT_STARTING,             /* controller coming up (firmware upload, init) */
    NSPIRE_BT_ON,                   /* working: scan, connect, pads, audio */
    NSPIRE_BT_RADIO_OFF,            /* started, radio turned off (nspire_bt_power(0)) */
    NSPIRE_BT_STOPPING,
    NSPIRE_BT_FAILED,               /* the dongle or the port gave up: nspire_bt_status() */
    NSPIRE_BT_NO_DONGLE             /* started, Bluetooth wanted, no dongle in (yet / any more) */
};

/* Starts the port (bt_port_start(cfg): the USB driver, BTstack's memory,
 * run loop and HCI, the key store), sets the profiles up and asks for
 * Bluetooth (bt_port_power(1)): BTstack powers up whenever a dongle is in
 * (asynchronous: NO_DONGLE / STARTING -> ON, an NSPIRE_BT_EV_ON event
 * follows; a dongle pulled out: NO_DONGLE, an EV_FAILED event, ON again
 * when one comes back). cfg is copied; NULL: the last start's (after a
 * stop). 0 or NSPIRE_BT_E*. Idempotent while running. */
int  nspire_bt_start(const bt_port_config_t *cfg);
/* Radio on/off while started (the user's "Bluetooth: Off"): off drops every
 * connection and powers BTstack off (bt_port_power(0): the dongle stays
 * attached), keeps the pairings; on powers up again and reconnects the
 * headphones. 0 or NSPIRE_BT_ESTATE. */
int  nspire_bt_power(int on);
/* Disconnects everything politely (a third of ms at most, and ms/5 polls
 * with the config's sleep_tick between them; skipped under 600 ms, after a
 * failed or slow HCI command, or once given up: the links then just end
 * with the dongle's power), then the port's stop in what is left
 * (bt_port_stop_within: BTstack off, the USB pipes closed, the driver
 * retired; no file written: nspire_bt_flush() first). Returns the port's verdict: 0 clean, 1 done
 * with some USB memory left to the OS (safe to exit), -1 a USB callback was
 * still inside the OS (the program must stay loaded while
 * nspire_bt_stop_pending(): gpSP restarts the calculator). */
int  nspire_bt_stop_within(unsigned ms);
int  nspire_bt_stop_pending(void);
void nspire_bt_stop(void);          /* = nspire_bt_stop_within(500) */
int  nspire_bt_state(void);         /* NSPIRE_BT_OFF.. */

/* nspire_bt_poll() result bits. */
#define NSPIRE_BT_EVENTS     (1 << 0)   /* nspire_bt_next_event() has something */
#define NSPIRE_BT_WANT_FLUSH (1 << 1)   /* pairings changed: nspire_bt_flush() soon */
#define NSPIRE_BT_AUDIO      (1 << 2)   /* headphones stream: write the game's sound */
/* the port's wishes for the OS's time (bt_port_poll's BT_PORT_WANT_*): */
#define NSPIRE_BT_WANT_TASK  (1 << 3)   /* an OS sleep soon (a dongle coming or going) */
#define NSPIRE_BT_WANT_IRQ   (1 << 4)   /* the CPU's interrupts on soon (a dongle is in) */
/* Runs BTstack (bt_port_poll) and the library's own timers; non-blocking.
 * Safe before start and after stop (returns 0). WANT_FLUSH covers the
 * port's key store too (bt_port_flush through nspire_bt_flush). */
int  nspire_bt_poll(void);
/* Writes the key store now (link keys, records: bt_port_flush). A file
 * write: never mid-frame. 0 or < 0. */
int  nspire_bt_flush(void);

/* ---- devices: scan, pair, connect ------------------------------------------
 * The scan lists every device found, Classic (inquiry) and LE (advertising),
 * nothing filtered out: controllers first, then headphones, then the rest,
 * each labelled by type (class of device, LE appearance / HID service, or
 * its name), strongest signal first within a type. A device shows its
 * address until its name is known (remote name request for Classic, the
 * advertising data for LE). */

enum {
    NSPIRE_BT_DEV_UNKNOWN = 0,      /* nothing says what it is (yet): connect probes it */
    NSPIRE_BT_DEV_PAD,              /* gamepad / joystick / HID device that may be one */
    NSPIRE_BT_DEV_HEADPHONES,       /* audio sink: headphones, earbuds, speaker */
    NSPIRE_BT_DEV_OTHER             /* known not to be either (phone, computer, keyboard, ...) */
};

struct nspire_bt_device {
    uint8_t  addr[6];               /* BD_ADDR, most significant byte first (as printed) */
    char     name[32];              /* remote name ("" until known: show the address) */
    uint32_t cod;                   /* class of device (Classic; 0 = unknown / LE) */
    int8_t   rssi;                   /* dBm, scan results only (0 = not given) */
    uint8_t  type;                  /* NSPIRE_BT_DEV_* */
    uint8_t  le;                    /* 1: Bluetooth LE (HID over GATT), 0: Classic */
    uint8_t  addr_type;             /* LE address type (0 public, 1 random) */
    uint8_t  pad_kind;              /* USBPAD_KIND_* once known (a pad that connected), else 0 */
    uint8_t  paired;                /* has a link key / LE bond */
    uint8_t  connected;             /* a pad in a slot, or the headphones in use */
    uint8_t  last;                  /* the last headphones used (connected at start) */
    /* API level 2 */
    uint8_t  attempt;               /* NSPIRE_BT_ATTEMPT_*: a connect or pairing to it under way */
    uint8_t  held;                  /* stopped by nspire_bt_cancel(): no automatic reconnect to it
                                       until nspire_bt_connect() or it connects by itself */
    /* API level 3 */
    uint8_t  kind;                  /* NSPIRE_BT_KIND_*: what it says it is (a word for a list) */
};
/* What a device says it is, as a phone's list shows it: its class of device
 * (Classic), its appearance or its HID service (LE); a pad or headphones by
 * their name, as the type. NONE: nothing says (the list shows no word). */
enum {
    NSPIRE_BT_KIND_NONE = 0,
    NSPIRE_BT_KIND_CONTROLLER,
    NSPIRE_BT_KIND_HEADPHONES,
    NSPIRE_BT_KIND_SPEAKER,
    NSPIRE_BT_KIND_PHONE,
    NSPIRE_BT_KIND_COMPUTER,
    NSPIRE_BT_KIND_TV,
    NSPIRE_BT_KIND_KEYBOARD,
    NSPIRE_BT_KIND_MOUSE
};
#define NSPIRE_BT_ATTEMPT_NONE  0
#define NSPIRE_BT_ATTEMPT_ASKED 1   /* nspire_bt_connect()'s, running or waiting its turn */
#define NSPIRE_BT_ATTEMPT_AUTO  2   /* an automatic reconnect (the last headphones) */

/* Inquiry + LE scan for seconds (1..30); results accumulate in the scan
 * list (cleared at each start of what was not heard in the last 15 s:
 * a search started again soon keeps its lines), Classic names are asked for after the
 * inquiry. Stops by itself; NSPIRE_BT_EV_SCAN_DONE then. 0 or
 * NSPIRE_BT_ESTATE. */
int  nspire_bt_scan_start(unsigned seconds);
void nspire_bt_scan_stop(void);
int  nspire_bt_scanning(void);      /* 1 while inquiring, scanning or asking names */
int  nspire_bt_scan_count(void);
/* Sorted as above; the order may change inside nspire_bt_poll(). */
const struct nspire_bt_device *nspire_bt_scan_result(int i);   /* NULL past the end */
/* "Controller", "Headphones", "Other", "Unknown" (a device list's label). */
const char *nspire_bt_type_name(int type);

/* Pairs if needed and connects anything: a pad through the HID host (a pad
 * the library doesn't know by the generic report-descriptor path), headphones
 * as the A2DP sink, an LE device through HID over GATT. A Classic device of
 * unknown or other type is probed first (SDP: a HID service -> pad, an audio
 * sink -> headphones); one that is neither ends in NSPIRE_BT_EV_NOT_SUPPORTED
 * ("not a controller or headphones"). A pad must be in pairing mode the
 * first time (README: how). Asynchronous: EV_PAD_CONNECTED /
 * EV_AUDIO_CONNECTED, or EV_CONNECT_FAILED / EV_NOT_SUPPORTED.
 * One attempt at a time (API level 2): a connect asked while another runs
 * waits its turn (its device's attempt says ASKED meanwhile); an automatic
 * reconnect under way is stopped first (and tried again later), and none
 * starts while an asked one waits or runs. An automatic reconnect that
 * fails posts nothing (its log line only). It clears the device's hold. */
int  nspire_bt_connect(const uint8_t addr[6]);
int  nspire_bt_disconnect(const uint8_t addr[6]);
/* Stops the connect or pairing to addr under way or waiting (API level 2),
 * asked or automatic, honestly: a page is cancelled (HCI Create Connection
 * Cancel), a link the attempt brought up is dropped, half-open HID / AVDTP
 * / SDP channels go with it, a pairing it made is dropped (link key and
 * record: the device is found again, or paired as it was), and the next
 * attempt starts only once BTstack has let go of the device. The device is
 * held: no automatic reconnect to it until nspire_bt_connect(addr) or it
 * connects by itself. No event (the caller says it). 0, or
 * NSPIRE_BT_ENOTFOUND (nothing under way for it). */
int  nspire_bt_cancel(const uint8_t addr[6]);
/* What this build of the library does (NSPIRE_BT_FEAT_*: its options). */
#define NSPIRE_BT_FEAT_LE_SCAN    (1 << 0)  /* a search lists LE devices */
#define NSPIRE_BT_FEAT_LE_CONNECT (1 << 1)  /* BLE pads (HID over GATT) connect */
#define NSPIRE_BT_FEAT_AVRCP      (1 << 2)  /* the headphones' absolute volume and keys */
unsigned nspire_bt_features(void);
/* (API level 2) Why LE controllers can't connect on this dongle in this run
 * ("the dongle has no Bluetooth LE", "the dongle lacks LE Create Connection"),
 * "" while they can (or the build has no LE connect: nspire_bt_features).
 * Classic devices are not affected. */
const char *nspire_bt_le_problem(void);
/* (API level 3, r19-bt) What the switch waits for: 1 Bluetooth asked on and the dongle's start-up still runs,
 * 2 asked off and not down yet (a start-up under way is finished first, then BTstack halts), 0 neither: a page
 * says STARTING / STOPPING so the player sees why nothing happened yet. */
int nspire_bt_switching(void);
/* (API level 4, r19-le) The player's connects and pairings, kept whole for
 * the exit's log: the last 40, the oldest first, one line each (what was
 * asked, the device as the list had it, each stage reached and its time, the
 * end and its code). Returns the line's length, 0 when there is none. */
int nspire_bt_attempt_count(void);
int nspire_bt_attempt_text(int i, char *buf, unsigned size);
/* (API level 4) A search asked for while one can't start (a connect's link
 * being set up, the last search's end not done, Bluetooth still starting)
 * waits and starts by itself: nspire_bt_scanning() is 1 meanwhile, and this
 * says what it waits for in a few words ("" when it runs or none is asked). */
const char *nspire_bt_scan_waits(void);
/* (API level 5, 2026-12-04) The player's connect to a paired Classic pad
 * (gpSP's link key, not heard by a search just now: not in pairing mode)
 * listens first: such a pad comes back by calling the host itself when its
 * Home button (PS on a PlayStation pad) is pressed, and does not answer a page
 * while it sleeps; and a page, or a search, keeps its call out. For
 * NSPIRE_BT_LISTEN_MS nothing is paged or searched for; its call is taken;
 * then, if it never called, it is paged as before (a pad that answers pages).
 * 1 for the address while the connect waits for its call (a page says what
 * to press), else 0. */
#define NSPIRE_BT_LISTEN_MS 4000u          /* (2026-12-05: was 12 s, "selecting controllers from already paired
                                               list doesn't work"; its call is taken at any time: page scan is on) */
int  nspire_bt_listening(const uint8_t addr[6]);
/* Disconnects and drops the link key and the record. */
int  nspire_bt_forget(const uint8_t addr[6]);
int  nspire_bt_paired_count(void);
const struct nspire_bt_device *nspire_bt_paired(int i);         /* NULL past the end */

/* ---- pads ---------------------------------------------------------------- */

/* Slot 0 or 1. Never NULL: an empty slot reads connected = 0, all released.
 * The same struct gpSP gets from usbpad_state(): buttons (USBPAD_* with the
 * D-pad also from the hat and the left stick, L2/R2 from the triggers past
 * the thresholds), raw, sticks -127..127 (+y down), triggers 0..255, kind
 * (USBPAD_KIND_DS4 / DUALSENSE / SWITCHPRO / HID), vid/pid (the kind's own
 * USB ids for the known pads: 054c:05c4, 054c:0ce6, 057e:2009; 0:0 for a
 * generic one), reports. Changes only inside nspire_bt_poll(). */
const struct usbpad_state *nspire_bt_pad(int slot);
int  nspire_bt_pad_count(void);
/* (API level 4) The pads' input reports that came in since the last poll and
 * wait in the port for the next one (bt_port_rx_acl), decoded now on copies of
 * the pads' decoders, for a host that reads its keys between two polls (gpSP:
 * a game frame's keys just before the frame, its poll in the frame's OS time).
 * Nothing of BTstack runs, nothing is sent, nothing is taken off the port: the
 * next nspire_bt_poll() handles the same packets at the same time as without
 * this call, and the pads' own state (nspire_bt_pad) changes only there. Only
 * while the port is READY, for a pad that has reported through a poll before
 * (where its reports come from is learnt there: its HID interrupt channel, or
 * its notifying handles and their report ids), from single-packet reports (a
 * fragmented one waits for the poll). Returns the reports taken; then
 * nspire_bt_pad_ahead(slot) is the slot's state with them, until the next
 * poll (before: nspire_bt_pad(slot)). Cost: a look at each packet waiting
 * (NSPIRE_BT_AHEAD_MAX at most), a decode of each report a pad's. */
#define NSPIRE_BT_AHEAD_MAX 16
int  nspire_bt_poll_input(void);
const struct usbpad_state *nspire_bt_pad_ahead(int slot);
/* The pad's Bluetooth name ("Wireless Controller", "Pro Controller"), "" for an empty slot. */
const char *nspire_bt_pad_name(int slot);
/* Stick/trigger thresholds as usbpad_set_config() (same struct and rules). */
int  nspire_bt_set_pad_config(const struct usbpad_config *cfg);
/* Optional outputs. The player number shown by the pad's lights (1..4;
 * default slot + 1; DS4 lightbar colour, DualSense player LEDs + lightbar,
 * Switch player lights). Rumble 0..255 strong (left) and weak (right) motor,
 * held until changed (0, 0 stops); DS4 / DualSense only, else ENOTSUP-free
 * no-op. 0 or NSPIRE_BT_EINVAL. */
int  nspire_bt_pad_set_player(int slot, int player);
int  nspire_bt_pad_rumble(int slot, uint8_t strong, uint8_t weak);

/* ---- audio: the game's sound to the headphones ----------------------------
 * gpSP mixes 16-bit stereo at 65536 Hz (libretro-gpsp sound.h
 * GBA_SOUND_FREQUENCY; sound_read_samples() hands it out). The library
 * resamples it to the link's rate (44.1 kHz, or 48 kHz if the sink only
 * takes that), holds it in a ring (target fill: nspire_bt_audio_set_latency),
 * and paces SBC frames out by the run loop's clock against the media
 * clock. Rate control as gpSP's USB sound: at normal speed the resampler's
 * factor is 1 plus a slow drift term (+-0.2%) that keeps the ring at its
 * target; a game below 97% speed for 2 s is followed (pitch follows the
 * game); fast forward speeds the sound up with the game (up to 16x). The
 * ring running dry fades out and plays silence (an underrun), and fades in
 * once it holds its target again. */

#define NSPIRE_BT_AUDIO_RATE_IN 65536u

/* 1 while the headphones' stream runs: gpSP should write its sound. */
int  nspire_bt_audio_active(void);
/* Each frame before the game runs: 0 = pause / silence (menus, speed test:
 * the ring is emptied, silence keeps the link's clock), 1 = normal speed,
 * 2 = fast forward. Switching 1 <-> 2 keeps the buffered sound. */
void nspire_bt_audio_frame_begin(int mode);
/* The game's sound, frames of L,R int16 at the input rate. Returns frames
 * taken (all of them, unless the ring is full: the rest are dropped and
 * counted). Call once after each frame with all of its sound (gpSP: where
 * nspire_audio_frame_end reads the mixer; the rate control counts a write
 * as a frame). Does nothing (returns frames) while not active. */
unsigned nspire_bt_audio_write(const int16_t *lr, unsigned frames);
/* The same straight from gpSP's mixer, in one pass (gpSP's USB sound reads
 * it so since speed9a: no copy): words L | R << 16 of the mixer's 12-bit
 * samples, each clamped to 12 bits and times 16 as sound_read_samples does,
 * in two spans (w2: the part after the mixer's buffer wraps; NULL, 0 when
 * none). Flags: NSPIRE_BT_MIX_CLEAR clears each word after it is read (the
 * mixer's own read: gpSP's sound_samples_taken follows), NSPIRE_BT_MIX_MONO
 * averages L and R (Sound > Channels: Mono). One call a GBA frame (the rate
 * control measures the game's speed by them). Returns n1 + n2. */
#define NSPIRE_BT_MIX_CLEAR 1u
#define NSPIRE_BT_MIX_MONO  2u
unsigned nspire_bt_audio_write_mix(uint32_t *w1, unsigned n1, uint32_t *w2, unsigned n2, unsigned flags);
void nspire_bt_audio_set_input_rate(uint32_t hz);   /* default 65536 */
/* 0..256 (256 = as is), applied before encoding. Default 256. If the
 * headphones do AVRCP absolute volume, the samples are left alone and a
 * change (a value other than the last one given) is sent to them; their
 * own volume is kept until then. */
void nspire_bt_audio_set_volume(unsigned vol256);
/* Target delay from nspire_bt_audio_write() to the air, ms (ring + what is
 * sent ahead of the media clock), 60..300, default 100. The headphones add
 * their own (A2DP delay report, when they give one: stats). */
void nspire_bt_audio_set_latency(unsigned ms);
/* Codec choice for the next stream set-up (takes effect at the next
 * connect): mono 1 = mono SBC (half the encoder's work; for the CX) when
 * the sink lists mono (else joint stereo), bitpool 0 = default (35), else
 * clamped to the sink's range. */
void nspire_bt_audio_set_codec(int mono, unsigned bitpool);

struct nspire_bt_audio_stats {
    uint32_t rate;                  /* the link's sample rate (0: no stream) */
    uint8_t  channels;              /* 1 or 2 */
    uint8_t  bitpool;
    uint8_t  sink_volume;           /* AVRCP absolute volume 0..127, 0xFF unknown */
    uint8_t  priming;               /* waiting for the ring to fill (silence) */
    uint32_t bitrate;               /* SBC bits per second */
    uint32_t latency_ms;            /* ring + sent ahead + the sink's reported delay */
    uint32_t ring_ms, ahead_ms, sink_delay_ms;
    uint32_t underruns;             /* times the ring ran dry while playing */
    uint32_t dropped;               /* input frames not taken (ring full) */
    uint32_t late;                  /* media clock catch-ups dropped (gpSP away too long) */
    uint32_t packets, frames;       /* media packets and SBC frames sent */
    uint32_t speed;                 /* the resampler's factor, Q16 (65536: the game's own) */
    /* bt10 */
    uint32_t target_ms;             /* the ring's target and what is sent ahead: our part of the delay, steady */
    uint32_t trims;                 /* bounded trims (the ring twice its target) and writes left out (about to overflow) */
    uint32_t head_dropped;          /* frames dropped from the ring's head (late skips, trims), in all */
    uint32_t encoded, cached;       /* SBC frames encoded, sent as the cached silent frame */
};
void nspire_bt_audio_stats(struct nspire_bt_audio_stats *s);

/* ---- events and text ------------------------------------------------------- */

enum {
    NSPIRE_BT_EV_ON = 1,            /* Bluetooth is up (the dongle answered) */
    NSPIRE_BT_EV_OFF,               /* radio off / stopped */
    NSPIRE_BT_EV_FAILED,            /* could not start / the dongle stopped: status says why */
    NSPIRE_BT_EV_PAD_CONNECTED,     /* player = slot, kind, name */
    NSPIRE_BT_EV_PAD_DISCONNECTED,  /* slot emptied (buttons already released) */
    NSPIRE_BT_EV_PAD_REFUSED,       /* a third pad (both slots taken) */
    NSPIRE_BT_EV_AUDIO_CONNECTED,   /* headphones streaming: name */
    NSPIRE_BT_EV_AUDIO_DISCONNECTED,
    NSPIRE_BT_EV_PAIRED,            /* a new link key (name, type) */
    NSPIRE_BT_EV_CONNECT_FAILED,    /* nspire_bt_connect() gave up: err = BTstack status */
    NSPIRE_BT_EV_SCAN_DONE,
    NSPIRE_BT_EV_NOT_SUPPORTED      /* connected, but no HID service and no audio sink */
};

struct nspire_bt_event {
    uint8_t  type;                  /* NSPIRE_BT_EV_* */
    int8_t   player;                /* the pad's slot (0/1), else -1; the glue may
                                       renumber it before nspire_bt_event_text */
    uint8_t  kind;                  /* USBPAD_KIND_* for pads, else 0 */
    uint8_t  dev_type;              /* NSPIRE_BT_DEV_* */
    uint8_t  addr[6];
    int16_t  err;                   /* BTstack / HCI status for failures, else 0 */
    char     name[32];              /* device name, or the kind's name */
};
/* The oldest queued event: 1 and *ev filled, or 0. 16 kept, oldest dropped. */
int  nspire_bt_next_event(struct nspire_bt_event *ev);
/* Toast text, at most ~48 characters: "Controller 2: DualSense (Bluetooth)",
 * "Controller 1 disconnected", "Headphones: WH-1000XM4", "Headphones
 * disconnected", "Bluetooth: dongle needs its firmware file", "Paired: Pro
 * Controller", "Couldn't connect to Pro Controller", "JBL Flip: not a
 * controller or headphones". Returns the length. */
int  nspire_bt_event_text(const struct nspire_bt_event *ev, char *buf, unsigned size);
/* One line for a status bar / the Controller page: "Bluetooth: off",
 * "Bluetooth: starting", "Bluetooth: on, no devices", "Bluetooth: P1
 * DualSense, headphones WH-1000XM4", "Bluetooth: firmware file missing:
 * ...", "Bluetooth: plug the USB dongle in". Static buffer. */
const char *nspire_bt_status(void);
/* "DualShock 4", "DualSense", "Switch Pro", "Xbox One" (the Xbox Wireless
 * Controller over LE: usbpad's word for an Xbox pad on USB), "Bluetooth
 * gamepad" (generic). */
const char *nspire_bt_kind_name(int kind);

/* "key=value" lines for logs (counters, last errors); snprintf convention. */
int  nspire_bt_diag(char *buf, unsigned size);

#ifdef __cplusplus
}
#endif

#endif
