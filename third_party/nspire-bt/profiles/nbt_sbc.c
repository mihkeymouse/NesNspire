/* nspire-bt profiles: the SBC encoder's frame, fast on the ARM926EJ-S and
 * bit for bit Bluedroid's (BTstack 1.8.3's 3rd-party/bluedroid/encoder with
 * its default options: SBC_IPAQ_OPT, 16-bit window coefficients, the fast
 * DCT with 32x16 multiplies, the 64-bit quantizer).
 *
 * nbt_sbc_encode(p, pcm, out) does what SBC_Encoder(p) does for one frame
 * of 8 subbands (any block count, channel mode, allocation) on the same
 * state: Bluedroid's own SBC_ENC_PARAMS, set up by BTstack's configure (so
 * the two encoders may take turns on one stream), and Bluedroid's bit
 * allocation (sbc_enc_bit_alloc_ste / _mono) called as it is; set up by
 * nbt_sbc_configure, BTstack's configure without its encoder's vtable (so
 * the link leaves Bluedroid's SBC_Encoder and its analysis and packing out:
 * nothing calls them), 8 subbands only (the A2DP source offers no other).
 * What is done another way, with the same result:
 *  - stereo with L and R the same (the frame's samples and the window's
 *    history: same_channels): R's subbands are L's, analyzed once;
 *  - the window: Bluedroid sums 5 products a subband output (80 taps for 16
 *    outputs). Here the outputs go in pairs (2m, 2m + 1): their samples
 *    X[2m + 16t], X[2m + 1 + 16t] are one aligned word of the history, their
 *    coefficients one word of a table, so each tap pair is a load of each
 *    and SMLABB + SMLATT. Every sum is exact in 32 bits (|coefficients|
 *    summed < 2^15, |samples| <= 2^15: < 2^30), so the order of the
 *    additions can't change a bit.
 *  - the DCT: Bluedroid's SBC_FastIDCT8 as it is (inlined: its inputs stay
 *    in registers).
 *  - scale factors: the least u (0..15) with max |s| <= 0x8000 << u, by CLZ
 *    instead of a loop of compares; joint stereo's choice as Bluedroid makes
 *    it.
 *  - the quantizer: Bluedroid's 64-bit product (emulated there with four
 *    16-bit multiplies), one UMULL here: (uint16) (P >> (scf + 14)).
 *  - packing: a 32-bit accumulator, bytes out as they fill (MSB first, as
 *    Bluedroid's byte at a time); the CRC-8 (poly 0x1D, from 0x0F) by a
 *    table.
 * tests/profiles/test_sbc.c compares the bytes with SBC_Encoder's for every
 * channel mode, both allocations, bitpools 2-250, block counts 4-16 and
 * signals from silence to full scale square waves; sbc_cost/run.sh measures
 * both on the calculator's CPU model. */
#include <stdint.h>
#include <string.h>
#include "sbc_encoder.h"
#include "sbc_enc_func_declare.h"
#include "nbt_sbc.h"

/* The window's 16-bit coefficients (sbc_analysis.c WIND_8_SUBBANDS_k_j for
 * SBC_IPAQ_OPT), W[m][t] multiplying X[m + 16 t]:
 *   m = 0:       0, C01, C02, -C02, -C01
 *   m = 1..7:    Ck0..Ck4 (k = m)
 *   m = 8:       C80, C81, C82, C81, C80
 *   m = 9..15:   Ck4..Ck0 (k = 16 - m)
 * packed in pairs: word [p][t] = W[2p][t] (low half) | W[2p + 1][t] (high). */
