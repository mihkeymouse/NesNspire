/*===================================================================*/
/*                                                                   */
/*  InfoNES_pAPU.cpp : InfoNES Sound Emulation Function              */
/*                                                                   */
/*  2000/05/29  InfoNES Project ( based on DarcNES and NesterJ )     */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/*  Include files                                                    */
/*-------------------------------------------------------------------*/
#include <stdint.h>
#include "K6502.h"
#include "K6502_rw.h"
#include "InfoNES_System.h"
#include "InfoNES_pAPU.h"

NES_DATA_AT( 0 )

/*-------------------------------------------------------------------*/
/*   What the chip does                                              */
/*-------------------------------------------------------------------*/

/* The five channels as the NES has them:

   - the two pulses and the noise have a volume envelope ( a decay from 15
     to 0, a step every 1 to 16 quarter frames, once or over and over ) or
     a constant volume;
   - the pulses have a sweep, which moves the period up or down by a part
     of itself every 1 to 8 half frames, and are silent at a period that
     is too short or from which a sweep up would overflow;
   - the pulses, the triangle and the noise have a length counter, which
     ends the note after 2 to 254 half frames unless it is halted;
   - the triangle has a linear counter as well, a second end of the note,
     in quarter frames;
   - the noise is a 15 bit shift register, stepped at the channel's rate,
     with its feedback from bit 1 or, for the short metallic one, bit 6;
   - the DPCM channel plays 1 bit deltas from the program's memory.

   A video frame, which is a sync here, has four quarter frames; the
   second and the fourth are the half frames as well. ( The chip's own
   frame counter runs at very nearly this rate and can be set to five
   steps; that is not told apart. )

   Before this the envelopes and the sweeps stood still, the triangle's
   counters ran in samples, the noise stepped at a 32nd and the DPCM at a
   tenth of their rates, a silenced pulse or triangle left the last wave
   in its buffer to be played again every frame, and every write was
   heard at the frame's start. */

/*-------------------------------------------------------------------*/
/*   APU Event resources                                             */
/*-------------------------------------------------------------------*/

struct ApuEvent_t ApuEventQueue[ APU_EVENT_MAX ];
int  cur_event;
static WORD ApuSyncLine;            /* PPU_Scanline at the last sync */

/*-------------------------------------------------------------------*/
/*   APU Quality resources                                           */
/*-------------------------------------------------------------------*/

int ApuQuality;

#if pAPU_QUALITY == 2
#define APU_SAMPLES           367                   /* samples per sync */
#define APU_SAMPLE_RATE       22050
#elif pAPU_QUALITY == 3
#define APU_SAMPLES           735                   /* 44100 / 60 */
#define APU_SAMPLE_RATE       44100
#else
#error "pAPU_QUALITY: 2 or 3"
#endif

/* The CPU cycles in a sample << 16: a sync is a video frame, 29780.5 cycles */
#define APU_CPS               ( (DWORD)( 59561u * 32768u / APU_SAMPLES ) )
/* What a wave's phase ( 29 bits a period ) steps by in a sample, at a
   period of 32 CPU cycles */
#define APU_MAGIC             ( APU_CPS << 8 )
#define APU_PHASE_MASK        0x1fffffff

/* The scanlines of a frame */
#define APU_LINES             262

/*-------------------------------------------------------------------*/
/*   APU Register Write Functions                                    */
/*-------------------------------------------------------------------*/

/* The sample of this sync that is due now: the scanlines since the sync,
   as samples */
static inline WORD ApuNow()
{
  int lines = (int)PPU_Scanline - (int)ApuSyncLine;

  if ( lines < 0 )
    lines += APU_LINES;
  if ( (unsigned)lines >= APU_LINES )
    lines = APU_LINES - 1;
  return (WORD)( ( (DWORD)lines * ( ( APU_SAMPLES << 16 ) / APU_LINES ) ) >> 16 );
}

WORD InfoNES_pAPUNow(void)
{
  return ApuNow();
}

/* Queues a write to one of the sound registers $4000-$4013: the event's
   type is the register's number ( APUET_W_C1A to APUET_W_C5D ) */
void ApuWriteSound(WORD addr, BYTE value)
{
  if ( cur_event >= APU_EVENT_MAX )
    return;
  ApuEventQueue[cur_event].time = ApuNow();
  ApuEventQueue[cur_event].type = addr & 0x1f;
  ApuEventQueue[cur_event].data = value;
  cur_event++;
}

void ApuWriteControl(WORD addr, BYTE value)
{
  if ( cur_event >= APU_EVENT_MAX )
    return;
  ApuEventQueue[cur_event].time = ApuNow();
  ApuEventQueue[cur_event].type = APUET_W_CTRL;
  ApuEventQueue[cur_event].data = value;
  cur_event++;
}

