/* nspire-bt profiles: headphones. A2DP source on BTstack (one SBC stream
 * endpoint), the SBC encoder (BTstack's bluedroid), AVRCP controller +
 * target on the same link (absolute volume, passthrough volume keys), and
 * the public audio calls (nspire_bt_audio_*) over the pure pipeline in
 * nbt_audio.c.
 *
 * SBC: 44.1 kHz (48 kHz only if the sink lacks 44.1; A2DP sinks must take
 * both), 16 blocks, 8 subbands (the only ones we offer: the pacing is in
 * 128-sample frames), loudness, joint stereo, or mono if asked
 * (nspire_bt_audio_set_codec: the CX's default, half the encoder's work,
 * tests/profiles/sbc_cost) and the sink lists it (BTstack would configure
 * our preference unchecked, avdtp.c:1555-1570). Bitpool: 35 (or the one
 * asked) clamped to the range BTstack negotiated (ours 2..53 against the
 * sink's).
 *
 * Pacing: every poll the media clock (nbt_audio_due_blocks) says how many
 * 128-frame blocks are due; they are pulled from the ring and encoded into
 * media packets of as many frames as the sink's MTU takes (at most 15: the
 * SBC media header's count), and full packets go as long as blocks are due
 * and BTstack can send (A2DP_SUBEVENT_STREAMING_CAN_SEND_MEDIA_PACKET_NOW
 * comes at once while the link has room, later when it has again: then the
 * next packet follows from the event). bt10: only full packets (8 frames at
 * bitpool 35: 43 a second, not the 60 one a poll made, each a USB transfer
 * and a completed-packets event at the dongle); a packet's frames are sent
 * ahead of the clock by one packet more (nbt_audio_set_lead_extra) so the
 * last of them goes as early as before. A blocked link backs the due frames up;
 * past the backlog limit they are dropped (late) and the RTP clock skips
 * them. Silence after two silent blocks is a cached frame (no encoder
 * call): a menu costs no SBC time.
 *
 * Volume: gpSP's (nspire_bt_audio_set_volume) scales the samples, unless
 * the sink does AVRCP absolute volume: then the sink's own volume is taken
 * as it is (its first notification, INTERIM, is not a change) and gpSP's
 * is sent only when gpSP changes it. */
#include <stdio.h>
#include <string.h>
#include "btstack.h"
#include "classic/btstack_sbc.h"
#include "classic/btstack_sbc_bluedroid.h"
#include "nbt_internal.h"
#include "nbt_sbc.h"

#define BLOCK 128
#define MEDIA_MAX 1030
#define DEFAULT_BITPOOL 35
#define INCOMING_WAIT_MS 1500       /* a sink that connected and configures nothing: we do */
#define SETUP_MS 20000              /* connect to streaming, at most */
#define STATS_LOG_MS 30000

enum { A_IDLE, A_CONNECTING, A_SIGNALING, A_CONFIGURED, A_OPEN, A_STREAMING, A_SUSPENDED };

static struct {
    uint8_t  phase, outgoing, announced, filling;
    uint8_t  addr[6];
    char     name[32];
    uint16_t cid;
    uint8_t  local_seid, remote_seid;
    uint16_t avrcp_cid;
    uint32_t signaling_at, phase_at, started_at, stats_at, logged_bad;
    uint8_t  configured_seen;
    uint8_t  stopping;              /* inside nbt_a2dp_stop's disconnect (its own failure: not logged) */
    /* codec */
    uint32_t rate;
    uint8_t  channels, bitpool, bp_min, bp_max;
    unsigned sbc_len, max_frames;
    uint8_t  silence[256];
    uint8_t  silent_run;
    /* media packet */
    uint8_t  media[MEDIA_MAX];
    unsigned media_len, media_frames;
    uint8_t  send_pending;
    uint32_t rtp_ts, packet_ts, last_skipped;
    /* sink */
    uint16_t delay_100us;
    uint8_t  sink_volume, abs_volume;
    /* counters */
    uint32_t packets, frames, encoded, cached, send_errors, partial_sent;
} a;

static struct nbt_audio audio;
static SBC_ENC_PARAMS enc_params;   /* (nbt_sbc.c: Bluedroid's state, its frames) */
static avdtp_stream_endpoint_t *endpoint;
static uint8_t caps[4] = {
    (AVDTP_SBC_44100 << 4) | (AVDTP_SBC_48000 << 4) | 0x0F,     /* 44.1 / 48 kHz, every channel mode */
    (AVDTP_SBC_BLOCK_LENGTH_16 << 4) | (AVDTP_SBC_SUBBANDS_8 << 2) | 0x03,  /* 0x17: 16 x 8 = 128 samples, */
    2, 53                                                       /* both allocations; bitpool */
};
static uint8_t config[4];
static uint8_t sdp_a2dp[150];
#ifndef NSPIRE_BT_NO_AVRCP
static uint8_t sdp_avrcp_tg[200], sdp_avrcp_ct[200];
#endif
static uint32_t in_rate = NSPIRE_BT_AUDIO_RATE_IN;
static unsigned latency_ms = 100;
static unsigned want_volume = 256;  /* gpSP's */
static int want_mono, want_bitpool;
static int frame_mode;

