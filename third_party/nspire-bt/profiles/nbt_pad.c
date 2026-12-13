/* nspire-bt profiles: the pads' Bluetooth report formats and set-up, pure
 * (no BTstack calls: output and GET_REPORT go through struct nbt_pad_io,
 * time comes in as ms). tests/profiles/test_pads.c drives every path with
 * recorded and handmade reports.
 *
 * First-class (the owner's pads, 2026-11-17): Nintendo Switch Pro
 * Controller and Sony DualSense. Supported as well: DualShock 4, 8BitDo
 * pads (Switch mode: a Pro Controller; other modes: generic HID), and any
 * HID gamepad by its report descriptor (nbt_hidgen.c).
 *
 * Reports reach nbt_pad_input() from their report id on: BTstack's
 * HID_SUBEVENT_REPORT carries the BT HID transaction header first (0xA1 =
 * DATA | Input), which nbt_hid.c takes off. The PlayStation pads' CRC-32 is
 * seeded with that header byte (nbt_ps_crc).
 *
 * Sources: Linux drivers/hid/hid-playstation.c and hid-nintendo.c
 * (git.kernel.org torvalds/linux master, fetched 2026-11-14, the same copy
 * nspire-usbpad's class_sony.c / class_switchpro.c cite; line numbers are
 * in those files), SDL src/joystick/hidapi/SDL_hidapi_switch.c (main,
 * fetched 2026-11-14), dekuNukem Nintendo_Switch_Reverse_Engineering
 * bluetooth_hid_notes.md. The button mapping is nspire-usbpad's (USB) so a
 * pad is the same pad over USB and Bluetooth.
 *
 * ---- Switch Pro Controller (057e:2009; 8BitDo pads in Switch mode) -------
 * Comes up in the simple HID mode: input 0x3F, 12 bytes (SDL
 * SwitchSimpleStatePacket_t :159-165, HandleSimpleControllerState
 * :2306-2400):
 *   [1-2] buttons: b0 B b1 A b2 Y b3 X b4 L b5 R b6 ZL b7 ZR,
 *         b8 Minus b9 Plus b10 LStick b11 RStick b12 Home b13 Capture
 *   [3]   hat 0 = N .. 7 = NW, 8 = centre
 *   [4-11] LX LY RX RY, u16 LE centred 0x8000
 * Set-up (hid-nintendo joycon_init :2526-2646, the parts a game needs):
 *   01 PP <rumble 8> 03 30   -> 21 .. [13] 0x80 ack, [14] 03   full mode 0x30
 *   01 PP <rumble 8> 30 LL   -> 21 .. [13] 0x80 ack, [14] 30   player lights
 *   PP = packet number 0..15, incremented each send (:1008-1010); rumble =
 *   the neutral 00 01 40 40 00 01 40 40 (dekuNukem); LL = Nintendo's
 *   patterns 1, 3, 7, F for players 1-4 (low nibble on, high flash: :1025).
 *   Each step is retried every 300 ms, 5 times, then the next one is tried
 *   anyway (input decodes whatever mode the pad is in). Sent padded to 49
 *   bytes as SDL does on Bluetooth (k_unSwitchBluetoothPacketLength); Linux
 *   sends only the 12 that carry data.
 * Full report 0x30 (also 0x21 replies, 0x31 MCU), struct joycon_input_report
 * :554-568: [1] timer [2] battery/connection [3-5] buttons (24-bit LE:
 * b0 Y b1 X b2 B b3 A b6 R b7 ZR b8 Minus b9 Plus b10 RStick b11 LStick
 * b12 Home b13 Capture b16 Down b17 Up b18 Right b19 Left b22 L b23 ZL)
 * [6-8] left stick [9-11] right stick (12-bit X = b0 | (b1 & 15) << 8,
 * Y = b1 >> 4 | b2 << 4, +y up), [12] vibrator, [13-14] subcommand ack/id.
 * Sticks: hid-nintendo's default calibration (centre 2000, 500..3500) as
 * the USB driver; reading the factory calibration (SPI, subcommand 0x10)
 * is not done.
 *
 * ---- DualSense (054c:0ce6, Edge 054c:0df2) ---------------------------------
 * Comes up in a simple mode: input 0x01, 10 bytes, the DS4's layout
 * (below; SDL's PS5SimpleStatePacket_t as recalled; Linux handles only 0x31
 * over BT, hid-playstation.c :1449-1471). Reading feature report 0x05
 * (calibration, 41 bytes + CRC; Linux dualsense_get_calibration_data) or
 * 0x20 (firmware info, 64 bytes; SDL reads it for the same effect) switches
 * it to the full report. 0x20 is read first: its update version at [44-45]
 * (Linux dualsense_get_firmware_info :1176) says how to rumble:
 * vibration v2 from 2.21 on (and always on the Edge, :1806-1808; SDL also
 * assumes it over Bluetooth when the version is unknown, :442-447), else the
 * compatible vibration. Full report:
 *   0x31, 78 bytes :83-84, 244-266: [1] seq/tag, then struct
 *   dualsense_input_report: [2-5] LX LY RX RY [6-7] L2 R2 analog [8] seq
 *   [9-11] buttons (as USB's [8-10]: b0-3 hat, b4 Square b5 Cross b6 Circle
 *   b7 Triangle; b0 L1 b1 R1 b2 L2 b3 R2 b4 Create b5 Options b6 L3 b7 R3;
 *   b0 PS b1 touchpad b2 mic, Edge b4 Fn1 b5 Fn2 b6 left b7 right paddle)
 *   [74-77] CRC-32, seed 0xA1, over [0..73] (:1456-1466).
 * Output 0x31, 78 bytes (:87-88, 269-309, 1257-1316): [1] seq << 4 (0..15,
 * +1 each report) [2] tag 0x10, then struct dualsense_output_report_common
 * from [3]: [3] valid_flag0 (b0 compatible vibration, b1 haptics select)
 * [4] valid_flag1 (b2 lightbar, b4 player indicator) [5] motor right (weak)
 * [6] motor left (strong) [41] valid_flag2 (b1 lightbar setup, b2
 * compatible vibration v2: dualsense_output_worker :1331-1341) [44]
 * lightbar setup (b1 light out) [46] player LEDs [47-49] lightbar RGB,
 * [74-77] CRC-32, seed 0xA2, over [0..73]. Set-up as Linux
 * dualsense_reset_leds (:1676-1700): a report with the lightbar set-up
 * "light out" (on Bluetooth the pad runs its own lightbar animation until
 * told; sent twice: hid_host.c drops an output that waits while a control
 * message comes, :837-840), then the player LEDs (:1714-1735: --x--, -x-x-,
 * x-x-x, xx-xx) and the PS5 player colour (blue, red, green, pink at 25%,
 * as class_sony.c). The full output state goes again every second for the
 * same reason (and DS4's too).
 *
 * ---- DualShock 4 (054c:05c4, 054c:09cc) ------------------------------------
 * Comes up in report 0x01, 10 bytes (:337-338, 2441-2455):
 *   [1-4] LX LY RX RY [5-7] buttons (b0-3 hat, b4 Square b5 Cross b6 Circle
 *   b7 Triangle; L1 R1 L2 R2 Share Options L3 R3; b0 PS b1 touchpad b2-7
 *   counter) [8-9] L2 R2 analog: USB's report 0x01 bytes 1-9.
 * Reading feature report 0x05 (BT calibration, 41 bytes, Linux
 * dualshock4_get_calibration_data :1990-2000; older drivers read 0x02)
 * switches it to 0x11, 78 bytes (:339-340, 496-505): [1-2] reserved, then
 * the common part from [3] (= USB [1]), CRC-32 at [74-77] (seed 0xA1).
 * Output 0x11, 78 bytes (:531-539, 2365-2383): [1] hw_control 0xC0 (HID
 * data + CRC) | report interval in ms (:375-386; we ask 8 ms: 125 reports a
 * second, Linux 4) [2] audio 0, common from [3]: [3] valid_flag0 (b0
 * motor, b1 lightbar) [6] motor right (weak) [7] motor left (strong)
 * [8-10] lightbar RGB, CRC-32 (seed 0xA2) at [74-77]. 0x05 is tried
 * first, then 0x02; an output report 0x11 also switches most pads. Input
 * works in either mode.
 *
 * ---- the feature read against hid_host.c ------------------------------------
 * hid_host keeps one control operation: a GET_REPORT that is not answered
 * leaves it waiting (W4_GET_REPORT_RESPONSE) and every later GET_REPORT is
 * refused (:1352) until an answer comes or an output report is sent;
 * nbt_hid.c says 'busy' while one is out (1.5 s). So an answer is waited
 * for 2 s, a refused request is not a try (it is asked again next tick),
 * and the whole read gives up after 5 s: the set-up goes on with the
 * outputs, which switch the pad as well. Every step is logged.
 *
 * ---- a pad that goes quiet ----------------------------------------------------
 * A pad in its full mode streams (DS4 125/s, DualSense ~250/s, Switch
 * 60-120/s): 300 ms without a report (a link losing packets) releases its
 * buttons and centres its sticks until reports come again. Pads that
 * report on change (generic, simple modes) are left alone.
 */