ApuWritefunc pAPUSoundRegs[20] = 
{
  ApuWriteSound, ApuWriteSound, ApuWriteSound, ApuWriteSound,     /* Rectangle #1 */
  ApuWriteSound, ApuWriteSound, ApuWriteSound, ApuWriteSound,     /* Rectangle #2 */
  ApuWriteSound, ApuWriteSound, ApuWriteSound, ApuWriteSound,     /* Triangle */
  ApuWriteSound, ApuWriteSound, ApuWriteSound, ApuWriteSound,     /* Noise */
  ApuWriteSound, ApuWriteSound, ApuWriteSound, ApuWriteSound,     /* DPCM */
};

/*-------------------------------------------------------------------*/
/*   APU resources                                                   */
/*-------------------------------------------------------------------*/

/* A sync's samples of each channel. They are kept in words: four samples
   are stored at once, the first in a word's lowest byte. */
#if defined( __BYTE_ORDER__ ) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "InfoNES_pAPU.cpp packs four samples into a little-endian word"
#endif
static DWORD ApuWaveWords[5][ ( APU_SAMPLES + 3 ) / 4 ];
#define ApuWave( ch )         ( (BYTE *)ApuWaveWords[ ch ] )

/* The value all the samples of a channel's buffer hold; -1: not all the same.
   ( InfoNES_SoundOutput only reads the buffers. ) */
static int ApuWaveAll[5];

BYTE ApuCtrl;                       /* $4015 as written: the channels that are on */

/*-------------------------------------------------------------------*/
/*  Rectangle Wave #1 and #2 resources                               */
/*-------------------------------------------------------------------*/
struct ApuPulse_t ApuPulse[2];

/*-------------------------------------------------------------------*/
/*  Triangle Wave resources                                          */
/*-------------------------------------------------------------------*/
BYTE ApuC3a, ApuC3b, ApuC3c, ApuC3d;

DWORD ApuC3Skip;                    /* the phase's step at ApuC3SkipFreq */
DWORD ApuC3SkipFreq;
DWORD ApuC3Index;
BYTE  ApuC3Atl;                     /* length counter */
BYTE  ApuC3Llc;                     /* linear counter */
BYTE  ApuC3LlcReload;

/*-------------------------------------------------------------------*/
/*  Noise resources                                                  */
/*-------------------------------------------------------------------*/
BYTE ApuC4a, ApuC4b, ApuC4c, ApuC4d;

DWORD ApuC4Sr;                      /* Shift register: 15 bits, never 0 */
DWORD ApuC4Index;                   /* how far the next step is: a fraction, 32 bits */
BYTE  ApuC4Atl;
struct ApuEnv_t ApuC4Env;

/*-------------------------------------------------------------------*/
/*  DPCM resources                                                   */
/*-------------------------------------------------------------------*/
BYTE  ApuC5Reg[4];
BYTE  ApuC5Enable;
BYTE  ApuC5Looping;
BYTE  ApuC5CurByte;
BYTE  ApuC5DpcmValue;

int   ApuC5Freq;
int   ApuC5Phaseacc;

WORD  ApuC5Address, ApuC5CacheAddr;
int   ApuC5DmaLength, ApuC5CacheDmaLength;

/*-------------------------------------------------------------------*/
/*  Wave Data                                                        */
/*-------------------------------------------------------------------*/

/* A rectangular wave is 0x11 for the first 28, 24, 16 or 8 of its 32 steps
   and 0 for the rest: it is high while its phase << 3 is below this. ( The
   NES's are high for an 8th, a 4th, a half and three 4ths: the same sound,
   the first two upside down. ) */
static const DWORD ApuPulseDuty[4] =
{
  (DWORD)28 << 27, (DWORD)24 << 27, (DWORD)16 << 27, (DWORD)8 << 27,
};

static const BYTE triangle_50[0x20] = {
  0x00, 0x10, 0x20, 0x30,
  0x40, 0x50, 0x60, 0x70,
  0x80, 0x90, 0xa0, 0xb0,
  0xc0, 0xd0, 0xe0, 0xf0,
  0xff, 0xef, 0xdf, 0xcf,
  0xbf, 0xaf, 0x9f, 0x8f,
  0x7f, 0x6f, 0x5f, 0x4f,
  0x3f, 0x2f, 0x1f, 0x0f,
};

/* A step of the noise's volume in its bytes ( InfoNES_pAPU.h, APU_MIX ) */
#define APU_NOISE_LEVEL 11

/*-------------------------------------------------------------------*/
/*  Length Counter Data: half frames                                 */
/*-------------------------------------------------------------------*/
static const BYTE ApuAtl[0x20] = 
{
  10, 254, 20,  2, 40,  4, 80,  6, 160,  8, 60, 10, 14, 12, 26, 14,
  12,  16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30,
};

/*-------------------------------------------------------------------*/
/* Frequency Limit of Rectangle Channels                             */
/*-------------------------------------------------------------------*/
static const WORD ApuFreqLimit[8] = 
{
   0x3FF, 0x555, 0x666, 0x71C, 0x787, 0x7C1, 0x7E0, 0x7F0
};