static void stats_log(const char *what)
{
    int32_t sp = (int32_t) audio.rc_speed - NBT_RC_ONE;
    NBT_LOG("A2DP %s: %lu pkts, %lu frames, under %lu, late %lu, drop %lu, err %lu, ring %lu ms, trims %lu, "
            "rate %c%ld.%02ld%%%s", what, (unsigned long) a.packets, (unsigned long) a.frames,
            (unsigned long) audio.underruns, (unsigned long) audio.late, (unsigned long) audio.dropped,
            (unsigned long) a.send_errors, (unsigned long) nbt_audio_ring_ms(&audio), (unsigned long) audio.trims,
            sp < 0 ? '-' : '+', (long) ((sp < 0 ? -sp : sp) * 100L / NBT_RC_ONE),
            (long) ((sp < 0 ? -sp : sp) * 10000L / NBT_RC_ONE % 100), audio.rc_slow ? " slow" : "");
}

static void set_phase(int phase)
{
    a.phase = (uint8_t) phase;
    a.phase_at = nbt_now();
}

static void stream_stop(void)
{
    if (a.phase == A_STREAMING)
        stats_log("stopped");
    nbt_audio_clock_stop(&audio);
    nbt_audio_set_mode(&audio, 0);
    a.media_len = a.media_frames = 0;
    a.send_pending = 0;
}

/* send: gpSP's volume changed (to the sink, if it does absolute volume) */
static void apply_volume(int send)
{
    if (a.abs_volume && a.avrcp_cid) {
        audio.volume = 256;                 /* the sink's volume does it */
#ifndef NSPIRE_BT_NO_AVRCP
        if (send) {
            NBT_LOG("AVRCP volume %u/127 sent", want_volume * 127 / 256);
            avrcp_controller_set_absolute_volume(a.avrcp_cid, (uint8_t) (want_volume * 127 / 256));
        }
#else
        (void) send;
#endif
    } else {
        audio.volume = (uint16_t) want_volume;
    }
}

/* ---- the codec ------------------------------------------------------------------ */

static void configure_codec(const uint8_t *packet)
{
    btstack_sbc_channel_mode_t cm;
    uint8_t alloc = a2dp_subevent_signaling_media_codec_sbc_configuration_get_allocation_method(packet);
    int bp = want_bitpool ? want_bitpool : DEFAULT_BITPOOL;

    a.remote_seid = a2dp_subevent_signaling_media_codec_sbc_configuration_get_remote_seid(packet);
    a.rate = a2dp_subevent_signaling_media_codec_sbc_configuration_get_sampling_frequency(packet);
    a.bp_min = a2dp_subevent_signaling_media_codec_sbc_configuration_get_min_bitpool_value(packet);
    a.bp_max = a2dp_subevent_signaling_media_codec_sbc_configuration_get_max_bitpool_value(packet);
    switch (a2dp_subevent_signaling_media_codec_sbc_configuration_get_channel_mode(packet)) {
    case AVDTP_CHANNEL_MODE_MONO: cm = SBC_CHANNEL_MODE_MONO; break;
    case AVDTP_CHANNEL_MODE_DUAL_CHANNEL: cm = SBC_CHANNEL_MODE_DUAL_CHANNEL; break;
    case AVDTP_CHANNEL_MODE_STEREO: cm = SBC_CHANNEL_MODE_STEREO; break;
    default: cm = SBC_CHANNEL_MODE_JOINT_STEREO; break;
    }
    a.channels = cm == SBC_CHANNEL_MODE_MONO ? 1 : 2;
    if (bp < a.bp_min)
        bp = a.bp_min;
    if (bp > a.bp_max)
        bp = a.bp_max;
    a.bitpool = (uint8_t) bp;
    if (nbt_sbc_configure(&enc_params, a2dp_subevent_signaling_media_codec_sbc_configuration_get_block_length(packet),
                          a2dp_subevent_signaling_media_codec_sbc_configuration_get_subbands(packet),
                          alloc - 1,        /* AVDTP 1-based, the encoder 0-based */
                          a.rate, a.bitpool, (int) cm)) {
        /* (our capabilities offer 8 subbands and 16 blocks only: not seen) */
        NBT_LOG("A2DP: SBC %u blocks %u subbands bitpool %u: not taken, disconnected",
                a2dp_subevent_signaling_media_codec_sbc_configuration_get_block_length(packet),
                a2dp_subevent_signaling_media_codec_sbc_configuration_get_subbands(packet), a.bitpool);
        a2dp_source_disconnect(a.cid);
        return;
    }
    /* the frame length is known once a frame is encoded: a silent one,
     * which is also the cached silent frame (tests/profiles/test_sbc.c) */
    {
        int16_t zero[BLOCK * 2];
        memset(zero, 0, sizeof zero);
        nbt_sbc_encode(&enc_params, zero, a.silence);
        a.sbc_len = enc_params.u16PacketLength;
        if (a.sbc_len > sizeof a.silence)
            a.sbc_len = sizeof a.silence;
    }
    a.silent_run = 2;                       /* the encoder's history is silence */
    nbt_audio_init(&audio, in_rate, a.rate, a.channels, latency_ms);
    apply_volume(0);
    a.configured_seen = 1;
    {
        static const char modes[4][7] = { "mono", "dual", "stereo", "joint" };
        NBT_LOG("A2DP: SBC %lu Hz %s %ux%u %s, bitpool %u (%u-%u), %u B",
                (unsigned long) a.rate, modes[cm & 3],
                a2dp_subevent_signaling_media_codec_sbc_configuration_get_block_length(packet),
                a2dp_subevent_signaling_media_codec_sbc_configuration_get_subbands(packet),
                alloc == 2 ? "SNR" : "loudness", a.bitpool, a.bp_min, a.bp_max, a.sbc_len);
    }
}

