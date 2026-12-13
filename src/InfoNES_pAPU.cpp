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
/*   APU Event resources                                             */
/*-------------------------------------------------------------------*/

struct ApuEvent_t ApuEventQueue[ APU_EVENT_MAX ];
int  cur_event;
WORD entertime;

/*-------------------------------------------------------------------*/
/*   APU Register Write Functions                                    */
/*-------------------------------------------------------------------*/

/* Queues a write to one of the sound registers $4000-$4013: the event's
   type is the register's number ( APUET_W_C1A to APUET_W_C5D ) */
void ApuWriteSound(WORD addr, BYTE value)
{
  if ( cur_event >= APU_EVENT_MAX )
    return;
  ApuEventQueue[cur_event].time = entertime - g_wPassedClocks;
  ApuEventQueue[cur_event].type = addr & 0x1f;
  ApuEventQueue[cur_event].data = value;
  cur_event++;
}

void ApuWriteControl(WORD addr, BYTE value)
{
  if ( cur_event >= APU_EVENT_MAX )
    return;
  ApuEventQueue[cur_event].time = entertime - g_wPassedClocks;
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
/*   APU Quality resources                                           */
/*-------------------------------------------------------------------*/

int ApuQuality;

/* What pAPU_QUALITY stands for. APU_MAGIC is what a wave's phase ( 29 bits ) steps by
   in a sample at period 1; APU_CYCLE_RATE is the CPU cycles in a sample << 16. */
#if pAPU_QUALITY == 1
#define APU_MAGIC             0xa2567000u
#define APU_SAMPLES           183                   /* samples per sync */
#define APU_CYCLES_PER_SAMPLE 164
#define APU_SAMPLE_RATE       11025
#define APU_CYCLE_RATE        1062658
#elif pAPU_QUALITY == 2
#define APU_MAGIC             0x512b3800u
#define APU_SAMPLES           367
#define APU_CYCLES_PER_SAMPLE 82
#define APU_SAMPLE_RATE       22050
#define APU_CYCLE_RATE        531329
#else
#define APU_MAGIC             0x289d9c00u
#define APU_SAMPLES           735                   /* 44100 / 60 */
#define APU_CYCLES_PER_SAMPLE 41
#define APU_SAMPLE_RATE       44100
#define APU_CYCLE_RATE        265664
#endif

#define APU_PHASE_MASK        0x1fffffff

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

BYTE ApuCtrl;                       /* $4015 as the last sync left it */
BYTE ApuCtrlNew;                    /* and as the writes rendered so far made it */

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
BYTE  ApuC3Atl;
DWORD ApuC3Llc;                             /* Linear Length Counter */
BYTE  ApuC3WriteLatency;
BYTE  ApuC3CounterStarted;

/*-------------------------------------------------------------------*/
/*  Noise resources                                                  */
/*-------------------------------------------------------------------*/
BYTE ApuC4a, ApuC4b, ApuC4c, ApuC4d;

DWORD ApuC4Sr;                                     /* Shift register */
DWORD ApuC4Index;
BYTE  ApuC4Atl;
BYTE  ApuC4EnvVol;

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
   ( 87.5%, 75%, 50%, 25% ) and 0 for the rest: it is high while its
   phase << 3 is below this */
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

/*-------------------------------------------------------------------*/
/*  Active Time Left Data                                            */
/*-------------------------------------------------------------------*/
BYTE ApuAtl[0x20] = 
{
  5, 127, 10, 1, 19,  2, 40,  3, 80,  4, 30,  5, 7,  6, 13,  7,
  6,   8, 12, 9, 24, 10, 48, 11, 96, 12, 36, 13, 8, 14, 16, 15,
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

/* What the noise's phase steps by in a sample: APU_MAGIC / period for the
   periods 8 to 4068 ( all below 1 << 29: the phase wraps once a sample at
   most ). At the first, the shortest period ( 4 ), the phase stands still. */
#define APU_NOISE_SKIP( period )  ( APU_MAGIC / ( period ) )
/* Nonzero if four of the largest steps, << 3, still fit 32 bits */
#define APU_NOISE_AHEAD           ( APU_MAGIC < 0x40000000u )
static const DWORD ApuNoiseSkip[ 16 ] =
{
  0,                      APU_NOISE_SKIP(    8 ), APU_NOISE_SKIP(   16 ), APU_NOISE_SKIP(   32 ),
  APU_NOISE_SKIP(   64 ), APU_NOISE_SKIP(   96 ), APU_NOISE_SKIP(  128 ), APU_NOISE_SKIP(  160 ),
  APU_NOISE_SKIP(  202 ), APU_NOISE_SKIP(  254 ), APU_NOISE_SKIP(  380 ), APU_NOISE_SKIP(  508 ),
  APU_NOISE_SKIP(  762 ), APU_NOISE_SKIP( 1016 ), APU_NOISE_SKIP( 2034 ), APU_NOISE_SKIP( 4068 ),
};

/*-------------------------------------------------------------------*/
/* DMC Transfer Clocks Table                                          */
/*-------------------------------------------------------------------*/
static const DWORD ApuDpcmCycles[ 16 ] = 
{
  428, 380, 340, 320, 286, 254, 226, 214,
  190, 160, 142, 128, 106,  85,  72,  54
};

/*===================================================================*/
/*                                                                   */
/*      Rendering                                                    */
/*                                                                   */
/*===================================================================*/

/* InfoNES_pAPUVsync cuts a sync's samples into spans at the samples where
   queued register writes take effect ( most syncs are one span: the writes
   nearly all carry a time before the first sample ). Within a span a
   channel's registers stand still, so each of the functions below first
   settles what does not change from sample to sample and then only steps
   the phase.

   The envelope decay and the frequency sweep are not emulated: ApuC?EnvVol
   stays 0 ( a channel with the envelope bit plays at a steady volume ) and
   a frequency changes by register writes only. */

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
/* Returns nonzero if the channel is over for this sync              */
/*-------------------------------------------------------------------*/
static __attribute__((noinline)) int ApuRenderingPulse( int ch, unsigned int from, unsigned int to )
{
  struct ApuPulse_t *c = &ApuPulse[ ch ];

  /*
   * TODO: using a table of max frequencies is not technically
   * clean, but it is fast and (or should be) accurate
   */
  if ( c->Freq < 8 || ( !ApuPulseSweepIncDec( c ) && c->Freq > ApuPulseFreqLimit( c ) ) )
  {
    /* One sample of silence; the rest of the buffer stays as it is */
    ApuFill( ch, from, from + 1, 0 );
    return 1;
  }

  if ( !( ApuCtrlNew & ( 1 << ch ) ) || !( c->Atl || ApuPulseHold( c ) ) )
  {
    ApuFill( ch, from, to, 0 );
    return 0;
  }

  if ( c->SkipFreq != c->Freq )
  {
    c->SkipFreq = c->Freq;
    c->Skip = ( (DWORD)APU_MAGIC << 1 ) / c->Freq;
  }

  /* The wave's high level, as much of it as a sample holds */
  DWORD high = (BYTE)( 0x11 * ( ApuPulseEnv( c ) ? ApuPulseVol( c ) + c->EnvVol : ApuPulseVol( c ) ) );
  if ( !high )
  {
    c->Index = ( c->Index + ( to - from ) * c->Skip ) & APU_PHASE_MASK;
    ApuFill( ch, from, to, 0 );
    return 0;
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
  return 0;
}

/*-------------------------------------------------------------------*/
/* Rendering triangle wave #3                                        */
/* Returns nonzero if the channel is over for this sync              */
/*-------------------------------------------------------------------*/
static __attribute__((noinline)) int ApuRenderingTriangle( unsigned int from, unsigned int to )
{
  /* Cutting Min Frequency */
  if ( ApuC3Freq < 8 )
  {
    /* One sample of silence; the rest of the buffer stays as it is */
    ApuFill( 2, from, from + 1, 0 );
    return 1;
  }

  while ( from < to )
  {
    unsigned int n = to - from;     /* samples the counters go on alike for */
    unsigned int sounding;          /* how many of these, the first ones, sound */

    /* Counter Control */
    if ( ApuC3CounterStarted )
    {
      /* Both counters step down once a sample ( the length counter not
         while Holdnote ); a sample sounds if they are above 0 after it */
      DWORD left = ApuC3Llc;
      if ( !ApuC3Holdnote )
      {
        if ( ApuC3Atl < left )
          left = ApuC3Atl;
        ApuC3Atl = ApuC3Atl > n ? ApuC3Atl - n : 0;
      }
      ApuC3Llc = ApuC3Llc > n ? ApuC3Llc - n : 0;
      sounding = left ? left - 1 : 0;
      if ( sounding > n )
        sounding = n;
    }
    else
    {
      /* The counters start after ApuC3WriteLatency samples without Holdnote */
      if ( !ApuC3Holdnote && ApuC3WriteLatency > 0 )
      {
        if ( n >= ApuC3WriteLatency )
        {
          n = ApuC3WriteLatency;
          ApuC3CounterStarted = 0x01;
        }
        ApuC3WriteLatency -= n;
      }
      sounding = ( ( ApuC3Atl > 0 || ApuC3Holdnote ) && ApuC3Llc > 0 ) ? n : 0;
    }
    if ( !( ApuCtrlNew & 0x04 ) )
      sounding = 0;

    /* Wave Rendering: the phase is kept << 3 here, so that it wraps by itself */
    if ( sounding )
    {
      if ( ApuC3SkipFreq != (DWORD)ApuC3Freq )
      {
        ApuC3SkipFreq = ApuC3Freq;
        ApuC3Skip = APU_MAGIC / ApuC3SkipFreq;
      }

      BYTE *p = ApuWave( 2 ) + from, *e = p + sounding;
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
    ApuFill( 2, from + sounding, from + n, 0 );
    from += n;
  }
  return 0;
}

/*-------------------------------------------------------------------*/
/* Rendering noise channel #4                                        */
/*-------------------------------------------------------------------*/

static __attribute__((noinline)) void ApuRenderingNoise( unsigned int from, unsigned int to )
{
  if ( !( ApuCtrlNew & 0x08 ) )
  {
    ApuFill( 3, from, to, 0 );
    return;
  }

  DWORD skip = ApuNoiseSkip[ ApuC4c & 0x0f ];
  DWORD sr = ApuC4Sr;
  DWORD vol = (BYTE)( ApuC4Env ? ApuC4EnvVol ^ 0x0f : ApuC4Vol );

  /* One step of the shift register: bit 0 ^ bit 2 goes in above its 5 bits,
     or bit 0 ^ bit 4 above its 9 bits         FIXME: may be wrong */
  const int tap = ApuC4Small ? 2 : 4, top = ApuC4Small ? 5 : 9;
#define APU_NOISE_SHIFT  sr = ( sr | ( ( ( sr ^ ( sr >> tap ) ) & 1 ) << top ) ) >> 1;

  if ( !ApuC4Atl || !vol )
  {
    /* Silent: only the shift register moves, a step each time the phase wraps */
    unsigned long long phase = (unsigned long long)( to - from ) * skip + ApuC4Index;
    ApuC4Index = (DWORD)phase & APU_PHASE_MASK;
    for ( unsigned int steps = (unsigned int)( phase >> 29 ); steps; steps-- )
    {
      APU_NOISE_SHIFT
    }
    ApuC4Sr = sr;
    ApuFill( 3, from, to, 0 );
    return;
  }

  /* Wave Rendering: the phase is kept << 3 here, so that a wrap is a carry.
     out4 is the sample the shift register gives, in each byte. */
  BYTE *p = ApuWave( 3 ) + from, *e = ApuWave( 3 ) + to;
  DWORD index = ApuC4Index << 3;
  const DWORD vol4 = vol * 0x01010101;
  DWORD out4 = ( sr & 1 ) ? vol4 : 0;
  skip <<= 3;
  const DWORD skip4 = skip << 2;
  const DWORD room = ~skip4;        /* the phase can take four steps from here down */

#define APU_NOISE_STEP( wrapped ) \
  index += skip; \
  if ( index < skip ) \
  { \
    APU_NOISE_SHIFT \
    out4 = ( sr & 1 ) ? vol4 : 0; \
    wrapped; \
  }

  ApuWaveAll[ 3 ] = -1;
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
      if ( APU_NOISE_AHEAD && index <= room )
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
  ApuC4Index = index >> 3;
  ApuC4Sr = sr;
}

/*-------------------------------------------------------------------*/
/* Rendering DPCM channel #5                                         */
/*-------------------------------------------------------------------*/
static __attribute__((noinline, optimize("Os"))) void ApuRenderingDpcm( unsigned int from, unsigned int to )
{
  const int sounding = ApuCtrlNew & 0x10;
  const DWORD low = ApuC5Reg[1] & 0x01;
  int length = ApuC5DmaLength;

  if ( !length )
  {
    /* No transfer: the value stays */
    if ( sounding )
      ApuFill( 4, from, to, low + ( ApuC5DpcmValue << 1 ) );
    return;
  }

  int phase = ApuC5Phaseacc;
  const int freq = ApuC5Freq;
  unsigned int address = ApuC5Address, byte = ApuC5CurByte, value = ApuC5DpcmValue;

  /* The samples go out in runs of one value. *wp is the word the next
     sample goes to: w holds the `bits` bits of it that are settled. */
  DWORD *wp = ApuWaveWords[ 4 ] + ( from >> 2 );
  unsigned int bits = ( from & 3 ) << 3;
  DWORD w = bits ? *wp & ~( ~(DWORD)0 << bits ) : 0;

  if ( sounding )
    ApuWaveAll[ 4 ] = -1;

  for ( unsigned int left = to - from; left; )
  {
    unsigned int n = left;          /* samples that share the value of the first */

    if ( length )
    {
      phase -= (DWORD)APU_CYCLE_RATE;

      while ( phase < 0 )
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
          if ( value > 1 )
            value -= 1;
        }
      }

      /* The value stays for the samples after which the phase is still 0
         or above; with the transfer over, for all that are left */
      if ( length )
      {
        unsigned int same = (unsigned int)phase / APU_CYCLE_RATE;
        if ( same < n - 1 )
          n = same + 1;
        phase -= ( n - 1 ) * APU_CYCLE_RATE;
      }
    }
    left -= n;

    /* Wave Rendering: n samples of the value, the first ones into what is
       left of the word at wp */
    if ( sounding )
    {
      const DWORD value4 = ( low + ( value << 1 ) ) * 0x01010101;

      w |= value4 << bits;
      bits += n << 3;
      if ( bits >= 32 )
      {
        *wp++ = w;
        for ( unsigned int more = ( bits >> 5 ) - 1; more; more-- )
          *wp++ = value4;
        bits &= 31;
        w = value4;
      }
      w &= ~( ~(DWORD)0 << bits );
    }
  }

  /* The samples of the last word that are not this span's stay */
  if ( sounding && bits )
    *wp = ( *wp & ( ~(DWORD)0 << bits ) ) | w;

  ApuC5DmaLength = length;
  ApuC5Phaseacc = phase;
  ApuC5Address = address;
  ApuC5CurByte = byte;
  ApuC5DpcmValue = value;
}

/*===================================================================*/
/*                                                                   */
/*     ApuWriteRegister() : A queued register write takes effect     */
/*                                                                   */
/*===================================================================*/

/* over, bit n: channel n is over for this sync and takes no writes */
static __attribute__((noinline)) void ApuWriteRegister( unsigned int type, BYTE data, unsigned int over )
{
  switch ( type >> 2 )
  {
  case APUET_C1 >> 2:
  case APUET_C2 >> 2:
    if ( !( over & ( 1 << ( type >> 2 ) ) ) )
    {
      struct ApuPulse_t *c = &ApuPulse[ type >> 2 ];

      c->Reg[ type & 3 ] = data;
      if ( ( type & 3 ) == 0 )
      {
        c->Duty = ApuPulseDuty[ data >> 6 ];
      }
      else if ( ( type & 3 ) >= 2 )
      {
        c->Freq = ( ( (WORD)c->Reg[3] & 0x07 ) << 8 ) + c->Reg[2];
        c->Atl = ApuAtl[ ( c->Reg[3] & 0xf8 ) >> 3 ];
      }
    }
    break;

  case APUET_C3 >> 2:
    if ( over & 0x04 )
      break;
    switch ( type & 3 )
    {
    case 0:
      ApuC3a = data;
      ApuC3Llc = ApuC3LinearLength;
      break;

    case 1:
      ApuC3b = data;
      break;

    case 2:
      ApuC3c = data;
      break;

    case 3:
      ApuC3d = data;
      ApuC3Atl = ApuC3LengthCounter;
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

      if ( ApuC4Small ) {
        ApuC4Sr = 0x001f;
      } else {
        ApuC4Sr = 0x01ff;
      }
      ApuC4Atl = ApuC4LengthCounter;
      break;

    case 3:
      ApuC4d = data;
      ApuC4Atl = ApuC4LengthCounter;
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
    ApuCtrlNew = data;

    if ( !( data & ( 1 << 0 ) ) && !( over & 0x01 ) )
      ApuC1Atl = 0;
    if ( !( data & ( 1 << 1 ) ) && !( over & 0x02 ) )
      ApuC2Atl = 0;
    if ( !( data & ( 1 << 2 ) ) && !( over & 0x04 ) ) {
      ApuC3Atl = 0;
      ApuC3Llc = 0;
    }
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

void InfoNES_pAPUVsync(void)
{
  unsigned int over = 0;            /* bit n: channel n is over for this sync */
  unsigned int from = 0;
  int event = 0;

  ApuCtrlNew = ApuCtrl;
  while ( from < APU_SAMPLES )
  {
    /* APU Reg Write Events that are due at this sample, in the order they were queued.
       note: 41 CPU cycles occur between samples */
    int cycles = ( from + 1 ) * APU_CYCLES_PER_SAMPLE;

    for ( ; event < cur_event && ApuEventQueue[event].time < cycles; event++ )
      ApuWriteRegister( ApuEventQueue[event].type, ApuEventQueue[event].data, over );

    /* The span ends at the sample at which the next write is due */
    unsigned int to = APU_SAMPLES;
    if ( event < cur_event )
    {
      unsigned int due = (unsigned int)ApuEventQueue[event].time / APU_CYCLES_PER_SAMPLE;
      if ( due < to )
        to = due;
    }

    if ( !( over & 0x01 ) && ApuRenderingPulse( 0, from, to ) )
      over |= 0x01;
    if ( !( over & 0x02 ) && ApuRenderingPulse( 1, from, to ) )
      over |= 0x02;
    if ( !( over & 0x04 ) && ApuRenderingTriangle( from, to ) )
      over |= 0x04;
    ApuRenderingNoise( from, to );
    ApuRenderingDpcm( from, to );

    from = to;
  }

  if ( ApuC1Atl ) { ApuC1Atl--;  }
  if ( ApuC2Atl ) { ApuC2Atl--;  }
  if ( ApuC4Atl && !ApuC4Hold ) 
  {
    ApuC4Atl--;
  }

  ApuCtrl = ApuCtrlNew;

  InfoNES_SoundOutput( APU_SAMPLES, 
		      ApuWave( 0 ), ApuWave( 1 ), ApuWave( 2 ), 
		      ApuWave( 3 ), ApuWave( 4 ) );

  entertime = g_wPassedClocks;
  cur_event = 0;
}

/*===================================================================*/
/*                                                                   */
/*            InfoNES_pApuInit() : Initialize pApu                   */
/*                                                                   */
/*===================================================================*/

void InfoNES_pAPUInit(void)
{
  /* Sound Hardware Init */
  InfoNES_SoundInit();

  ApuQuality = pAPU_QUALITY - 1;            // 1: 22050, 2: 44100 [samples/sec]

  InfoNES_SoundOpen( APU_SAMPLES, APU_SAMPLE_RATE );

  /*-------------------------------------------------------------------*/
  /* Initialize Rectangular, Noise Wave's Regs                         */
  /*-------------------------------------------------------------------*/
  ApuCtrl = ApuCtrlNew = 0;

  InfoNES_MemorySet( (void *)ApuPulse, 0, sizeof ApuPulse );
  ApuPulse[0].Duty = ApuPulse[1].Duty = ApuPulseDuty[2];        /* 50% */

  ApuC4a = ApuC4b = ApuC4c = ApuC4d = 0;
  ApuC4Index = 0;
  ApuC4EnvVol = 0;
  ApuC4Atl = 0;
  ApuC4Sr = 0;

  /*-------------------------------------------------------------------*/
  /*   Initialize Triangle Wave's Regs                                 */
  /*-------------------------------------------------------------------*/
  ApuC3a = ApuC3b = ApuC3c = ApuC3d = 0;
  ApuC3Atl = ApuC3Llc = 0;
  ApuC3WriteLatency = 3;                           /* Magic Number */
  ApuC3CounterStarted = 0x00;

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

  /*-------------------------------------------------------------------*/
  /*   Initialize Wave Buffers                                         */
  /*-------------------------------------------------------------------*/
  InfoNES_MemorySet( (void *)ApuWaveWords, 0, sizeof ApuWaveWords );
  ApuWaveAll[0] = ApuWaveAll[1] = ApuWaveAll[2] = ApuWaveAll[3] = ApuWaveAll[4] = 0;

  entertime = g_wPassedClocks;
  cur_event = 0;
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