#include <stdio.h>
#include <string.h>
#include "nbt_internal.h"

#define SONY_VID    0x054c
#define NINTENDO_VID 0x057e

/* steps */
enum { ST_START, ST_W_FEATURE, ST_RESET, ST_LIGHTS, ST_W_MODE, ST_W_LIGHTS, ST_RUN };

#define FEATURE_WAIT_MS 2000    /* an answer: longer than nbt_hid.c's CTL_TIMEOUT_MS (1500) */
#define FEATURE_TRIES   2       /* requests sent (refused ones don't count) */
#define FEATURE_MAX_MS  5000    /* the whole read, then on without it */
#define SW_WAIT_MS      300
#define SW_TRIES        5
#define PS_OUT_GAP_MS   20      /* at most one output report per pad in 20 ms */
#define SW_OUT_GAP_MS   60      /* hid-nintendo JC_SUBCMD_RATE_LIMITER_BT_MS (:852-857) */
#define PS_REFRESH_MS   1000    /* the full output state again (one can be dropped) */
#define DS_FW_V2        0x0215  /* update version 2.21: vibration v2 */

static const uint8_t ps_rgb[4][3] = {   /* class_sony.c: blue, red, green, pink at 25% */
    { 0x00, 0x00, 0x40 }, { 0x40, 0x00, 0x00 }, { 0x00, 0x40, 0x00 }, { 0x20, 0x00, 0x20 },
};
static const uint8_t ds_player_leds[4] = { 0x04, 0x0A, 0x15, 0x1B };
static const uint8_t sw_player_leds[4] = { 0x01, 0x03, 0x07, 0x0F };