#define C01 0x00B9
#define C02 0x08B4
#define C10 0x0005
#define C11 0x0107
#define C12 0x0A9F
#define C13 -0x06CF     /* 0xF931 */
#define C14 -0x0073     /* 0xFF8D */
#define C20 0x000B
#define C21 0x0157
#define C22 0x0C7D
#define C23 -0x0500     /* 0xFB00 */
#define C24 -0x0036     /* 0xFFCA */
#define C30 0x0012
#define C31 0x01A2
#define C32 0x0E3C
#define C33 -0x0358     /* 0xFCA8 */
#define C34 -0x0006     /* 0xFFFA */
#define C40 0x001B
#define C41 0x01E0
#define C42 0x0FC7
#define C43 -0x01E0     /* 0xFE20 */
#define C44 0x001E
#define C50 0x0025
#define C51 0x0209
#define C52 0x110F
#define C53 -0x00A1     /* 0xFF5F */
#define C54 0x0035
#define C60 0x0030
#define C61 0x0214
#define C62 0x1204
#define C63 0x0060
#define C64 0x0041
#define C70 0x003A
#define C71 0x01F6
#define C72 0x129C
#define C73 0x0122
#define C74 0x0045
#define C80 0x0042
#define C81 0x01A8
#define C82 0x12CF
#define PAIR(lo, hi) ((uint32_t) (uint16_t) (int16_t) (lo) | (uint32_t) (uint16_t) (int16_t) (hi) << 16)
static const uint32_t win[8][5] = {
    { PAIR(0, C10), PAIR(C01, C11), PAIR(C02, C12), PAIR(-C02, C13), PAIR(-C01, C14) },
    { PAIR(C20, C30), PAIR(C21, C31), PAIR(C22, C32), PAIR(C23, C33), PAIR(C24, C34) },
    { PAIR(C40, C50), PAIR(C41, C51), PAIR(C42, C52), PAIR(C43, C53), PAIR(C44, C54) },
    { PAIR(C60, C70), PAIR(C61, C71), PAIR(C62, C72), PAIR(C63, C73), PAIR(C64, C74) },
    { PAIR(C80, C74), PAIR(C81, C73), PAIR(C82, C72), PAIR(C81, C71), PAIR(C80, C70) },
    { PAIR(C64, C54), PAIR(C63, C53), PAIR(C62, C52), PAIR(C61, C51), PAIR(C60, C50) },
    { PAIR(C44, C34), PAIR(C43, C33), PAIR(C42, C32), PAIR(C41, C31), PAIR(C40, C30) },
    { PAIR(C24, C14), PAIR(C23, C13), PAIR(C22, C12), PAIR(C21, C11), PAIR(C20, C10) },
};

/* ARMv5TE's 16x16 multiply-accumulates (GCC makes SMLABB / SMLATT of these) */
static inline int32_t mla_bb(int32_t acc, uint32_t x, uint32_t c)
{
    return acc + (int32_t) (int16_t) x * (int32_t) (int16_t) c;
}

static inline int32_t mla_tt(int32_t acc, uint32_t x, uint32_t c)
{
    return acc + ((int32_t) x >> 16) * ((int32_t) c >> 16);
}

/* Bluedroid's SBC_MULT_32_16_SIMPLIFIED (SBC_IPAQ_OPT) */
static inline int32_t mul15(int32_t c, int32_t x)
{
    return (int32_t) (((int64_t) c * (int64_t) x) >> 15);
}

#define COS_PI_4   0x00005a82
#define COS_PI_8   0x00007641
#define COS_3PI_8  0x000030fb
#define COS_PI_16  0x00007d8a
#define COS_3PI_16 0x00006a6d
#define COS_5PI_16 0x0000471c
#define COS_7PI_16 0x000018f8

/* One block of one channel: the window over the history at x (word
 * aligned: X[0..79], the newest 8 samples first) and Bluedroid's
 * SBC_FastIDCT8 into out[0..7]. */