/* The sink's SBC capabilities, before BTstack picks the configuration (it
 * takes our preferred channel mode unchecked): mono only if it lists mono,
 * else joint stereo if listed, else BTstack's pick. */
static void sink_capability(const uint8_t *packet)
{
    uint8_t modes = a2dp_subevent_signaling_media_codec_sbc_capability_get_channel_mode_bitmap(packet), pref;
    NBT_LOG("A2DP: sink SBC rates %X modes %X blocks %X sub %X alloc %X bitpool %u-%u",
            a2dp_subevent_signaling_media_codec_sbc_capability_get_sampling_frequency_bitmap(packet), modes,
            a2dp_subevent_signaling_media_codec_sbc_capability_get_block_length_bitmap(packet),
            a2dp_subevent_signaling_media_codec_sbc_capability_get_subbands_bitmap(packet),
            a2dp_subevent_signaling_media_codec_sbc_capability_get_allocation_method_bitmap(packet),
            a2dp_subevent_signaling_media_codec_sbc_capability_get_min_bitpool_value(packet),
            a2dp_subevent_signaling_media_codec_sbc_capability_get_max_bitpool_value(packet));
    pref = want_mono && (modes & AVDTP_SBC_MONO) ? AVDTP_SBC_MONO : modes & AVDTP_SBC_JOINT_STEREO
         ? AVDTP_SBC_JOINT_STEREO : 0;
    if (want_mono && pref != AVDTP_SBC_MONO)
        NBT_LOG("A2DP: no mono at the sink");
    if (endpoint)
        avdtp_set_preferred_channel_mode(endpoint, pref);
}

/* ---- media --------------------------------------------------------------------------- */

/* Packets while blocks are due and the link takes them (see the top). */
static void fill(uint32_t now)
{
    a.filling = 1;
    for (;;) {
        unsigned n = nbt_audio_due_blocks(&audio, now, BLOCK);
        if (audio.skipped != a.last_skipped) {  /* late frames dropped: the RTP clock skips */
            /* (bt10 review) a packet begun before the skip goes as it is,
             * its frames' time being before it; none is added to it after */
            if (a.media_frames && !a.send_pending) {
                a.send_pending = 1;
                a.partial_sent++;
                a2dp_source_stream_endpoint_request_can_send_now(a.cid, a.local_seid);
            }
            a.rtp_ts += audio.skipped - a.last_skipped;
            a.last_skipped = audio.skipped;
        }
        while (n-- && !a.send_pending && a.media_frames < a.max_frames) {
            int16_t pcm[BLOCK * 2];
            uint8_t *dst = a.media + 1 + a.media_len;
            int silent = nbt_audio_pull(&audio, pcm, BLOCK);
            if (!a.media_frames)
                a.packet_ts = a.rtp_ts;
            if (silent && a.silent_run >= 2) {
                memcpy(dst, a.silence, a.sbc_len);
                a.cached++;
            } else {
                nbt_sbc_encode(&enc_params, pcm, dst);  /* (Bluedroid's frame, fast: nbt_sbc.c) */
                a.encoded++;
            }
            a.silent_run = silent ? (uint8_t) (a.silent_run < 255 ? a.silent_run + 1 : 255) : 0;
            a.media_len += a.sbc_len;
            a.media_frames++;
            a.rtp_ts += BLOCK;
        }
        if (!a.media_frames || a.send_pending)
            break;
        if (a.media_frames < a.max_frames)
            break;                          /* full packets only: the rest waits for the next poll */
        a.send_pending = 1;
        a2dp_source_stream_endpoint_request_can_send_now(a.cid, a.local_seid);
        if (a.send_pending)
            break;                          /* the link is full: its event sends it */
    }
    a.filling = 0;
}