/* ---- detection ----------------------------------------------------------------- */

static const char *pname(const struct nbt_pad *p)
{
    static const char names[4][4] = { "HID", "DS4", "DS", "SW" };
    return names[p->proto & 3];
}
#define PLOG(p, fmt, ...) NBT_LOG("P%u %s: " fmt, (p)->player, pname(p), ##__VA_ARGS__)

static int name_has(const char *name, const char *w)
{
    return name && strstr(name, w) != NULL;
}

int nbt_pad_detect(uint16_t vid, uint16_t pid, const uint8_t *desc, unsigned desc_len,
                   const char *name, uint8_t *edge)
{
    uint32_t ids[8];

    *edge = 0;
    if (vid == SONY_VID && (pid == 0x0ce6 || pid == 0x0df2)) {
        *edge = pid == 0x0df2;
        return NBT_PROTO_DS;
    }
    if (vid == SONY_VID && (pid == 0x05c4 || pid == 0x09cc || pid == 0x0ba0))
        return NBT_PROTO_DS4;
    if (vid == NINTENDO_VID && pid == 0x2009)
        return NBT_PROTO_SWITCH;
    /* By the report ids the descriptor declares: the DualSense 0x31, the
     * DS4 0x11, the Switch Pro 0x30 + 0x21 + 0x3F. A Joy-Con declares the
     * Switch ids as well: its name keeps it generic (one Joy-Con is half a
     * pad; not handled). */
    if (desc && desc_len) {
        nbt_hid_input_ids(desc, desc_len, ids);
        if (NBT_HAS_ID(ids, 0x30) && NBT_HAS_ID(ids, 0x21) && NBT_HAS_ID(ids, 0x3F) &&
            !name_has(name, "Joy-Con"))
            return NBT_PROTO_SWITCH;
        if (NBT_HAS_ID(ids, 0x31) && NBT_HAS_ID(ids, 0x01) && !NBT_HAS_ID(ids, 0x30)) {
            *edge = name_has(name, "Edge");
            return NBT_PROTO_DS;
        }
        if (NBT_HAS_ID(ids, 0x11) && NBT_HAS_ID(ids, 0x01) && !NBT_HAS_ID(ids, 0x30))
            return NBT_PROTO_DS4;
    }
    /* By name (a descriptor that was too big to keep, or none). */
    if (name_has(name, "DualSense")) {
        *edge = name_has(name, "Edge");
        return NBT_PROTO_DS;
    }
    if (name && strcmp(name, "Wireless Controller") == 0)
        return NBT_PROTO_DS4;
    if (name_has(name, "Pro Controller"))
        return NBT_PROTO_SWITCH;
    return NBT_PROTO_GENERIC;
}