static void __attribute__((noinline)) analyze8(const int16_t *x, int32_t *out)
{
    const uint32_t *xw = (const uint32_t *) (const void *) x;
    const uint32_t (*w)[5] = win;
    int32_t y[16];
    int p;

    for (p = 0; p < 8; p += 2) {
        uint32_t x0, x1, c0, c1;
        int32_t a0, a1, a2, a3;
        x0 = xw[p];          c0 = w[p][0];
        x1 = xw[p + 1];      c1 = w[p + 1][0];
        a0 = mla_bb(0, x0, c0);
        a1 = mla_tt(0, x0, c0);
        a2 = mla_bb(0, x1, c1);
        a3 = mla_tt(0, x1, c1);
        x0 = xw[p + 8];      c0 = w[p][1];
        x1 = xw[p + 9];      c1 = w[p + 1][1];
        a0 = mla_bb(a0, x0, c0);
        a1 = mla_tt(a1, x0, c0);
        a2 = mla_bb(a2, x1, c1);
        a3 = mla_tt(a3, x1, c1);
        x0 = xw[p + 16];     c0 = w[p][2];
        x1 = xw[p + 17];     c1 = w[p + 1][2];
        a0 = mla_bb(a0, x0, c0);
        a1 = mla_tt(a1, x0, c0);
        a2 = mla_bb(a2, x1, c1);
        a3 = mla_tt(a3, x1, c1);
        x0 = xw[p + 24];     c0 = w[p][3];
        x1 = xw[p + 25];     c1 = w[p + 1][3];
        a0 = mla_bb(a0, x0, c0);
        a1 = mla_tt(a1, x0, c0);
        a2 = mla_bb(a2, x1, c1);
        a3 = mla_tt(a3, x1, c1);
        x0 = xw[p + 32];     c0 = w[p][4];
        x1 = xw[p + 33];     c1 = w[p + 1][4];
        y[2 * p] = mla_bb(a0, x0, c0);
        y[2 * p + 1] = mla_tt(a1, x0, c0);
        y[2 * p + 2] = mla_bb(a2, x1, c1);
        y[2 * p + 3] = mla_tt(a3, x1, c1);
    }

    /* SBC_FastIDCT8 (sbc_dct.c), SBC_FAST_DCT, SBC_IPAQ_OPT, 32x16 */
    {
        int32_t x0, x1, x2, x3, x4, x5, x6, x7, temp;
        int32_t e0, e1, e2, e3, o0, o1, o2, o3;
        x0 = mul15(COS_PI_4, y[4]);
        x1 = (y[3] + y[5]) >> 1;
        x2 = (y[2] + y[6]) >> 1;
        x3 = (y[1] + y[7]) >> 1;
        x4 = (y[0] + y[8]) >> 1;
        x5 = (y[9] - y[15]) >> 1;
        x6 = (y[10] - y[14]) >> 1;
        x7 = (y[11] - y[13]) >> 1;
        temp = x0;
        x0 = mul15(COS_PI_4, x0 + x4);
        x4 = mul15(COS_PI_4, temp - x4);
        x2 -= x6;
        x6 = (int32_t) ((uint32_t) x6 << 1);
        x6 = mul15(COS_PI_4, x6);
        temp = x2;
        x2 = mul15(COS_PI_8, x2 + x6);
        x6 = mul15(COS_3PI_8, temp - x6);
        e0 = x0 + x2;
        e1 = x4 + x6;
        e2 = x4 - x6;
        e3 = x0 - x2;
        x7 = (int32_t) ((uint32_t) x7 << 1);
        x5 = (int32_t) ((uint32_t) x5 << 1) - x7;
        x3 = (int32_t) ((uint32_t) x3 << 1) - x5;
        x1 -= x3 >> 1;
        x5 = mul15(COS_PI_4, x5);
        temp = x1;
        x1 = x1 + x5;
        x5 = temp - x5;
        x3 -= x7;
        x7 = (int32_t) ((uint32_t) x7 << 1);
        x7 = mul15(COS_PI_4, x7);
        temp = x3;
        x3 = mul15(COS_PI_8, x3 + x7);
        x7 = mul15(COS_3PI_8, temp - x7);
        o0 = mul15(COS_PI_16, x1 + x3);
        o1 = mul15(COS_3PI_16, x5 + x7);
        o2 = mul15(COS_5PI_16, x5 - x7);
        o3 = mul15(COS_7PI_16, x1 - x3);
        out[0] = e0 + o0;
        out[1] = e1 + o1;
        out[2] = e2 + o2;
        out[3] = e3 + o3;
        out[7] = e0 - o0;
        out[6] = e1 - o1;
        out[5] = e2 - o2;
        out[4] = e3 - o3;
    }
}

/* SbcAnalysisFilter8: new samples into the history (reversed, as
 * Bluedroid), each block's subbands, the history moved up when it is full */
