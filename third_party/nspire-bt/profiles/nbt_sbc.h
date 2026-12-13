/* nspire-bt profiles: the SBC encoder's frame, fast on the ARM926 and bit
 * for bit Bluedroid's (nbt_sbc.c). */
#ifndef NBT_SBC_H
#define NBT_SBC_H

#include <stdint.h>
#include "sbc_encoder.h"

/* p set up as BTstack's bluedroid configure does (the same bytes come out),
 * 8 subbands only: 0, or -1 for a configuration it doesn't take.
 * allocation SBC_LOUDNESS / SBC_SNR, channel_mode SBC_MONO .. SBC_JOINT_STEREO. */
int nbt_sbc_configure(SBC_ENC_PARAMS *p, int blocks, int subbands, int allocation, uint32_t rate, int bitpool,
                      int channel_mode);
/* One SBC frame of p's configuration from pcm (interleaved when stereo)
 * into out, as SBC_Encoder(p) would write it; p->u16PacketLength is its
 * length (0: not a configuration nbt_sbc_configure takes). */
void nbt_sbc_encode(SBC_ENC_PARAMS *p, const int16_t *pcm, uint8_t *out);

#endif