int nbt_pad_init(struct nbt_pad *p, int proto, uint8_t edge, uint16_t vid, uint16_t pid,
                 const uint8_t *desc, unsigned desc_len, const char *name)
{
    memset(p, 0, sizeof *p);
    p->proto = (uint8_t) proto;
    p->edge = edge;
    p->ds4_poll_ms = 8;
    p->player = 1;
    switch (proto) {
    case NBT_PROTO_DS:
        p->kind = USBPAD_KIND_DUALSENSE;
        p->vid = SONY_VID;
        p->pid = edge ? 0x0df2 : 0x0ce6;
        break;
    case NBT_PROTO_DS4:
        p->kind = USBPAD_KIND_DS4;
        p->vid = SONY_VID;
        p->pid = pid && vid == SONY_VID ? pid : 0x05c4;
        break;
    case NBT_PROTO_SWITCH:
        p->kind = USBPAD_KIND_SWITCHPRO;
        p->vid = NINTENDO_VID;
        p->pid = 0x2009;
        break;
    default: {
        /* the Xbox Wireless Controller over BLE (r19-bt): its own button
         * table, and the kind and ids of an Xbox pad on USB (gpSP's names
         * and Settings > Keys: "Xbox One", A B X Y LB RB View Menu) */
        int xbox = name_has(name, "Xbox") || vid == 0x045e;
        p->kind = xbox ? USBPAD_KIND_GIP : USBPAD_KIND_HID;
        p->vid = xbox ? 0x045e : vid;
        p->pid = xbox ? (pid ? pid : 0x0b13) : pid;   /* (0b13: the Series pad's BLE id) */
        int bitdo = name && (strstr(name, "8BitDo") || strstr(name, "8Bitdo"));
        /* (r19-le) the 8BitDo Ultimate 2 Wireless in its Bluetooth mode (LE, 2dc8:6012) has Xbox labels in
         * Xbox places and numbers its buttons as SDL's 8BitDo driver reads its Bluetooth report: 1 A, 2 B,
         * 4 X, 5 Y, 7/8 LB RB, 11 View, 12 Menu, 13 Home, 14/15 the sticks (3 and 6 its back paddles): the
         * Xbox table. UNVERIFIED on the pad: its Report Map goes to the log at its first connect. */
        int xbox_places = xbox || (bitdo && strstr(name, "Ultimate 2 Wireless"));
        if (!desc || nbt_hid_layout_build(&p->hid, desc, desc_len,
                                          xbox_places ? NBT_BTN_XBOX : bitdo ? NBT_BTN_8BITDO : NBT_BTN_DEFAULT) < 0)
            return -1;
        break;
    }
    }
    return 0;
}

/* ---- input ------------------------------------------------------------------------ */

/* The PlayStation layout from the sticks on: c = [LX LY RX RY ...];
 * btn = 3 button bytes; lt/rt analog. Mapping as class_sony.c. */
static void ps_decode(struct nbt_pad *p, const uint8_t *c, const uint8_t *btn, uint8_t lt, uint8_t rt)
{
    static const uint32_t map[15] = {
        USBPAD_WEST, USBPAD_SOUTH, USBPAD_EAST, USBPAD_NORTH,
        USBPAD_L1, USBPAD_R1, 0, 0,             /* digital L2/R2: raw only */
        USBPAD_SELECT, USBPAD_START, USBPAD_L3, USBPAD_R3,
        USBPAD_HOME, USBPAD_AUX, USBPAD_AUX,    /* PS, touchpad, mic */
    };
    uint32_t raw, out;
    unsigned i;

    raw = (uint32_t) (btn[0] >> 4) | (uint32_t) btn[1] << 4;
    if (p->proto == NBT_PROTO_DS) {
        raw |= (btn[2] & 0x07u) << 12;
        if (p->edge)
            raw |= (uint32_t) (btn[2] >> 4) << 15;
    } else {
        raw |= (btn[2] & 0x03u) << 12;          /* b2-7: frame counter */
    }
    out = nbt_hat_bits(btn[0] & 0x0F);
    for (i = 0; i < 15; i++)
        if (raw & (1u << i))
            out |= map[i];
    p->in.buttons = out;
    p->in.raw = raw;
    p->in.lx = nbt_axis_u8(c[0]);
    p->in.ly = nbt_axis_u8(c[1]);
    p->in.rx = nbt_axis_u8(c[2]);
    p->in.ry = nbt_axis_u8(c[3]);
    p->in.lt = lt;
    p->in.rt = rt;
}

static int ps_full_ok(struct nbt_pad *p, const uint8_t *r, unsigned len)
{
    if (len < 78) {
        p->other++;
        return 0;
    }
    if (nbt_ps_crc(0xA1, r, 74) != nbt_get_le32(r + 74)) {
        p->crc_errors++;
        return 0;
    }
    return 1;
}

/* Switch: hid-nintendo's default stick calibration, as class_switchpro.c. */
struct sw_cal { int32_t min, center, max; };
static const struct sw_cal sw_cal_default = { 500, 2000, 3500 };

static int8_t sw_axis(int32_t v, const struct sw_cal *c)
{
    int32_t r = v > c->center
        ? (v - c->center) * 127 / (c->max - c->center)
        : -((c->center - v) * 127 / (c->center - c->min));
    return (int8_t) (r > 127 ? 127 : r < -127 ? -127 : r);
}

