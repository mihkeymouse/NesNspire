/*===================================================================*/
/*                                                                   */
/*  InfoNES_pAPU.h : InfoNES Sound Emulation Function                */
/*                                                                   */
/*  2000/05/29  InfoNES Project ( based on DarcNES and NesterJ )     */
/*                                                                   */
/*===================================================================*/

#ifndef InfoNES_PAPU_H_INCLUDED
#define InfoNES_PAPU_H_INCLUDED

/*-------------------------------------------------------------------*/
/*  Macros                                                           */
/*-------------------------------------------------------------------*/

/*-------------------------------------------------------------------*/
/* Rectangle Wave #1 and #2 ( p: the channel's ApuPulse_t )          */
/* Reg0: 0-3=Volume / envelope period, 4=Constant volume,            */
/*       5=Envelope loop and length counter halt, 6-7=Duty Cycle     */
/* Reg1: 0-2=sweep shifts, 3=sweep down, 4-6=sweep period, 7=sweep on */
/* Reg2: 8 bits of freq                                              */
/* Reg3: 0-2=high freq, 7-3=length counter                           */
/*-------------------------------------------------------------------*/
#define ApuPulseVol( p )          ( (p)->Reg[0] & 0x0f )
#define ApuPulseConst( p )        ( (p)->Reg[0] & 0x10 )
#define ApuPulseHold( p )         ( (p)->Reg[0] & 0x20 )
#define ApuPulseSweepDown( p )    ( (p)->Reg[1] & 0x08 )
#define ApuPulseFreqLimit( p )    ( ApuFreqLimit[ ( (p)->Reg[1] & 0x07 ) ] )
/* No sound comes out at the eight shortest periods, nor at a period from
   which a sweep up would leave the 11 bits ( whether it sweeps or not ) */
#define ApuPulseMuted( p )        ( (p)->Freq < 8 || ( !ApuPulseSweepDown( p ) && (p)->Freq > ApuPulseFreqLimit( p ) ) )

/*-------------------------------------------------------------------*/
/* Triangle Wave                                                     */
/* Reg0: 7=Length counter halt and linear counter control,           */
/*       6-0=Linear counter                                          */
/* Reg2: 8 bits of freq                                              */
/* Reg3: 0-2=high freq, 7-3=length counter                           */
/*-------------------------------------------------------------------*/
#define ApuC3Holdnote       ( ApuC3a & 0x80 )
#define ApuC3LinearLength   ( ApuC3a & 0x7f )
#define ApuC3Freq           ( ( ( (WORD)ApuC3d & 0x07) << 8) + ApuC3c )

/*-------------------------------------------------------------------*/
/* White Noise Channel                                               */
/* Reg0: 0-3=Volume / envelope period, 4=Constant volume,            */
/*       5=Envelope loop and length counter halt                     */
/* Reg2: 7=Short ( 93 steps ), 3-0=Freq Lookup                       */
/* Reg3: 7-3=length counter                                          */
/*-------------------------------------------------------------------*/
#define ApuC4Vol            ( ApuC4a & 0x0f )
#define ApuC4Const          ( ApuC4a & 0x10 )
#define ApuC4Hold           ( ApuC4a & 0x20 )
#define ApuC4Small          ( ApuC4c & 0x80 )

/*-------------------------------------------------------------------*/
/* DPCM Channel                                                      */
/* Reg0: 0-3=Frequency, 6=Looping                                    */
/* Reg1: 0-6=DPCM Value                                              */
/* Reg2: 0-7=Cache Addr                                              */
/* Reg3: 0-7=Cache DMA Length                                        */
/*-------------------------------------------------------------------*/

/*-------------------------------------------------------------------*/
/*  pAPU Event resources                                             */
/*-------------------------------------------------------------------*/

#define APU_EVENT_MAX   15000

struct ApuEvent_t {
  WORD time;                  /* the sample of the sync it is due at */
  BYTE type;
  BYTE data;
};

#define APUET_MASK      0xfc
#define APUET_C1        0x00
#define APUET_W_C1A     0x00
#define APUET_W_C1B     0x01
#define APUET_W_C1C     0x02
#define APUET_W_C1D     0x03
#define APUET_C2        0x04
#define APUET_W_C2A     0x04
#define APUET_W_C2B     0x05
#define APUET_W_C2C     0x06
#define APUET_W_C2D     0x07
#define APUET_C3        0x08
#define APUET_W_C3A     0x08
#define APUET_W_C3B     0x09
#define APUET_W_C3C     0x0a
#define APUET_W_C3D     0x0b
#define APUET_C4        0x0c
#define APUET_W_C4A     0x0c
#define APUET_W_C4B     0x0d
#define APUET_W_C4C     0x0e
#define APUET_W_C4D     0x0f
#define APUET_C5        0x10
#define APUET_W_C5A     0x10
#define APUET_W_C5B     0x11
#define APUET_W_C5C     0x12
#define APUET_W_C5D     0x13
#define APUET_W_CTRL    0x20
#define APUET_SYNC      0x40