/* Stereo with L and R the same (many games' sound: Emerald's, Minish
 * Cap's): the frame's samples, and the 72 of each channel's history its
 * first block's window reaches back to, equal channel for channel. Then
 * every window this frame reads is the same for both and R's subbands are
 * L's, bit for bit: analyzed once (half the analysis). */
static int same_channels(const SBC_ENC_PARAMS *p, const int16_t *pcm, int nblk)
{
    const int16_t *x = p->s16X;
    int off = p->EncMaxShiftCounter - p->ShiftCounter, off2 = p->EncMaxShiftCounter + 80, i;
    const uint32_t *hl, *hr;
    if (!((uintptr_t) pcm & 3)) {
        const uint32_t *w = (const uint32_t *) (const void *) pcm;     /* a frame a word: L low, R high */
        for (i = 0; i < nblk * 8; i++)
            if ((w[i] ^ (w[i] >> 16)) & 0xFFFFu)
                return 0;
    } else {
        for (i = 0; i < nblk * 8; i++)
            if (pcm[2 * i] != pcm[2 * i + 1])
                return 0;
    }
    hl = (const uint32_t *) (const void *) (x + off + 8);          /* (word aligned: off is even) */
    hr = (const uint32_t *) (const void *) (x + off2 + off + 8);
    for (i = 0; i < 36; i++)
        if (hl[i] != hr[i])
            return 0;
    return 1;
}

static void analysis(SBC_ENC_PARAMS *p, const int16_t *pcm)
{
    int nch = p->s16NumOfChannels, nblk = p->s16NumOfBlocks, blk, i;
    int32_t *sb = p->s32SbBuffer;
    int16_t *x = p->s16X;
    int max = p->EncMaxShiftCounter, off2 = max + 80;
    int same = nch == 2 && same_channels(p, pcm, nblk);

    for (blk = 0; blk < nblk; blk++) {
        int off = max - p->ShiftCounter;
        if (nch == 1) {
            for (i = 7; i >= 0; i--)
                x[i + off] = *pcm++;
            analyze8(x + off, sb);
            sb += 8;
        } else {
            for (i = 7; i >= 0; i--) {
                x[i + off] = pcm[0];
                x[off2 + i + off] = pcm[1];
                pcm += 2;
            }
            analyze8(x + off, sb);
            if (same) {
                sb[8] = sb[0]; sb[9] = sb[1]; sb[10] = sb[2]; sb[11] = sb[3];
                sb[12] = sb[4]; sb[13] = sb[5]; sb[14] = sb[6]; sb[15] = sb[7];
            }
            else
                analyze8(x + off2 + off, sb + 8);
            sb += 16;
        }
        if (p->ShiftCounter >= max) {
            /* SHIFTUP_X8 / SHIFTUP_X8_2: the oldest 72 samples to the top */
            int shift = 4 + (p->ShiftCounter >> 1);
            int32_t *w = (int32_t *) (void *) (x + max + 78);
            for (i = 0; i < 36; i++, w--)
                *w = *(w - shift);
            if (nch != 1) {
                w = (int32_t *) (void *) (x + (max << 1) + 158);
                for (i = 0; i < 36; i++, w--)
                    *w = *(w - shift);
            }
            p->ShiftCounter = 0;
        } else {
            p->ShiftCounter += 8;
        }
    }
}

/* the least u with m <= 0x8000 << u, at most 15 */
static inline int scale_factor(int32_t m)
{
    int u;
    if (m <= 0x8000)
        return 0;
    u = 17 - __builtin_clz((uint32_t) m - 1);
    return u > 15 ? 15 : u;
}

/* Bluedroid's abs32 and its signed compare: -INT32_MIN stays negative and
 * counts for nothing (only a pathological input gets there) */
static inline int32_t abs_s(int32_t v)
{
    return v >= 0 ? v : (int32_t) (0u - (uint32_t) v);
}

static inline int32_t half_sum(int32_t a, int32_t b)
{
    return (int32_t) ((uint32_t) a + (uint32_t) b) >> 1;
}

static inline int32_t half_diff(int32_t a, int32_t b)
{
    return (int32_t) ((uint32_t) a - (uint32_t) b) >> 1;
}