#define JC_Y      (1u << 0)
#define JC_X      (1u << 1)
#define JC_B      (1u << 2)
#define JC_A      (1u << 3)
#define JC_R      (1u << 6)
#define JC_ZR     (1u << 7)
#define JC_MINUS  (1u << 8)
#define JC_PLUS   (1u << 9)
#define JC_RSTICK (1u << 10)
#define JC_LSTICK (1u << 11)
#define JC_HOME   (1u << 12)
#define JC_CAP    (1u << 13)
#define JC_DOWN   (1u << 16)
#define JC_UP     (1u << 17)
#define JC_RIGHT  (1u << 18)
#define JC_LEFT   (1u << 19)
#define JC_L      (1u << 22)
#define JC_ZL     (1u << 23)

static void sw_full_decode(struct nbt_pad *p, const uint8_t *b)
{
    uint32_t w = b[3] | (uint32_t) b[4] << 8 | (uint32_t) b[5] << 16, o = 0;

    if (w & JC_A)      o |= USBPAD_EAST;        /* positional, like Linux BTN_EAST */
    if (w & JC_B)      o |= USBPAD_SOUTH;
    if (w & JC_X)      o |= USBPAD_NORTH;
    if (w & JC_Y)      o |= USBPAD_WEST;
    if (w & JC_L)      o |= USBPAD_L1;
    if (w & JC_R)      o |= USBPAD_R1;
    if (w & JC_ZL)     o |= USBPAD_L2;          /* digital triggers */
    if (w & JC_ZR)     o |= USBPAD_R2;
    if (w & JC_MINUS)  o |= USBPAD_SELECT;
    if (w & JC_PLUS)   o |= USBPAD_START;
    if (w & JC_LSTICK) o |= USBPAD_L3;
    if (w & JC_RSTICK) o |= USBPAD_R3;
    if (w & JC_HOME)   o |= USBPAD_HOME;
    if (w & JC_CAP)    o |= USBPAD_AUX;
    if (w & JC_LEFT)       o |= USBPAD_LEFT;
    else if (w & JC_RIGHT) o |= USBPAD_RIGHT;
    if (w & JC_UP)         o |= USBPAD_UP;
    else if (w & JC_DOWN)  o |= USBPAD_DOWN;
    p->in.buttons = o;
    p->in.raw = w;
    p->in.lx = sw_axis(b[6] | (b[7] & 0x0F) << 8, &sw_cal_default);
    p->in.ly = (int8_t) -sw_axis(b[7] >> 4 | b[8] << 4, &sw_cal_default);
    p->in.rx = sw_axis(b[9] | (b[10] & 0x0F) << 8, &sw_cal_default);
    p->in.ry = (int8_t) -sw_axis(b[10] >> 4 | b[11] << 4, &sw_cal_default);
    p->in.lt = p->in.rt = 0;
}

static void sw_simple_decode(struct nbt_pad *p, const uint8_t *b)
{
    static const uint32_t bits[16] = {
        USBPAD_SOUTH, USBPAD_EAST, USBPAD_WEST, USBPAD_NORTH,
        USBPAD_L1, USBPAD_R1, USBPAD_L2, USBPAD_R2,
        USBPAD_SELECT, USBPAD_START, USBPAD_L3, USBPAD_R3,
        USBPAD_HOME, USBPAD_AUX, 0, USBPAD_R2
    };
    uint32_t raw = b[1] | (uint32_t) b[2] << 8;
    unsigned i;

    p->in.buttons = nbt_hat_bits(b[3]);
    for (i = 0; i < 16; i++)
        if (raw & (1u << i))
            p->in.buttons |= bits[i];
    p->in.raw = raw;
    p->in.lx = nbt_axis_s16((int32_t) (b[4] | b[5] << 8) - 32768);
    p->in.ly = nbt_axis_s16((int32_t) (b[6] | b[7] << 8) - 32768);
    p->in.rx = nbt_axis_s16((int32_t) (b[8] | b[9] << 8) - 32768);
    p->in.ry = nbt_axis_s16((int32_t) (b[10] | b[11] << 8) - 32768);
    p->in.lt = p->in.rt = 0;
}