static void send_media(void)
{
    uint8_t st;
    a.send_pending = 0;
    if (!a.media_frames || a.phase != A_STREAMING)
        return;
    a.media[0] = (uint8_t) a.media_frames;      /* SBC media header: frame count */
    st = a2dp_source_stream_send_media_payload_rtp(a.cid, a.local_seid, 0, a.packet_ts, a.media,
                                                   (uint16_t) (a.media_len + 1));
    if (st != ERROR_CODE_SUCCESS) {
        if (!a.send_errors++)
            NBT_LOG("A2DP: packet refused 0x%02X", st);
    } else {
        a.packets++;
        a.frames += a.media_frames;
    }
    a.media_len = a.media_frames = 0;
}

static void stream_started(uint32_t now)
{
    int payload = a2dp_max_media_payload_size(a.cid, a.local_seid);
    if (payload > MEDIA_MAX)
        payload = MEDIA_MAX;
    a.max_frames = a.sbc_len ? (unsigned) (payload - 1) / a.sbc_len : 0;
    if (a.max_frames > 15)
        a.max_frames = 15;
    if (!a.max_frames)
        a.max_frames = 1;
    nbt_audio_set_lead_extra(&audio, a.max_frames * BLOCK, latency_ms);
    a.media_len = a.media_frames = 0;
    a.send_pending = 0;
    a.rtp_ts = 0;
    a.last_skipped = audio.skipped;
    nbt_audio_set_mode(&audio, frame_mode);
    nbt_audio_clock_start(&audio, now);
    set_phase(A_STREAMING);
    a.started_at = a.stats_at = now;
    a.logged_bad = 0;
    NBT_LOG("A2DP stream started: MTU %d, %u frames/packet, %lu bit/s", payload, a.max_frames,
            (unsigned long) (a.sbc_len * 8u * a.rate / BLOCK));
}

/* ---- A2DP events ------------------------------------------------------------------------ */

static void a2dp_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    bd_addr_t addr;
    uint8_t status;
    (void) channel; (void) size;

    if (packet_type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_A2DP_META)
        return;
    switch (hci_event_a2dp_meta_get_subevent_code(packet)) {
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED:
        a2dp_subevent_signaling_connection_established_get_bd_addr(packet, addr);
        status = a2dp_subevent_signaling_connection_established_get_status(packet);
        if (status != ERROR_CODE_SUCCESS) {
            if (!a.stopping)
                NBT_LOG("A2DP %s: signaling failed 0x%02X", bd_addr_to_str(addr), status);
            if (a.outgoing)
                nbt_note_connect_failed(a.addr, status);
            a.outgoing = 0;                 /* (STREAM_ESTABLISHED follows with the same news) */
            set_phase(A_IDLE);
            break;
        }
        if (a.phase == A_IDLE && nbt_stopping(addr)) {
            /* a stopped connect's signaling that opened anyway (its page won
             * before the cancel): closed again; the stop drops the link */
            NBT_LOG("A2DP %s: up after its stop, closed", bd_addr_to_str(addr));
            a2dp_source_disconnect(a2dp_subevent_signaling_connection_established_get_a2dp_cid(packet));
            break;
        }
        if (a.phase == A_IDLE) {            /* the headphones connected to us */
            memcpy(a.addr, addr, 6);
            a.outgoing = 0;
            snprintf(a.name, sizeof a.name, "%s", nbt_name_for(addr));
        }
        a.cid = a2dp_subevent_signaling_connection_established_get_a2dp_cid(packet);
        set_phase(A_SIGNALING);
        a.signaling_at = a.phase_at;
        a.configured_seen = 0;
        NBT_LOG("A2DP %s: signaling up%s", bd_addr_to_str(addr), a.outgoing ? "" : " (it called)");
        break;
    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CAPABILITY:
        sink_capability(packet);
        break;
    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION:
        if (a2dp_subevent_signaling_media_codec_sbc_configuration_get_a2dp_cid(packet) != a.cid)
            break;
        configure_codec(packet);
        if (a.phase < A_CONFIGURED)
            set_phase(A_CONFIGURED);
        break;
    case A2DP_SUBEVENT_SIGNALING_DELAY_REPORT:
        if (a2dp_subevent_signaling_delay_report_get_delay_100us(packet) / 50 != a.delay_100us / 50)
            NBT_LOG("A2DP: the sink's delay %u ms", a2dp_subevent_signaling_delay_report_get_delay_100us(packet) / 10);
        a.delay_100us = a2dp_subevent_signaling_delay_report_get_delay_100us(packet);
        break;
    case A2DP_SUBEVENT_STREAM_ESTABLISHED:
        status = a2dp_subevent_stream_established_get_status(packet);
        if (status != ERROR_CODE_SUCCESS) {
            if (a.phase == A_IDLE)
                break;                      /* (the signaling's failure, already told) */
            NBT_LOG("A2DP: stream failed 0x%02X", status);
            if (a.outgoing)
                nbt_note_connect_failed(a.addr, status);
            a.outgoing = 0;
            a2dp_source_disconnect(a.cid);
            break;
        }
        a.local_seid = a2dp_subevent_stream_established_get_local_seid(packet);
        set_phase(A_OPEN);
        NBT_LOG("A2DP: stream open, starting");
        a2dp_source_start_stream(a.cid, a.local_seid);
        break;
    case A2DP_SUBEVENT_STREAM_RECONFIGURED:
        a2dp_source_start_stream(a.cid, a.local_seid);
        break;
    case A2DP_SUBEVENT_STREAM_STARTED:
        stream_started(nbt_now());
        if (!a.announced) {
            a.announced = 1;
            nbt_set_last_headphones(a.addr, a.name);
            nbt_post(NSPIRE_BT_EV_AUDIO_CONNECTED, -1, 0, NSPIRE_BT_DEV_HEADPHONES, a.addr, a.name, 0);
        }
#ifndef NSPIRE_BT_NO_AVRCP
        if (!a.avrcp_cid) {
            bd_addr_t b;
            memcpy(b, a.addr, 6);
            avrcp_connect(b, &a.avrcp_cid);     /* (the sink may have done it already: then it fails) */
        }
#endif
        break;
    case A2DP_SUBEVENT_STREAMING_CAN_SEND_MEDIA_PACKET_NOW:
        send_media();
        if (!a.filling && a.phase == A_STREAMING)
            fill(nbt_now());                /* the link had room again: more if due */
        break;
    case A2DP_SUBEVENT_STREAM_SUSPENDED:
        stream_stop();
        set_phase(A_SUSPENDED);             /* paused at the headphones: AVRCP play resumes */
        NBT_LOG("A2DP: suspended by the sink");
        break;
    case A2DP_SUBEVENT_STREAM_RELEASED:
        stream_stop();
        if (a.phase != A_IDLE)
            set_phase(A_SIGNALING);
        NBT_LOG("A2DP: stream released");
        break;
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED:
        stream_stop();
        NBT_LOG("A2DP: disconnected");
        if (a.announced)
            nbt_post(NSPIRE_BT_EV_AUDIO_DISCONNECTED, -1, 0, NSPIRE_BT_DEV_HEADPHONES, a.addr, a.name, 0);
        a.announced = 0;
        set_phase(A_IDLE);
        a.cid = 0;
        break;
    default:
        break;
    }
}