static const uint8_t crc8[256] = {
#define R1(c) ((c) & 0x80 ? (uint8_t) ((c) << 1 ^ 0x1D) : (uint8_t) ((c) << 1))
#define R8(c) R1(R1(R1(R1(R1(R1(R1(R1(c))))))))
#define T4(i) R8(i), R8(i + 1), R8(i + 2), R8(i + 3)
#define T16(i) T4(i), T4(i + 4), T4(i + 8), T4(i + 12)
    T16(0x00), T16(0x10), T16(0x20), T16(0x30), T16(0x40), T16(0x50), T16(0x60), T16(0x70),
    T16(0x80), T16(0x90), T16(0xA0), T16(0xB0), T16(0xC0), T16(0xD0), T16(0xE0), T16(0xF0),
#undef T16
#undef T4
#undef R8
#undef R1
};

int nbt_sbc_configure(SBC_ENC_PARAMS *p, int blocks, int subbands, int allocation, uint32_t rate, int bitpool,
                      int channel_mode)
{
    int sf = rate == 16000 ? SBC_sf16000 : rate == 32000 ? SBC_sf32000 : rate == 44100 ? SBC_sf44100
           : rate == 48000 ? SBC_sf48000 : -1;
    if (subbands != 8 || (blocks != 4 && blocks != 8 && blocks != 12 && blocks != 16) || sf < 0 ||
        (allocation != SBC_LOUDNESS && allocation != SBC_SNR) || channel_mode < SBC_MONO ||
        channel_mode > SBC_JOINT_STEREO || bitpool < 2 || bitpool > 250 ||
        bitpool > (channel_mode <= SBC_DUAL ? 16 : 32) * subbands)
        return -1;
    /* btstack_sbc_bluedroid.c's init_instance (all zero) and configure */
    memset(p, 0, sizeof *p);
    p->s16NumOfBlocks = (SINT16) blocks;
    p->s16NumOfSubBands = (SINT16) subbands;
    p->s16AllocationMethod = (SINT16) allocation;
    p->s16BitPool = (SINT16) bitpool;
    p->mSBCEnabled = 0;
    p->s16ChannelMode = (SINT16) channel_mode;
    p->s16NumOfChannels = channel_mode == SBC_MONO ? 1 : 2;
    p->s16SamplingFreq = (SINT16) sf;
    SBC_Encoder_Init(p);
    return 0;
}