int nbt_pad_input(struct nbt_pad *p, const uint8_t *r, unsigned len, uint32_t now_ms)
{
    uint8_t was_full = p->full;
    if (len < 1)
        return 0;
    if (!(p->noted & 2)) {
        p->noted |= 2;
        PLOG(p, "first report 0x%02X, %u bytes", r[0], len);
    }
    switch (p->proto) {
    case NBT_PROTO_DS:
    case NBT_PROTO_DS4:
        if (r[0] == 0x01 && len >= 10) {        /* simple / basic report */
            ps_decode(p, r + 1, r + 5, r[8], r[9]);
            break;
        }
        if (p->proto == NBT_PROTO_DS && r[0] == 0x31) {
            if (!ps_full_ok(p, r, len))
                return 0;
            p->full = 1;
            ps_decode(p, r + 2, r + 9, r[6], r[7]);
            break;
        }
        if (p->proto == NBT_PROTO_DS4 && r[0] == 0x11) {
            if (!ps_full_ok(p, r, len))
                return 0;
            p->full = 1;
            ps_decode(p, r + 3, r + 7, r[10], r[11]);
            break;
        }
        p->other++;
        return 0;
    case NBT_PROTO_SWITCH:
        if (r[0] == 0x3F && len >= 12) {
            sw_simple_decode(p, r);
            break;
        }
        if ((r[0] == 0x30 || r[0] == 0x21 || r[0] == 0x31) && len >= 12) {
            if (r[0] == 0x21 && len >= 15 && (r[13] & 0x80)) {
                if ((p->step == ST_W_MODE && r[14] == 0x03) ||
                    (p->step == ST_W_LIGHTS && r[14] == 0x30)) {
                    p->step_at = 0xFFFFFFFFu;   /* tick: acknowledged */
                    PLOG(p, "subcmd 0x%02X acked", r[14]);
                }
            }
            if (r[0] == 0x30) {
                p->full = 1;
                if (p->step == ST_W_MODE)       /* in mode 0x30 already: its ack was lost */
                    p->step_at = 0xFFFFFFFFu;
            }
            sw_full_decode(p, r);
            break;
        }
        p->other++;
        return 0;
    default:
        if (!nbt_hid_layout_decode(&p->hid, r, len, &p->in)) {
            p->other++;
            return 0;
        }
        break;
    }
    if (p->full && !was_full)
        PLOG(p, "full report 0x%02X", r[0]);
    if (p->stale)
        PLOG(p, "reports again");
    p->reports++;
    p->in_at = now_ms;
    p->stale = 0;
    return 1;
}

static int ds_v2(const struct nbt_pad *p)
{
    return p->edge || !p->fw || p->fw >= DS_FW_V2;
}

static void feature_done(struct nbt_pad *p, uint32_t now)
{
    p->step = p->proto == NBT_PROTO_DS ? ST_RESET : ST_LIGHTS;
    p->tries = 0;
    p->asked = 0;
    p->step_at = now;
    if (p->proto == NBT_PROTO_DS)
        PLOG(p, "fw %u.%02u, rumble %s", p->fw >> 8, p->fw & 0xFF, ds_v2(p) ? "v2" : "v1");
}

void nbt_pad_feature(struct nbt_pad *p, int status, const uint8_t *r, unsigned len, uint32_t now_ms)
{
    p->feature_replies++;
    PLOG(p, "feature reply %d, %u B, id %02X%s", status, len, len ? r[0] : 0,
         p->step == ST_W_FEATURE ? "" : " (late)");
    if (p->step != ST_W_FEATURE)
        return;
    /* Any answer (data or a handshake error) ends the wait: the read itself
     * is what switches the pad; of the data only the DualSense's firmware
     * version is used (calibration is not). */
    if (p->proto == NBT_PROTO_DS && !status && len >= 46 && r[0] == 0x20)
        p->fw = (uint16_t) (r[44] | r[45] << 8);
    feature_done(p, now_ms);
}

/* ---- output builders ----------------------------------------------------------- */

unsigned nbt_ds4_output(uint8_t o[78], uint8_t poll_ms, uint8_t strong, uint8_t weak, const uint8_t rgb[3])
{
    memset(o, 0, 78);
    o[0] = 0x11;
    o[1] = (uint8_t) (0xC0 | (poll_ms & 0x3F));
    o[3] = 0x01 | 0x02;                         /* motor | lightbar (Linux always sends both) */
    o[6] = weak;
    o[7] = strong;
    o[8] = rgb[0];
    o[9] = rgb[1];
    o[10] = rgb[2];
    nbt_put_le32(o + 74, nbt_ps_crc(0xA2, o, 74));
    return 78;
}

unsigned nbt_ds_output(uint8_t o[78], uint8_t seq, int flags, uint8_t strong, uint8_t weak,
                       uint8_t player_leds, const uint8_t rgb[3])
{
    memset(o, 0, 78);
    o[0] = 0x31;
    o[1] = (uint8_t) ((seq & 0x0F) << 4);
    o[2] = 0x10;                                /* DS_OUTPUT_TAG */
    if (flags & NBT_DS_RESET) {
        o[3 + 38] = 0x02;                       /* valid_flag2: lightbar setup */
        o[3 + 41] = 0x02;                       /* lightbar_setup: light out */
    } else {
        if (flags & NBT_DS_V2) {
            o[3 + 0] = 0x02;                    /* valid_flag0: haptics select */
            o[3 + 38] = 0x04;                   /* valid_flag2: compatible vibration v2 */
        } else {
            o[3 + 0] = 0x01 | 0x02;             /* valid_flag0: compatible vibration, haptics select */
        }
        o[3 + 1] = 0x04 | 0x10;                 /* valid_flag1: lightbar, player indicator */
        o[3 + 2] = weak;                        /* motor_right */
        o[3 + 3] = strong;                      /* motor_left */
        o[3 + 43] = player_leds;
        o[3 + 44] = rgb[0];
        o[3 + 45] = rgb[1];
        o[3 + 46] = rgb[2];
    }
    nbt_put_le32(o + 74, nbt_ps_crc(0xA2, o, 74));
    return 78;
}