/* ---- AVRCP ----------------------------------------------------------------------------- */
#ifndef NSPIRE_BT_NO_AVRCP

static void avrcp_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void) channel; (void) size;
    if (packet_type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META)
        return;
    switch (packet[2]) {
    case AVRCP_SUBEVENT_CONNECTION_ESTABLISHED:
        if (avrcp_subevent_connection_established_get_status(packet) != ERROR_CODE_SUCCESS) {
            NBT_LOG("AVRCP failed 0x%02X", avrcp_subevent_connection_established_get_status(packet));
            a.avrcp_cid = 0;
            break;
        }
        a.avrcp_cid = avrcp_subevent_connection_established_get_avrcp_cid(packet);
        NBT_LOG("AVRCP connected");
        avrcp_target_support_event(a.avrcp_cid, AVRCP_NOTIFICATION_EVENT_PLAYBACK_STATUS_CHANGED);
        avrcp_target_set_playback_status(a.avrcp_cid, AVRCP_PLAYBACK_STATUS_PLAYING);
        avrcp_controller_enable_notification(a.avrcp_cid, AVRCP_NOTIFICATION_EVENT_VOLUME_CHANGED);
        break;
    case AVRCP_SUBEVENT_CONNECTION_RELEASED:
        NBT_LOG("AVRCP gone");
        a.avrcp_cid = 0;
        a.abs_volume = 0;
        a.sink_volume = 0xFF;
        apply_volume(0);
        break;
    default:
        break;
    }
}

static void avrcp_ct_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void) channel; (void) size;
    if (packet_type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META)
        return;
    if (packet[2] == AVRCP_SUBEVENT_NOTIFICATION_VOLUME_CHANGED) {
        /* the sink does absolute volume: its own keys move it, gpSP's
         * changes are sent to it (nspire_bt_audio_set_volume); its volume
         * as it is now is kept (the first, INTERIM, answer is no change) */
        a.sink_volume = avrcp_subevent_notification_volume_changed_get_absolute_volume(packet) & 0x7F;
        NBT_LOG("AVRCP volume: the sink's %u/127", a.sink_volume);
        if (!a.abs_volume) {
            a.abs_volume = 1;
            apply_volume(0);
        }
    }
}