/*-------------------------------------------------------------------*/
/* Noise Frequency Lookup Table                                      */
/*-------------------------------------------------------------------*/

/* The CPU cycles between two steps of the shift register */
static const WORD ApuNoisePeriod[ 16 ] =
{
     4,    8,   16,   32,   64,   96,  128,  160,
   202,  254,  380,  508,  762, 1016, 2034, 4068
};
/* The steps in a sample: << 16 for every period, and << 32 for those with
   less than one ( 0 for the others ) */
#define APU_NOISE_SKIP16( period )  ( APU_CPS / ( period ) )
#define APU_NOISE_SKIP32( period )  \
  ( ( (DWORD)( period ) << 16 ) > APU_CPS ? (DWORD)( ( (unsigned long long)APU_CPS << 16 ) / ( period ) ) : 0 )
static const DWORD ApuNoiseSkip16[ 16 ] =
{
  APU_NOISE_SKIP16(    4 ), APU_NOISE_SKIP16(    8 ), APU_NOISE_SKIP16(   16 ), APU_NOISE_SKIP16(   32 ),
  APU_NOISE_SKIP16(   64 ), APU_NOISE_SKIP16(   96 ), APU_NOISE_SKIP16(  128 ), APU_NOISE_SKIP16(  160 ),
  APU_NOISE_SKIP16(  202 ), APU_NOISE_SKIP16(  254 ), APU_NOISE_SKIP16(  380 ), APU_NOISE_SKIP16(  508 ),
  APU_NOISE_SKIP16(  762 ), APU_NOISE_SKIP16( 1016 ), APU_NOISE_SKIP16( 2034 ), APU_NOISE_SKIP16( 4068 ),
};
static const DWORD ApuNoiseSkip32[ 16 ] =
{
  APU_NOISE_SKIP32(    4 ), APU_NOISE_SKIP32(    8 ), APU_NOISE_SKIP32(   16 ), APU_NOISE_SKIP32(   32 ),
  APU_NOISE_SKIP32(   64 ), APU_NOISE_SKIP32(   96 ), APU_NOISE_SKIP32(  128 ), APU_NOISE_SKIP32(  160 ),
  APU_NOISE_SKIP32(  202 ), APU_NOISE_SKIP32(  254 ), APU_NOISE_SKIP32(  380 ), APU_NOISE_SKIP32(  508 ),
  APU_NOISE_SKIP32(  762 ), APU_NOISE_SKIP32( 1016 ), APU_NOISE_SKIP32( 2034 ), APU_NOISE_SKIP32( 4068 ),
};

/*-------------------------------------------------------------------*/
/* DMC Transfer Clocks Table                                          */
/*-------------------------------------------------------------------*/
static const DWORD ApuDpcmCycles[ 16 ] = 
{
  428, 380, 340, 320, 286, 254, 226, 214,
  190, 160, 142, 128, 106,  84,  72,  54
};

/*===================================================================*/
/*                                                                   */
/*      Rendering                                                    */
/*                                                                   */
/*===================================================================*/

/* InfoNES_pAPUVsync cuts a channel's samples of a sync into spans at the
   samples where queued writes to its registers take effect and at the
   quarter frames. Within a
   span a channel's registers, volume and period stand still, so each of
   the functions below first settles what does not change from sample to
   sample and then only steps the phase. */

/*-------------------------------------------------------------------*/
/* Gives samples [ from, to ) of a channel one value. A buffer that  */
/* holds that value all over is left alone: a channel that stays     */
/* silent costs nothing.                                             */
/*-------------------------------------------------------------------*/
static __attribute__((noinline)) void ApuFill( int ch, unsigned int from, unsigned int to, int value )
{
  if ( ApuWaveAll[ ch ] == value || from == to )
    return;
  InfoNES_MemorySet( ApuWave( ch ) + from, value, to - from );
  ApuWaveAll[ ch ] = ( from == 0 && to == APU_SAMPLES ) ? value : -1;
}

/* True where the samples from p up to e are to be stored one at a time: up
   to a word boundary, and the last ones that do not fill a word */
#define APU_BYTEWISE( p, e )  ( p < e && ( ( (uintptr_t)p & 3 ) || e - p < 4 ) )