unsigned nbt_switch_subcmd(uint8_t o[49], uint8_t pnum, uint8_t subcmd, const uint8_t *args, unsigned nargs)
{
    static const uint8_t neutral[8] = { 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40 };
    memset(o, 0, 49);
    o[0] = 0x01;
    o[1] = (uint8_t) (pnum & 0x0F);
    memcpy(o + 2, neutral, 8);
    o[10] = subcmd;
    if (nargs > 38)
        nargs = 38;
    if (nargs)
        memcpy(o + 11, args, nargs);
    return 49;
}

/* ---- set-up and outputs ------------------------------------------------------------- */

static unsigned pl_index(const struct nbt_pad *p)
{
    return p->player ? (unsigned) (p->player - 1) & 3 : 0;
}

static int send(struct nbt_pad *p, const struct nbt_pad_io *io, const uint8_t *r, unsigned n, uint32_t now)
{
    if (!io->output || io->output(io->ctx, r, n) < 0)
        return -1;
    p->outputs++;
    p->out_at = now;
    return 0;
}

/* The feature id for this try: DualSense firmware info then calibration,
 * DS4 calibration then the older 0x02. */
static uint8_t feature_id(const struct nbt_pad *p)
{
    if (p->proto == NBT_PROTO_DS)
        return p->tries ? 0x05 : 0x20;
    return p->tries ? 0x02 : 0x05;
}

static void ps_tick(struct nbt_pad *p, uint32_t now, const struct nbt_pad_io *io)
{
    uint8_t o[78], id;
    int want;

    switch (p->step) {
    case ST_START:
        p->step = ST_W_FEATURE;
        p->step_at = now;
        p->tries = 0;
        p->asked = 0;
        /* fall through */
    case ST_W_FEATURE:
        if (p->asked && now - p->ask_at < FEATURE_WAIT_MS && now - p->step_at < FEATURE_MAX_MS)
            return;                             /* waiting for the answer */
        if (p->tries >= FEATURE_TRIES || now - p->step_at >= FEATURE_MAX_MS) {
            PLOG(p, "no feature reply (%u asked)", p->tries);
            feature_done(p, now);
            return;
        }
        id = feature_id(p);
        if (!io->get_feature || io->get_feature(io->ctx, id) < 0) {
            p->asked = 0;                       /* busy (one is still out): not a try */
            if (!(p->noted & 1)) {
                p->noted |= 1;
                PLOG(p, "feature %02X busy", id);
            }
            return;
        }
        p->asked = 1;
        p->ask_at = now;
        p->tries++;
        PLOG(p, "feature 0x%02X asked (try %u)", id, p->tries);
        return;
    case ST_RESET:                              /* DualSense: lightbar set-up first, twice */
        if (p->outputs && now - p->out_at < PS_OUT_GAP_MS)
            return;
        nbt_ds_output(o, p->seq, NBT_DS_RESET, 0, 0, 0, ps_rgb[0]);
        if (send(p, io, o, 78, now) == 0) {
            p->seq = (uint8_t) ((p->seq + 1) & 0x0F);
            if (++p->tries >= 2) {
                p->step = ST_LIGHTS;
                p->tries = 0;
                PLOG(p, "lightbar reset sent");
            }
        }
        return;
    default:
        break;
    }
    /* ST_LIGHTS / ST_RUN: lights for the player, rumble as asked; the whole
     * state again every second. */
    want = p->shown != p->player || p->sent_strong != p->strong || p->sent_weak != p->weak ||
           (p->step == ST_RUN && now - p->out_at >= PS_REFRESH_MS);
    if (!want || (p->outputs && now - p->out_at < PS_OUT_GAP_MS))
        return;
    if (p->proto == NBT_PROTO_DS)
        nbt_ds_output(o, p->seq, ds_v2(p) ? NBT_DS_V2 : 0, p->strong, p->weak, ds_player_leds[pl_index(p)],
                      ps_rgb[pl_index(p)]);
    else
        nbt_ds4_output(o, p->ds4_poll_ms, p->strong, p->weak, ps_rgb[pl_index(p)]);
    if (send(p, io, o, 78, now) == 0) {
        if (p->proto == NBT_PROTO_DS)
            p->seq = (uint8_t) ((p->seq + 1) & 0x0F);
        if (p->shown != p->player)
            PLOG(p, "lights for player %u", p->player);
        p->shown = p->player;
        p->sent_strong = p->strong;
        p->sent_weak = p->weak;
        p->step = ST_RUN;
    }
}