void nbt_sbc_encode(SBC_ENC_PARAMS *p, const int16_t *pcm, uint8_t *out)
{
    int nch = p->s16NumOfChannels, nblk = p->s16NumOfBlocks, n = nch * 8, i, blk;
    int16_t *scf = p->as16ScaleFactor;
    int32_t *sbuf = p->s32SbBuffer;
    unsigned max_bit = 0;
    uint8_t *o;

    if (p->s16NumOfSubBands != 8 || p->mSBCEnabled) {
        p->u16PacketLength = 0;             /* (nbt_sbc_configure sets up no other) */
        return;
    }
    analysis(p, pcm);

    /* scale factors (SBC_Encoder) */
    for (i = 0; i < n; i++) {
        const int32_t *s = sbuf + i;
        int32_t m = 0;
        int u;
        for (blk = 0; blk < nblk; blk++, s += n) {
            int32_t a = abs_s(*s);
            if (a > m)
                m = a;
        }
        u = scale_factor(m);
        scf[i] = (int16_t) u;
        if ((unsigned) u > max_bit)
            max_bit = (unsigned) u;
    }
    if (p->s16ChannelMode == SBC_JOINT_STEREO) {
        int sb;
        for (sb = 0; sb < 7; sb++) {
            int32_t *s = sbuf + sb;
            int32_t ms = 0, md = 0;
            int us, ud;
            for (blk = 0; blk < nblk; blk++, s += 16) {
                int32_t a = abs_s(half_sum(s[0], s[8])), d = abs_s(half_diff(s[0], s[8]));
                if (a > ms)
                    ms = a;
                if (d > md)
                    md = d;
            }
            us = scale_factor(ms);
            ud = scale_factor(md);
            if (scf[sb] + scf[sb + 8] > (int16_t) (us + ud)) {
                if ((unsigned) us > max_bit)
                    max_bit = (unsigned) us;
                if ((unsigned) ud > max_bit)
                    max_bit = (unsigned) ud;
                scf[sb] = (int16_t) us;
                scf[sb + 8] = (int16_t) ud;
                for (blk = 0, s = sbuf + sb; blk < nblk; blk++, s += 16) {
                    int32_t l = s[0], r = s[8];
                    s[0] = half_sum(l, r);
                    s[8] = half_diff(l, r);
                }
                p->as16Join[sb] = 1;
            } else {
                p->as16Join[sb] = 0;
            }
        }
        p->as16Join[7] = 0;
    }
    p->s16MaxBitNeed = (SINT16) max_bit;
    if (p->s16ChannelMode == SBC_STEREO || p->s16ChannelMode == SBC_JOINT_STEREO)
        sbc_enc_bit_alloc_ste(p);
    else
        sbc_enc_bit_alloc_mono(p);

    /* EncPacking: header, joint bits, scale factors, samples */
    o = out;
    *o++ = 0x9C;
    *o++ = (uint8_t) p->FrameHeader;
    *o++ = (uint8_t) p->s16BitPool;
    o++;                                    /* (the CRC) */
    {
        uint32_t acc = 0;                   /* bits not yet out, at its bottom */
        int have = 0, any = 0;
        const int16_t *bits = p->as16Bits;
        if (p->s16ChannelMode == SBC_JOINT_STEREO) {
            for (i = 0; i < 8; i++)
                acc = acc << 1 | (uint32_t) (p->as16Join[i] & 1);
            *o++ = (uint8_t) acc;
            acc = 0;
        }
        for (i = 0; i < n; i += 2)
            *o++ = (uint8_t) (scf[i] << 4 | (scf[i + 1] & 15));
        /* the subbands with bits, their quantizer's constants, once a frame */
        {
            uint8_t idx[16], nbs[16], shs[16];
            int32_t offs[16], levs[16];
            int m = 0, j;
            for (i = 0; i < n; i++)
                if (bits[i]) {
                    idx[m] = (uint8_t) i;
                    nbs[m] = (uint8_t) bits[i];
                    shs[m] = (uint8_t) (scf[i] + 14);
                    offs[m] = (int32_t) (1u << (scf[i] + 13));
                    levs[m] = (int32_t) ((1u << bits[i]) - 1);
                    m++;
                }
            any = m > 0;
            for (blk = 0; blk < nblk; blk++) {
                const int32_t *s = sbuf + blk * n;
                for (j = 0; j < m; j++) {
                    int nb = nbs[j];
                    int64_t prod = (int64_t) ((s[idx[j]] >> 2) + offs[j]) * levs[j];
                    uint32_t q = (uint32_t) ((uint64_t) prod >> shs[j]) & 0xFFFFu;
                    acc = acc << nb | q;
                    have += nb;
                    if (have >= 16) {           /* (two bytes out: at most 15 + 16 bits held) */
                        have -= 8;
                        *o++ = (uint8_t) (acc >> have);
                        have -= 8;
                        *o++ = (uint8_t) (acc >> have);
                    }
                }
            }
            while (have >= 8) {
                have -= 8;
                *o++ = (uint8_t) (acc >> have);
            }
        }
        if (have)
            *o++ = (uint8_t) (acc << (8 - have));
        else if (!any)
            *o++ = 0;                       /* (no sample bits at all: Bluedroid's last byte is an empty one) */
        p->u16PacketLength = (uint16_t) (o - out);
    }
    /* the CRC: bytes 1 and 2, then from 4 the joint bits and scale factors */
    {
        unsigned crc = crc8[0x0F ^ out[1]], end = 4 + (unsigned) (n >> 1) + (p->s16ChannelMode == SBC_JOINT_STEREO);
        unsigned k;
        crc = crc8[crc ^ out[2]];
        for (k = 4; k < end; k++)
            crc = crc8[crc ^ out[k]];
        out[3] = (uint8_t) crc;
    }
    p->pu8NextPacket = out + p->u16PacketLength;
}