/*-------------------------------------------------------------------*/
/* Rendering rectangular wave #1 ( ch 0 ) or #2 ( ch 1 )             */
/*-------------------------------------------------------------------*/
static __attribute__((noinline)) void ApuRenderingPulse( int ch, unsigned int from, unsigned int to )
{
  struct ApuPulse_t *c = &ApuPulse[ ch ];

  /* The wave's high level, as much of it as a sample holds */
  DWORD high = 0x11 * ( ApuPulseConst( c ) ? ApuPulseVol( c ) : c->Env.Decay );

  /* ( the length counter is 0 while the channel is off ) */
  if ( !c->Atl || !high || ApuPulseMuted( c ) )
  {
    ApuFill( ch, from, to, 0 );
    return;
  }

  if ( c->SkipFreq != c->Freq )
  {
    c->SkipFreq = c->Freq;
    c->Skip = ( APU_MAGIC / ( c->Freq + 1 ) ) << 1;
  }

  /* Wave Rendering: the phase is kept << 3 here, so that it wraps by itself */
  BYTE *p = ApuWave( ch ) + from, *e = ApuWave( ch ) + to;
  DWORD index = c->Index << 3, skip = c->Skip << 3, duty = c->Duty;
  const DWORD high4 = high * 0x01010101, skip4 = skip << 2;

  /* A whole word is high if the phase is still below duty four steps on
     ( index < highend ), and low if the phase is at duty or above and does
     not wrap in four steps ( index - duty < lowspan ). Neither is looked
     for at the three shortest periods, where four steps overflow. */
  DWORD highend = 0, lowspan = 0;
  if ( skip < ( (DWORD)1 << 30 ) )
  {
    if ( duty > skip4 )
      highend = duty - skip4;
    if ( 0 - skip4 > duty )
      lowspan = 0 - skip4 - duty;
  }

  ApuWaveAll[ ch ] = -1;
  for (;;)
  {
    while ( APU_BYTEWISE( p, e ) )
    {
      index += skip;
      *p++ = index < duty ? high : 0;
    }
    if ( p == e )
      break;
    BYTE *const last = e - 4;       /* where the last whole word is */
    do
    {
      if ( index < highend )
      {
        do
        {
          *(DWORD *)p = high4;
          p += 4;
          index += skip4;
        } while ( index < highend && p <= last );
      }
      else if ( index - duty < lowspan )
      {
        DWORD low = index - duty;
        do
        {
          *(DWORD *)p = 0;
          p += 4;
          low += skip4;
        } while ( low < lowspan && p <= last );
        index = low + duty;
      }
      else
      {
        /* A word with an edge */
        DWORD w = 0;
        index += skip; if ( index < duty ) w  = 0x000000ff;
        index += skip; if ( index < duty ) w |= 0x0000ff00;
        index += skip; if ( index < duty ) w |= 0x00ff0000;
        index += skip; if ( index < duty ) w |= 0xff000000;
        *(DWORD *)p = w & high4;
        p += 4;
      }
    } while ( p <= last );
  }
  c->Index = index >> 3;
}

/*-------------------------------------------------------------------*/
/* Rendering triangle wave #3                                        */
/*-------------------------------------------------------------------*/
static __attribute__((noinline)) void ApuRenderingTriangle( unsigned int from, unsigned int to )
{
  /* A triangle that is stopped keeps the level it is at ( at the two
     shortest periods it is too fast to hear and to step ) */
  if ( !ApuC3Atl || !ApuC3Llc || ApuC3Freq < 2 )
  {
    ApuFill( 2, from, to, triangle_50[ ApuC3Index >> 24 ] );
    return;
  }

  if ( ApuC3SkipFreq != (DWORD)ApuC3Freq )
  {
    ApuC3SkipFreq = ApuC3Freq;
    ApuC3Skip = APU_MAGIC / ( ApuC3SkipFreq + 1 );
  }

  /* Wave Rendering: the phase is kept << 3 here, so that it wraps by itself */
  BYTE *p = ApuWave( 2 ) + from, *e = ApuWave( 2 ) + to;
  DWORD index = ApuC3Index << 3, skip = ApuC3Skip << 3;

  ApuWaveAll[ 2 ] = -1;
  for (;;)
  {
    while ( APU_BYTEWISE( p, e ) )
    {
      index += skip;
      *p++ = triangle_50[ index >> 27 ];
    }
    if ( p == e )
      break;
    do
    {
      DWORD w;
      index += skip; w  = triangle_50[ index >> 27 ];
      index += skip; w |= (DWORD)triangle_50[ index >> 27 ] << 8;
      index += skip; w |= (DWORD)triangle_50[ index >> 27 ] << 16;
      index += skip; w |= (DWORD)triangle_50[ index >> 27 ] << 24;
      *(DWORD *)p = w;
      p += 4;
    } while ( e - p >= 4 );
  }
  ApuC3Index = index >> 3;
}

/*-------------------------------------------------------------------*/
/* Rendering noise channel #4                                        */
/*-------------------------------------------------------------------*/