static void avrcp_tg_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void) channel; (void) size;
    if (packet_type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META)
        return;
    if (packet[2] != AVRCP_SUBEVENT_OPERATION || !avrcp_subevent_operation_get_button_pressed(packet))
        return;
    switch (avrcp_subevent_operation_get_operation_id(packet)) {
    case AVRCP_OPERATION_ID_VOLUME_UP:      /* a sink without absolute volume */
        if (!a.abs_volume && want_volume < 256)
            want_volume = want_volume + 32 > 256 ? 256 : want_volume + 32;
        apply_volume(0);
        NBT_LOG("AVRCP volume key, %u/256", want_volume);
        break;
    case AVRCP_OPERATION_ID_VOLUME_DOWN:
        if (!a.abs_volume)
            want_volume = want_volume < 32 ? 0 : want_volume - 32;
        apply_volume(0);
        NBT_LOG("AVRCP volume key, %u/256", want_volume);
        break;
    case AVRCP_OPERATION_ID_PLAY:
        NBT_LOG("AVRCP play");
        if (a.phase == A_SUSPENDED)
            a2dp_source_start_stream(a.cid, a.local_seid);
        break;
    default:
        break;
    }
}
#endif /* NSPIRE_BT_NO_AVRCP */

/* ---- the manager's calls ---------------------------------------------------------------- */

void nbt_a2dp_setup(void)
{
    a2dp_source_init();
    a2dp_source_register_packet_handler(a2dp_handler);
    endpoint = a2dp_source_create_stream_endpoint(AVDTP_AUDIO, AVDTP_CODEC_SBC, caps, sizeof caps,
                                                  config, sizeof config);
    if (endpoint) {
        avdtp_set_preferred_sampling_frequency(endpoint, 44100);
        avdtp_set_preferred_channel_mode(endpoint, want_mono ? AVDTP_SBC_MONO : AVDTP_SBC_JOINT_STEREO);
        a.local_seid = avdtp_local_seid(endpoint);
        avdtp_source_register_delay_reporting_category(a.local_seid);
    }
#ifndef NSPIRE_BT_NO_AVRCP
    avrcp_init();
    avrcp_register_packet_handler(avrcp_handler);
    avrcp_target_init();
    avrcp_target_register_packet_handler(avrcp_tg_handler);
    avrcp_controller_init();
    avrcp_controller_register_packet_handler(avrcp_ct_handler);
#endif

    memset(sdp_a2dp, 0, sizeof sdp_a2dp);
    a2dp_source_create_sdp_record(sdp_a2dp, sdp_create_service_record_handle(), AVDTP_SOURCE_FEATURE_MASK_PLAYER,
                                  NULL, NULL);
    sdp_register_service(sdp_a2dp);
#ifndef NSPIRE_BT_NO_AVRCP
    memset(sdp_avrcp_tg, 0, sizeof sdp_avrcp_tg);
    avrcp_target_create_sdp_record(sdp_avrcp_tg, sdp_create_service_record_handle(),
                                   AVRCP_FEATURE_MASK_CATEGORY_PLAYER_OR_RECORDER, NULL, NULL);
    sdp_register_service(sdp_avrcp_tg);
    memset(sdp_avrcp_ct, 0, sizeof sdp_avrcp_ct);
    avrcp_controller_create_sdp_record(sdp_avrcp_ct, sdp_create_service_record_handle(),
                                       AVRCP_FEATURE_MASK_CATEGORY_MONITOR_OR_AMPLIFIER, NULL, NULL);
    sdp_register_service(sdp_avrcp_ct);
#endif

    memset(&a, 0, sizeof a);
    a.sink_volume = 0xFF;
    if (endpoint)
        a.local_seid = avdtp_local_seid(endpoint);
    nbt_audio_init(&audio, in_rate, 44100, 2, latency_ms);
}

void nbt_a2dp_teardown(void)
{
    a2dp_source_deinit();
#ifndef NSPIRE_BT_NO_AVRCP
    avrcp_controller_deinit();
    avrcp_target_deinit();
    avrcp_deinit();
#endif
    endpoint = NULL;
}

void nbt_a2dp_reset(void)
{
    stream_stop();
    if (a.announced)
        nbt_post(NSPIRE_BT_EV_AUDIO_DISCONNECTED, -1, 0, NSPIRE_BT_DEV_HEADPHONES, a.addr, a.name, 0);
    a.announced = 0;
    a.phase = A_IDLE;
    a.cid = 0;
    a.avrcp_cid = 0;
    a.abs_volume = 0;
}