/*-------------------------------------------------------------------*/
/*  Function prototypes                                              */
/*-------------------------------------------------------------------*/
typedef void (*ApuWritefunc)(WORD addr, BYTE value);
extern ApuWritefunc pAPUSoundRegs[20];
void ApuWriteControl(WORD addr, BYTE value);

#define InfoNES_pAPUWriteControl(addr,value) \
{ \
  ApuWriteControl(addr,value); \
}

void InfoNES_pAPUInit(void);
void InfoNES_pAPUDone(void);
void InfoNES_pAPUVsync(void);
void InfoNES_pAPURestore( const BYTE *pbyReg );
/* The sample of this sync that is due now ( for a cartridge's own sound ) */
WORD InfoNES_pAPUNow(void);
/* The Disk System's sound channel: the rest of a sync's samples, added to
   the DPCM's ( src/mapper/InfoNES_Mapper_020_Sound.cpp ) */
void Map20_SoundMix( BYTE *pbyWave, unsigned nSamples );

/*-------------------------------------------------------------------*/
/*  pAPU Quality resources                                           */
/*-------------------------------------------------------------------*/

/*-------------------------------------------------------------------*/
/* ApuQuality is used to control the sound playback rate.            */
/* 2 is 22050 Hz.                                                    */
/* 3 is 44100 Hz.                                                    */
/* these values subject to change without notice.                    */
/*-------------------------------------------------------------------*/
extern int ApuQuality;
#define pAPU_QUALITY 3

/*-------------------------------------------------------------------*/
/*  What InfoNES_SoundOutput() is given                              */
/*-------------------------------------------------------------------*/

/* Five channels of unsigned bytes, a sync's samples each. On the NES a
   pulse at volume 15 is 0.113 of the full output, the triangle's swing
   0.128, the noise at volume 15 0.074 and a step of the DPCM's 7 bits
   0.00335; in the bytes these are 255, 255, 165 ( 11 a volume step ) and
   1 / 8: the mix is the sum of the first four and APU_DPCM_WEIGHT times
   the fifth. ( A Disk System game's own channel is added to the fifth:
   0-63 more, src/mapper/InfoNES_Mapper_020_Sound.cpp. ) */
#define APU_DPCM_WEIGHT_SHIFT 3
#define APU_MIX( w1, w2, w3, w4, w5 ) \
  ( (int)(w1) + (int)(w2) + (int)(w3) + (int)(w4) + ( (int)(w5) << APU_DPCM_WEIGHT_SHIFT ) )

/*-------------------------------------------------------------------*/
/*  Rectangle Wave #1 and #2 resources                               */
/*-------------------------------------------------------------------*/

/* The volume envelope of a pulse or of the noise */
struct ApuEnv_t
{
  BYTE  Start;                /* the note was started: the decay starts over at the next clock */
  BYTE  Div;
  BYTE  Decay;                /* 15 down to 0: the volume while not constant */
};

struct ApuPulse_t
{
  BYTE  Reg[4];
  BYTE  Atl;                  /* length counter: half frames the note still sounds */
  BYTE  SweepDiv;
  BYTE  SweepReload;
  struct ApuEnv_t Env;
  DWORD Duty;                 /* high while Index << 3 is below this */
  DWORD Freq;                 /* the period: what was written, and what the sweep made of it */
  DWORD Skip;                 /* Index's step a sample at SkipFreq */
  DWORD SkipFreq;
  DWORD Index;                /* the wave's phase, 29 bits */
};
extern struct ApuPulse_t ApuPulse[2];

#define ApuC1Atl  ( ApuPulse[0].Atl )
#define ApuC2Atl  ( ApuPulse[1].Atl )

/*-------------------------------------------------------------------*/
/*  Triangle Wave resources                                          */
/*-------------------------------------------------------------------*/

extern BYTE  ApuC3Atl;

/*-------------------------------------------------------------------*/
/*  Noise resources                                                  */
/*-------------------------------------------------------------------*/

extern BYTE  ApuC4Atl;

/*-------------------------------------------------------------------*/
/*  DPCM resources                                                   */
/*-------------------------------------------------------------------*/

extern int   ApuC5DmaLength;

#endif /* InfoNES_PAPU_H_INCLUDED */

/*
 * End of InfoNES_pAPU.h
 */