static __attribute__((noinline)) void ApuRenderingNoise( unsigned int from, unsigned int to )
{
  const DWORD vol = APU_NOISE_LEVEL * ( ApuC4Const ? ApuC4Vol : ApuC4Env.Decay );

  /* ( A silent noise does not step its register: nobody can tell ) */
  if ( !ApuC4Atl || !vol )
  {
    ApuFill( 3, from, to, 0 );
    return;
  }

  /* k steps of the shift register at once: each takes the lowest bit out
     and puts bit 0 ^ bit `tap` in at the top. The bits that go in come
     from bits that were there before as long as k is at most 15 - tap. */
  const unsigned int tap = ApuC4Small ? 6 : 1;
#define APU_NOISE_SHIFT( k ) \
  sr = ( sr >> ( k ) ) | ( ( ( sr ^ ( sr >> tap ) ) & ( ( (DWORD)1 << ( k ) ) - 1 ) ) << ( 15 - ( k ) ) );

  BYTE *p = ApuWave( 3 ) + from, *e = ApuWave( 3 ) + to;
  DWORD sr = ApuC4Sr;
  DWORD skip = ApuNoiseSkip32[ ApuC4c & 0x0f ];

  ApuWaveAll[ 3 ] = -1;
  if ( !skip )
  {
    /* A step or more a sample */
    const DWORD skip16 = ApuNoiseSkip16[ ApuC4c & 0x0f ];
    const unsigned int most = 15 - tap;
    DWORD frac = ApuC4Index >> 16;

    do
    {
      frac += skip16;
      unsigned int steps = frac >> 16;
      frac &= 0xffff;
      while ( steps > most )
      {
        APU_NOISE_SHIFT( most )
        steps -= most;
      }
      APU_NOISE_SHIFT( steps )
      *p++ = ( sr & 1 ) ? 0 : (BYTE)vol;
    } while ( p != e );
    ApuC4Index = frac << 16;
    ApuC4Sr = sr;
    return;
  }

  /* Less than a step a sample: a step where the phase wraps.
     out4 is the sample the shift register gives, in each byte. */
  DWORD index = ApuC4Index;
  const DWORD vol4 = vol * 0x01010101;
  DWORD out4 = ( sr & 1 ) ? 0 : vol4;
  /* four steps of the phase do not overflow, and the phase can take them from `room` down */
  const int ahead = skip < ( (DWORD)1 << 30 );
  const DWORD skip4 = skip << 2;
  const DWORD room = ~skip4;

#define APU_NOISE_STEP( wrapped ) \
  index += skip; \
  if ( index < skip ) \
  { \
    APU_NOISE_SHIFT( 1 ) \
    out4 = ( sr & 1 ) ? 0 : vol4; \
    wrapped; \
  }

  for (;;)
  {
    while ( APU_BYTEWISE( p, e ) )
    {
      APU_NOISE_STEP( ; )
      *p++ = (BYTE)out4;
    }
    if ( p == e )
      break;
    BYTE *const last = e - 4;       /* where the last whole word is */
    do
    {
      if ( ahead && index <= room )
      {
        /* No wrap in the next four samples */
        do
        {
          *(DWORD *)p = out4;
          p += 4;
          index += skip4;
        } while ( index <= room && p <= last );
      }
      else
      {
        /* The samples from a wrap on take the new value */
        DWORD w = out4;
        APU_NOISE_STEP( w = out4 )
        APU_NOISE_STEP( w ^= ( w ^ out4 ) & 0xffffff00 )
        APU_NOISE_STEP( w ^= ( w ^ out4 ) & 0xffff0000 )
        APU_NOISE_STEP( w ^= ( w ^ out4 ) & 0xff000000 )
        *(DWORD *)p = w;
        p += 4;
      }
    } while ( p <= last );
  }
  ApuC4Index = index;
  ApuC4Sr = sr;
}

/*-------------------------------------------------------------------*/
/* Rendering DPCM channel #5                                         */
/*-------------------------------------------------------------------*/
static __attribute__((noinline)) void ApuRenderingDpcm( unsigned int from, unsigned int to )
{
  /* ( the level is there whether the channel is on or not: a program may
       play samples by writing the level itself ) */
  const DWORD low = ApuC5Reg[1] & 0x01;
  int length = ApuC5DmaLength;

  if ( !length )
  {
    /* No transfer: the value stays */
    ApuFill( 4, from, to, low + ( ApuC5DpcmValue << 1 ) );
    return;
  }

  int phase = ApuC5Phaseacc;
  const int freq = ApuC5Freq;
  unsigned int address = ApuC5Address, byte = ApuC5CurByte, value = ApuC5DpcmValue;
  BYTE *p = ApuWave( 4 ) + from, *const e = ApuWave( 4 ) + to;
  DWORD out = low + ( value << 1 );

  ApuWaveAll[ 4 ] = -1;
  do
  {
    /* A sample: the bits that are due in it move the level, a step each */
    phase -= (int)APU_CPS;
    if ( phase < 0 )
    {
      do
      {
        phase += freq;
        if ( !( length & 7 ) )
        {
          ApuC5DmaLength = length;          /* what a read of $4015 tells */
          byte = K6502_Read( address );
          if ( 0xFFFF == address )
            address = 0x8000;
          else
            address++;
        }
        if ( !( --length ) )
        {
          if ( ApuC5Looping )
          {
            address = ApuC5CacheAddr;
            length = ApuC5CacheDmaLength;
          } else {
            ApuC5Enable = 0;
            break;
          }
        }

        // positive delta
        if ( byte & ( 1 << ( ( length & 7 ) ^ 7 ) ) )
        {
          if ( value < 0x3F )
            value += 1;
        } else {
          // negative delta
          if ( value > 0 )
            value -= 1;
        }
      } while ( phase < 0 );
      out = low + ( value << 1 );

      if ( !length )
      {
        /* The transfer is over: the value stays for the samples that are left */
        InfoNES_MemorySet( p, (int)out, e - p );
        break;
      }
    }
    *p++ = (BYTE)out;
  } while ( p != e );

  ApuC5DmaLength = length;
  ApuC5Phaseacc = phase;
  ApuC5Address = address;
  ApuC5CurByte = byte;
  ApuC5DpcmValue = value;
}