int nbt_a2dp_connect(const uint8_t *addr)
{
    bd_addr_t b;
    uint8_t st;
    if (a.phase != A_IDLE)
        return memcmp(a.addr, addr, 6) == 0 ? 0 : NSPIRE_BT_ENOMEM;   /* one headphone at a time */
    if (!endpoint)
        return NSPIRE_BT_ESTACK;
    memcpy(b, addr, 6);
    memcpy(a.addr, addr, 6);
    snprintf(a.name, sizeof a.name, "%s", nbt_name_for(addr));
    a.outgoing = 1;
    a.announced = 0;
    st = a2dp_source_establish_stream(b, &a.cid);
    if (st != ERROR_CODE_SUCCESS) {
        nbt_note_connect_failed(addr, st);
        return NSPIRE_BT_ESTACK;
    }
    set_phase(A_CONNECTING);
    NBT_LOG("A2DP %s: connecting", bd_addr_to_str(b));
    return 0;
}

int nbt_a2dp_disconnect(const uint8_t *addr)
{
    if (a.phase == A_IDLE || (addr && memcmp(a.addr, addr, 6)))
        return NSPIRE_BT_ENOTFOUND;
#ifndef NSPIRE_BT_NO_AVRCP
    if (a.avrcp_cid)
        avrcp_disconnect(a.avrcp_cid);
#endif
    a2dp_source_disconnect(a.cid);
    return 0;
}

void nbt_a2dp_disconnect_all(void)
{
    nbt_a2dp_disconnect(NULL);
}

int nbt_a2dp_connected(const uint8_t *addr)
{
    if (!a.announced)
        return 0;
    return !addr || memcmp(a.addr, addr, 6) == 0;
}

int nbt_a2dp_streaming(void)
{
    return a.phase == A_STREAMING;
}

int nbt_a2dp_busy(void)
{
    return a.phase != A_IDLE && !a.announced;
}

/* Our connect (nspire_bt_connect's, the reconnect's), not streaming yet. */
int nbt_a2dp_attempting(const uint8_t *addr)
{
    return a.outgoing && a.phase >= A_CONNECTING && a.phase <= A_OPEN && !a.announced &&
           (!addr || !memcmp(a.addr, addr, 6));
}

/* That connect given up on (nspire_bt_cancel, or the reconnect stopped for
 * the player's connect): quietly (no "couldn't connect"); avdtp lets go at
 * once (avdtp.c:1135-1153: one not open is finalized, an open one's
 * signaling closed), the page or the link under it goes by nbt_core.c's
 * stop (nbt_stop_links). */
int nbt_a2dp_stop(const uint8_t *addr)
{
    uint16_t cid = a.cid;
    if (!nbt_a2dp_attempting(addr))
        return 0;
    NBT_LOG("A2DP %s: stopped (%u)", bd_addr_to_str(a.addr), a.phase);
    a.outgoing = 0;                         /* (its failure, emitted inside the disconnect: no event) */
    stream_stop();
    set_phase(A_IDLE);
    a.cid = 0;
#ifndef NSPIRE_BT_NO_AVRCP
    if (a.avrcp_cid)
        avrcp_disconnect(a.avrcp_cid);
#endif
    a.stopping = 1;
    if (cid)
        a2dp_source_disconnect(cid);
    a.stopping = 0;
    return 1;
}

const char *nbt_a2dp_name(void)
{
    return a.name;
}

void nbt_a2dp_tick(uint32_t now)
{
    if (a.phase == A_STREAMING) {
        fill(now);
        if (now - a.stats_at >= STATS_LOG_MS) {
            /* now and then, when something went wrong since */
            uint32_t bad = audio.underruns + audio.late + audio.dropped + a.send_errors;
            if (bad != a.logged_bad)
                stats_log("so far");
            a.logged_bad = bad;
            a.stats_at = now;
        }
    } else if (a.phase == A_SIGNALING && !a.outgoing && !a.configured_seen &&
               now - a.signaling_at > INCOMING_WAIT_MS) {
        /* the headphones connected and wait for us to set the stream up */
        bd_addr_t b;
        memcpy(b, a.addr, 6);
        a.signaling_at = now;
        a.configured_seen = 1;
        NBT_LOG("A2DP: the sink waits, we set up");
        a2dp_source_establish_stream(b, &a.cid);
    } else if (a.phase >= A_CONNECTING && a.phase <= A_OPEN && !a.announced && now - a.phase_at > SETUP_MS) {
        /* never streaming: given up (a sink that never configures, a lost
         * answer); the next connect starts afresh */
        NBT_LOG("A2DP: no stream in 20 s (%u)", a.phase);
        if (a.outgoing)
            nbt_note_connect_failed(a.addr, ERROR_CODE_CONNECTION_ACCEPT_TIMEOUT_EXCEEDED);
        a.outgoing = 0;
        set_phase(A_IDLE);
        if (a.cid)
            a2dp_source_disconnect(a.cid);
        a.cid = 0;
        nbt_stop_links(a.addr, 1);          /* (a page or a half-open link under avdtp: let go) */
    }
}