static void sw_tick(struct nbt_pad *p, uint32_t now, const struct nbt_pad_io *io)
{
    uint8_t o[49], arg;

    switch (p->step) {
    case ST_START:
    case ST_W_MODE:
        if (p->step == ST_W_MODE) {
            if (p->step_at != 0xFFFFFFFFu && now - p->step_at < SW_WAIT_MS)
                return;
            if (p->step_at == 0xFFFFFFFFu || ++p->tries >= SW_TRIES) {
                if (p->step_at != 0xFFFFFFFFu)
                    PLOG(p, "no mode ack");
                p->step = ST_LIGHTS;            /* acknowledged, or given up: lights next */
                p->tries = 0;
                p->step_at = now;
                break;
            }
        }
        if (p->outputs && now - p->out_at < SW_OUT_GAP_MS)
            return;
        arg = 0x30;
        nbt_switch_subcmd(o, p->seq, 0x03, &arg, 1);
        if (send(p, io, o, 49, now) == 0) {
            p->seq = (uint8_t) ((p->seq + 1) & 0x0F);
            p->step = ST_W_MODE;
            p->step_at = now;
            PLOG(p, "subcmd 03 30, try %u", p->tries + 1);
        }
        return;
    case ST_W_LIGHTS:
        if (p->step_at != 0xFFFFFFFFu && now - p->step_at < SW_WAIT_MS)
            return;
        if (p->step_at == 0xFFFFFFFFu || ++p->tries >= SW_TRIES) {
            if (p->step_at != 0xFFFFFFFFu)
                PLOG(p, "no lights ack");
            p->shown = p->player;               /* (given up: don't keep trying) */
            p->step = ST_RUN;
            p->tries = 0;
            return;
        }
        p->step = ST_LIGHTS;                    /* resend */
        break;
    case ST_RUN:
        if (p->shown == p->player)
            return;
        p->step = ST_LIGHTS;
        p->tries = 0;
        break;
    default:
        break;
    }
    if (p->step != ST_LIGHTS)
        return;
    if (p->outputs && now - p->out_at < SW_OUT_GAP_MS)
        return;
    arg = sw_player_leds[pl_index(p)];
    nbt_switch_subcmd(o, p->seq, 0x30, &arg, 1);
    if (send(p, io, o, 49, now) == 0) {
        p->seq = (uint8_t) ((p->seq + 1) & 0x0F);
        p->shown = p->player;
        p->step = ST_W_LIGHTS;
        p->step_at = now;
        PLOG(p, "subcmd 30 %02X, try %u", arg, p->tries + 1);
    }
}

int nbt_pad_tick(struct nbt_pad *p, uint32_t now, const struct nbt_pad_io *io)
{
    int changed = 0;
    if (p->full && p->reports && !p->stale && now - p->in_at > NBT_STALE_MS) {
        memset(&p->in, 0, sizeof p->in);        /* buttons up, sticks centred */
        p->stale = 1;
        p->stalls++;
        changed = 1;
        PLOG(p, "quiet: released");
    }
    switch (p->proto) {
    case NBT_PROTO_DS:
    case NBT_PROTO_DS4:
        ps_tick(p, now, io);
        break;
    case NBT_PROTO_SWITCH:
        sw_tick(p, now, io);
        break;
    default:
        break;                                  /* generic: input only */
    }
    return changed;
}

int nbt_pad_detail(const struct nbt_pad *p, char *buf, unsigned size)
{
    static const char *const steps[] = { "start", "reading feature", "lightbar reset", "lights",
                                         "setting mode", "lights", "running" };
    const char *name = p->proto == NBT_PROTO_DS ? "DualSense" : p->proto == NBT_PROTO_DS4 ? "DualShock 4"
                     : p->proto == NBT_PROTO_SWITCH ? "Switch Pro" : "Bluetooth gamepad";
    return snprintf(buf, size, "%s: %s, %s report, %lu reports, %lu crc errors, %lu other, %lu stalls",
                    name, p->step < sizeof steps / sizeof steps[0] ? steps[p->step] : "?",
                    p->proto == NBT_PROTO_GENERIC ? "its" : p->full ? "full" : "simple",
                    (unsigned long) p->reports, (unsigned long) p->crc_errors, (unsigned long) p->other,
                    (unsigned long) p->stalls);
}