/*===================================================================*/
/*                                                                   */
/*     The quarter and the half frames                               */
/*                                                                   */
/*===================================================================*/

static void ApuClockEnv( struct ApuEnv_t *env, BYTE reg0 )
{
  if ( env->Start )
  {
    env->Start = 0;
    env->Decay = 15;
    env->Div = reg0 & 0x0f;
  }
  else if ( env->Div )
    env->Div--;
  else
  {
    env->Div = reg0 & 0x0f;
    if ( env->Decay )
      env->Decay--;
    else if ( reg0 & 0x20 )
      env->Decay = 15;
  }
}

/* The envelopes and the triangle's linear counter */
static __attribute__((noinline)) void ApuClockQuarter()
{
  ApuClockEnv( &ApuPulse[0].Env, ApuPulse[0].Reg[0] );
  ApuClockEnv( &ApuPulse[1].Env, ApuPulse[1].Reg[0] );
  ApuClockEnv( &ApuC4Env, ApuC4a );

  if ( ApuC3LlcReload )
    ApuC3Llc = ApuC3LinearLength;
  else if ( ApuC3Llc )
    ApuC3Llc--;
  if ( !ApuC3Holdnote )
    ApuC3LlcReload = 0;
}

/* The length counters and the sweeps */
static __attribute__((noinline)) void ApuClockHalf()
{
  for ( int ch = 0; ch < 2; ch++ )
  {
    struct ApuPulse_t *c = &ApuPulse[ ch ];

    if ( c->Atl && !ApuPulseHold( c ) )
      c->Atl--;

    const DWORD shift = c->Reg[1] & 0x07;
    if ( !c->SweepDiv && ( c->Reg[1] & 0x80 ) && shift && !ApuPulseMuted( c ) )
    {
      /* ( down: the first pulse goes one further than the second; the
           period is 8 or more here and the change at most half of it ) */
      const DWORD change = c->Freq >> shift;
      if ( ApuPulseSweepDown( c ) )
        c->Freq -= change + ( ch == 0 );
      else
        c->Freq += change;
    }
    if ( !c->SweepDiv || c->SweepReload )
    {
      c->SweepDiv = ( c->Reg[1] >> 4 ) & 0x07;
      c->SweepReload = 0;
    }
    else
      c->SweepDiv--;
  }

  if ( ApuC3Atl && !ApuC3Holdnote )
    ApuC3Atl--;
  if ( ApuC4Atl && !ApuC4Hold )
    ApuC4Atl--;
}

/*===================================================================*/
/*                                                                   */
/*     ApuWriteRegister() : A queued register write takes effect     */
/*                                                                   */
/*===================================================================*/