int nbt_a2dp_diag(char *buf, unsigned size)
{
    int n = snprintf(buf, size, "a2dp phase=%u rate=%lu ch=%u bitpool=%u (%u..%u) sbc_len=%u max_frames=%u "
                     "packets=%lu frames=%lu encoded=%lu cached=%lu underruns=%lu late=%lu dropped=%lu "
                     "trims=%lu head_dropped=%lu partial=%lu delay=%u.%u ms abs_volume=%u sink_volume=%u\n",
                     a.phase, (unsigned long) a.rate, a.channels, a.bitpool, a.bp_min, a.bp_max, a.sbc_len,
                     a.max_frames, (unsigned long) a.packets, (unsigned long) a.frames,
                     (unsigned long) a.encoded, (unsigned long) a.cached, (unsigned long) audio.underruns,
                     (unsigned long) audio.late, (unsigned long) audio.dropped, (unsigned long) audio.trims,
                     (unsigned long) audio.head_dropped, (unsigned long) a.partial_sent,
                     a.delay_100us / 10, a.delay_100us % 10, a.abs_volume, a.sink_volume);
    return n < 0 ? 0 : n;
}

/* ---- the public audio calls --------------------------------------------------------------- */

int nspire_bt_audio_active(void)
{
    return a.phase == A_STREAMING;
}

void nspire_bt_audio_frame_begin(int mode)
{
    frame_mode = mode < 0 ? 0 : mode > 2 ? 2 : mode;
    nbt_audio_set_mode(&audio, a.phase == A_STREAMING ? frame_mode : 0);
}

unsigned nspire_bt_audio_write(const int16_t *lr, unsigned frames)
{
    if (a.phase != A_STREAMING || !lr)
        return frames;
    return nbt_audio_write(&audio, lr, frames, nbt_now());
}

unsigned nspire_bt_audio_write_mix(uint32_t *w1, unsigned n1, uint32_t *w2, unsigned n2, unsigned flags)
{
    if (!w1)
        n1 = 0;
    if (!w2)
        n2 = 0;
    if (a.phase != A_STREAMING) {
        /* (the mixer's words taken all the same; nothing of the audio
         * pipeline touched: bt10 review, a second sink's signaling mid-stream
         * leaves its mode as it was) */
        if (flags & NSPIRE_BT_MIX_CLEAR) {
            if (n1)
                memset(w1, 0, (size_t) n1 * 4);
            if (n2)
                memset(w2, 0, (size_t) n2 * 4);
        }
        return n1 + n2;
    }
    return nbt_audio_write_mix(&audio, w1, n1, w2, n2, flags, nbt_now());
}

void nspire_bt_audio_set_input_rate(uint32_t hz)
{
    if (!hz || hz == in_rate)
        return;
    in_rate = hz;
    audio.in_rate = hz;
    nbt_rs_init(&audio.rs, hz, audio.out_rate);
    audio.base_step = audio.rs.step;
}

void nspire_bt_audio_set_volume(unsigned vol256)
{
    vol256 = vol256 > 256 ? 256 : vol256;
    if (vol256 == want_volume)
        return;                             /* (not a change: the sink's volume stays) */
    want_volume = vol256;
    NBT_GUARDED(apply_volume(1), return);   /* (AVRCP: BTstack) */
}

void nspire_bt_audio_set_latency(unsigned ms)
{
    latency_ms = ms;
    nbt_audio_set_latency(&audio, ms);
}

void nspire_bt_audio_set_codec(int mono, unsigned bitpool)
{
    want_mono = mono != 0;
    want_bitpool = bitpool > 250 ? 250 : (int) bitpool;
    if (endpoint)
        NBT_GUARDED(avdtp_set_preferred_channel_mode(endpoint, want_mono ? AVDTP_SBC_MONO : AVDTP_SBC_JOINT_STEREO),
                    return);
}

void nspire_bt_audio_stats(struct nspire_bt_audio_stats *s)
{
    uint32_t now = nbt_now();
    memset(s, 0, sizeof *s);
    s->sink_volume = a.abs_volume ? a.sink_volume : 0xFF;
    if (a.phase < A_CONFIGURED)
        return;
    s->rate = a.rate;
    s->channels = a.channels;
    s->bitpool = a.bitpool;
    s->priming = !audio.playing;
    s->bitrate = a.sbc_len * 8u * a.rate / BLOCK;
    s->ring_ms = nbt_audio_ring_ms(&audio);
    s->ahead_ms = nbt_audio_ahead_ms(&audio, now);
    s->sink_delay_ms = a.delay_100us / 10u;
    s->latency_ms = s->ring_ms + s->ahead_ms + s->sink_delay_ms;
    s->underruns = audio.underruns;
    s->dropped = audio.dropped;
    s->late = audio.late;
    s->packets = a.packets;
    s->frames = a.frames;
    s->speed = audio.rc_speed;
    s->target_ms = (uint32_t) ((uint64_t) (audio.target_frames + audio.lead_frames) * 1000u / (a.rate ? a.rate : 44100));
    s->trims = audio.trims;
    s->head_dropped = audio.head_dropped;
    s->encoded = a.encoded;
    s->cached = a.cached;
}