static __attribute__((noinline)) void ApuWriteRegister( unsigned int type, BYTE data )
{
  switch ( type >> 2 )
  {
  case APUET_C1 >> 2:
  case APUET_C2 >> 2:
    {
      struct ApuPulse_t *c = &ApuPulse[ type >> 2 ];

      c->Reg[ type & 3 ] = data;
      switch ( type & 3 )
      {
      case 0:
        c->Duty = ApuPulseDuty[ data >> 6 ];
        break;

      case 1:
        c->SweepReload = 1;
        break;

      case 2:
        c->Freq = ( c->Freq & 0x700 ) | data;
        break;

      case 3:
        c->Freq = ( c->Freq & 0x0ff ) | ( (DWORD)( data & 0x07 ) << 8 );
        if ( ApuCtrl & ( 1 << ( type >> 2 ) ) )
          c->Atl = ApuAtl[ data >> 3 ];
        c->Env.Start = 1;
        break;
      }
    }
    break;

  case APUET_C3 >> 2:
    switch ( type & 3 )
    {
    case 0:
      ApuC3a = data;
      break;

    case 1:
      ApuC3b = data;
      break;

    case 2:
      ApuC3c = data;
      break;

    case 3:
      ApuC3d = data;
      if ( ApuCtrl & 0x04 )
        ApuC3Atl = ApuAtl[ data >> 3 ];
      ApuC3LlcReload = 1;
      break;
    }
    break;

  case APUET_C4 >> 2:
    switch ( type & 3 )
    {
    case 0:
      ApuC4a = data;
      break;

    case 1:
      ApuC4b = data;
      break;

    case 2:
      ApuC4c = data;
      break;

    case 3:
      ApuC4d = data;
      if ( ApuCtrl & 0x08 )
        ApuC4Atl = ApuAtl[ data >> 3 ];
      ApuC4Env.Start = 1;
      break;
    }
    break;

  case APUET_C5 >> 2:
    ApuC5Reg[ type & 3 ] = data;

    switch ( type & 3 )
    {
    case 0:
      ApuC5Freq    = ApuDpcmCycles[ ( data & 0x0F ) ] << 16;
      ApuC5Looping = data & 0x40;
      break;
    case 1:
      ApuC5DpcmValue = ( data & 0x7F ) >> 1;
      break;
    case 2:
      ApuC5CacheAddr = 0xC000 + (WORD)( data << 6 );
      break;
    case 3:
      ApuC5CacheDmaLength = ( ( data << 4 ) + 1 ) << 3;
      break;
    }
    break;

  case APUET_W_CTRL >> 2:
    ApuCtrl = data;

    /* A channel that is off has no note, and takes none */
    if ( !( data & ( 1 << 0 ) ) )
      ApuC1Atl = 0;
    if ( !( data & ( 1 << 1 ) ) )
      ApuC2Atl = 0;
    if ( !( data & ( 1 << 2 ) ) )
      ApuC3Atl = 0;
    if ( !( data & ( 1 << 3 ) ) )
      ApuC4Atl = 0;
    if ( !( data & ( 1 << 4 ) ) ) {
      ApuC5Enable    = 0;
      ApuC5DmaLength = 0;
    } else {
      ApuC5Enable = 0xFF;
      if ( !ApuC5DmaLength ) {
        ApuC5Address   = ApuC5CacheAddr;
        ApuC5DmaLength = ApuC5CacheDmaLength;
      }
    }
    break;
  }
}

/*===================================================================*/
/*                                                                   */
/*     InfoNES_pApuVsync() : Callback Function per Vsync             */
/*                                                                   */
/*===================================================================*/

/* The samples of this sync each channel has so far: a channel is brought
   up to a sample when something of its own changes there ( a write to
   one of its registers, a quarter frame ), not at every write to another
   channel. A program that writes the DPCM level on every scanline cuts
   only that channel into 262 spans. */
static unsigned int ApuDone[5];

static void ApuCatchUp( int ch, unsigned int to )
{
  const unsigned int from = ApuDone[ ch ];

  if ( from >= to )
    return;
  ApuDone[ ch ] = to;
  switch ( ch )
  {
  case 0:
  case 1:
    ApuRenderingPulse( ch, from, to );
    break;
  case 2:
    ApuRenderingTriangle( from, to );
    break;
  case 3:
    ApuRenderingNoise( from, to );
    break;
  default:
    ApuRenderingDpcm( from, to );
    break;
  }
}

/* A queued write takes effect at its sample */
static void ApuEvent( const struct ApuEvent_t *e )
{
  unsigned int to = e->time;

  if ( to > APU_SAMPLES )
    to = APU_SAMPLES;
  if ( e->type == APUET_W_CTRL )
  {
    for ( int ch = 0; ch < 5; ch++ )
      ApuCatchUp( ch, to );
  }
  else
    ApuCatchUp( e->type >> 2, to );
  ApuWriteRegister( e->type, e->data );
}

void InfoNES_pAPUVsync(void)
{
  int event = 0;

  ApuDone[0] = ApuDone[1] = ApuDone[2] = ApuDone[3] = ApuDone[4] = 0;

  /* The four quarter frames: the writes due before each one's end, in the
     order they were queued, then its clock */
  for ( unsigned int quarter = 1; quarter <= 4; quarter++ )
  {
    const unsigned int clock = APU_SAMPLES * quarter / 4;

    for ( ; event < cur_event && ApuEventQueue[event].time < clock; event++ )
      ApuEvent( &ApuEventQueue[event] );

    ApuCatchUp( 0, clock );
    ApuCatchUp( 1, clock );
    ApuCatchUp( 2, clock );
    ApuCatchUp( 3, clock );
    ApuClockQuarter();
    if ( !( quarter & 1 ) )
      ApuClockHalf();
  }
  /* ( none is left: a write's sample is below APU_SAMPLES ) */
  for ( ; event < cur_event; event++ )
    ApuEvent( &ApuEventQueue[event] );
  ApuCatchUp( 4, APU_SAMPLES );
  if ( MapperNo == 20 )
  {
    Map20_SoundMix( ApuWave( 4 ), APU_SAMPLES );
    ApuWaveAll[ 4 ] = -1;
  }

  InfoNES_SoundOutput( APU_SAMPLES, 
		      ApuWave( 0 ), ApuWave( 1 ), ApuWave( 2 ), 
		      ApuWave( 3 ), ApuWave( 4 ) );

  ApuSyncLine = PPU_Scanline;
  cur_event = 0;
}

/*===================================================================*/
/*                                                                   */
/*            InfoNES_pApuInit() : Initialize pApu                   */
/*                                                                   */
/*===================================================================*/

/* The chip as it powers on */
static void ApuReset(void)
{
  /*-------------------------------------------------------------------*/
  /* Initialize Rectangular, Noise Wave's Regs                         */
  /*-------------------------------------------------------------------*/
  ApuCtrl = 0;

  InfoNES_MemorySet( (void *)ApuPulse, 0, sizeof ApuPulse );
  ApuPulse[0].Duty = ApuPulse[1].Duty = ApuPulseDuty[0];        /* what the registers, all 0, say */
  ApuPulse[0].SkipFreq = ApuPulse[1].SkipFreq = ~(DWORD)0;

  ApuC4a = ApuC4b = ApuC4c = ApuC4d = 0;
  ApuC4Index = 0;
  ApuC4Env.Start = ApuC4Env.Div = ApuC4Env.Decay = 0;
  ApuC4Atl = 0;
  ApuC4Sr = 1;

  /*-------------------------------------------------------------------*/
  /*   Initialize Triangle Wave's Regs                                 */
  /*-------------------------------------------------------------------*/
  ApuC3a = ApuC3b = ApuC3c = ApuC3d = 0;
  ApuC3Atl = ApuC3Llc = ApuC3LlcReload = 0;
  ApuC3Index = 0;
  ApuC3SkipFreq = ~(DWORD)0;

  /*-------------------------------------------------------------------*/
  /*   Initialize DPCM's Regs                                          */
  /*-------------------------------------------------------------------*/
  ApuC5Reg[0] = ApuC5Reg[1] = ApuC5Reg[2] = ApuC5Reg[3] = 0;
  ApuC5Enable = ApuC5Looping = ApuC5CurByte = ApuC5DpcmValue = 0;
  /* As the chip powers on: slowest rate, samples start at $C000. ( The
     rate used to be whatever the phase counter of the game before had
     been left at, and an unset address read the sample from $0000. ) */
  ApuC5Phaseacc = 0;
  ApuC5Freq = ApuDpcmCycles[ 0 ] << 16;
  ApuC5Address = ApuC5CacheAddr = 0xC000;
  ApuC5DmaLength = ApuC5CacheDmaLength = 0;

  ApuSyncLine = PPU_Scanline;
  cur_event = 0;
}

void InfoNES_pAPUInit(void)
{
  /* Sound Hardware Init */
  InfoNES_SoundInit();

  ApuQuality = pAPU_QUALITY - 1;            // 1: 22050, 2: 44100 [samples/sec]

  InfoNES_SoundOpen( APU_SAMPLES, APU_SAMPLE_RATE );

  ApuReset();

  /*-------------------------------------------------------------------*/
  /*   Initialize Wave Buffers                                         */
  /*-------------------------------------------------------------------*/
  InfoNES_MemorySet( (void *)ApuWaveWords, 0, sizeof ApuWaveWords );
  ApuWaveAll[0] = ApuWaveAll[1] = ApuWaveAll[2] = ApuWaveAll[3] = ApuWaveAll[4] = 0;
}

/*===================================================================*/
/*                                                                   */
/*      InfoNES_pAPURestore() : The chip of a loaded state           */
/*                                                                   */
/*===================================================================*/

/* A state file keeps what was last written to $4000-$4017 ( pbyReg ), not
   the counters and phases: the chip starts over and is written those. The
   channels that were on are on again ( many programs switch them on once,
   at power on ). A note that was held ( its length counter halted ) plays
   again; one that was not has most likely ended and stays silent until
   the program writes the next, and a DPCM sample is not started over. */
void InfoNES_pAPURestore( const BYTE *pbyReg )
{
  ApuReset();
  ApuWriteRegister( APUET_W_CTRL, pbyReg[ 0x15 ] & 0x0f );
  for ( unsigned int reg = 0; reg < 0x14; reg++ )
    ApuWriteRegister( reg, pbyReg[ reg ] );
  if ( !ApuPulseHold( &ApuPulse[0] ) )
    ApuC1Atl = 0;
  if ( !ApuPulseHold( &ApuPulse[1] ) )
    ApuC2Atl = 0;
  if ( !ApuC3Holdnote )
    ApuC3Atl = 0;
  if ( !ApuC4Hold )
    ApuC4Atl = 0;
}

/*===================================================================*/
/*                                                                   */
/*            InfoNES_pApuDone() : Finalize pApu                     */
/*                                                                   */
/*===================================================================*/

void InfoNES_pAPUDone(void)
{
  InfoNES_SoundClose();
}

/*
 * End of InfoNES_pAPU.cpp
 */
