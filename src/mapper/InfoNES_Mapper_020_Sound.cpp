/*===================================================================*/
/*                                                                   */
/*  InfoNES_Mapper_020_Sound.cpp : the Disk System's sound channel   */
/*                                                                   */
/*  ( included by InfoNES_Mapper_020.cpp )                           */
/*                                                                   */
/*===================================================================*/

/*
 *  The RAM adapter's own sound: a 64 step wave of 6 bit samples ( $4040-
 *  $407F ) played at a 12 bit pitch ( $4082, $4083 ), a volume envelope
 *  ( $4080 ), and a modulator that bends the pitch: a 32 entry table of
 *  steps ( $4088 ) run through at its own pitch ( $4086, $4087 ), which
 *  moves a counter ( $4085 ) that, times the modulator's gain and
 *  envelope ( $4084 ), scales the wave's pitch. $4089 is the master
 *  volume and lets the wave be written; $408A the envelopes' speed.
 *  Written from the NESdev wiki's description of the chip ( "FDS audio" ).
 *
 *  Both units step every 16 CPU clocks, as on the chip; the samples are
 *  the chip's output at each sample's time ( a sample is about 40 clocks,
 *  two or three steps ), through the ~2 kHz low pass the adapter's output
 *  has. The channel is added to the DPCM's buffer ( whose steps weigh 8
 *  of a pulse's: InfoNES_pAPU.h, APU_MIX ): at its loudest it is 63 of
 *  those, about twice a pulse's loudest, as on a Famicom ( ~2.4 times ).
 *  Nothing of this runs for a cartridge: InfoNES_pAPUVsync() calls
 *  Map20_SoundMix() only for mapper 20.
 *
 *  Not done: the volume's change waiting for the wave's start ( it takes
 *  effect at once ), $4083 bit 7's faster envelopes, the reads of $4091 and
 *  $4093-$4097, the effects of switching the sound off by $4023.
 */

/* The modulator table's steps: 4 sets the counter to 0 */
static const signed char g_achMap20ModStep[ 8 ] = { 0, 1, 2, 4, 0, -4, -2, -1 };

/* The master volume, $4089 bits 0-1: full, 2/3, 2/4, 2/5, in 65536ths over
   32 ( the volume's full ) and 63 ( the wave's highest ) to 63 ( rounded up ) */
static const WORD g_awMap20Master[ 4 ] = { 2048, 1366, 1024, 820 };

/* The steps of 16 clocks in a sample, << 16: a sync is 29780.5 clocks */
#define MAP20_SND_TPS( nSamples )   ( (DWORD)( 59561u * 2048u / ( nSamples ) ) )

/* The variables are kept in DRAM among the adapter's ( Map20_Vars, packed:
   a state file keeps them ); the functions below work on an aligned copy */
#define MAP20_SND_AT      ( (BYTE *)MAP20 + __builtin_offsetof( struct Map20_Vars, snd ) )

/* The wave's pitch the modulator makes of $4082/$4083's ( the wiki's
   "complicated way" ) */
static void Map20_SoundPitch( struct Map20_Sound *s )
{
  int nTemp = s->chModCounter * s->byModGain;

  if ( ( nTemp & 0x0f ) && !( nTemp & 0x800 ) )
    nTemp += 0x20;
  nTemp += 0x400;
  nTemp = ( nTemp >> 4 ) & 0xff;
  s->dwPitch = ( (DWORD)s->wFreq * (DWORD)nTemp ) & 0xfffff;
}

static void Map20_SoundGain( struct Map20_Sound *s )
{
  s->dwGain = (DWORD)( s->byVolGain > 32 ? 32 : s->byVolGain ) * g_awMap20Master[ s->byMaster & 3 ];
}

/* An envelope's step: up to 32, down to 0 */
static BYTE Map20_SoundEnv( BYTE byReg, BYTE byGain )
{
  if ( byReg & 0x40 )
    return byGain < 32 ? (BYTE)( byGain + 1 ) : byGain;
  return byGain ? (BYTE)( byGain - 1 ) : 0;
}

/* nSteps steps of the modulator's table */
static __attribute__((noinline)) void Map20_SoundModSteps( struct Map20_Sound *s, unsigned nSteps )
{
  for ( ; nSteps; --nSteps )
  {
    BYTE byEntry = s->abyModTable[ s->byModPos >> 1 ];
    s->byModPos = (BYTE)( ( s->byModPos + 1 ) & 63 );
    if ( byEntry == 4 )
      s->chModCounter = 0;
    else
      s->chModCounter = (signed char)( ( ( s->chModCounter + g_achMap20ModStep[ byEntry ] ) & 0x7f ) << 1 ) >> 1;
  }
  Map20_SoundPitch( s );
}

/* The envelopes' clocks: nClocks went by */
static __attribute__((noinline)) void Map20_SoundEnvClocks( struct Map20_Sound *s, int nClocks )
{
  if ( !( s->byVolReg & 0x80 ) && ( s->nVolTimer -= nClocks ) <= 0 )
  {
    s->nVolTimer += 8 * ( ( s->byVolReg & 0x3f ) + 1 ) * ( s->byEnvSpeed + 1 );
    s->byVolGain = Map20_SoundEnv( s->byVolReg, s->byVolGain );
    Map20_SoundGain( s );
  }
  if ( !( s->byModReg & 0x80 ) && ( s->nModTimer -= nClocks ) <= 0 )
  {
    s->nModTimer += 8 * ( ( s->byModReg & 0x3f ) + 1 ) * ( s->byEnvSpeed + 1 );
    s->byModGain = Map20_SoundEnv( s->byModReg, s->byModGain );
    Map20_SoundPitch( s );
  }
}

/* The channel's samples from the last one made to nTo ( into the buffer
   behind the variables ). The envelopes are counted down in clocks and
   stepped when one is due ( the smallest step is 8 * 1 * 2 = 16 clocks,
   the 16 * 3 a sample may have are taken as one: a step later than due
   at the fastest speeds ) */
static void Map20_SoundRun( struct Map20_Sound *s, unsigned nTo )
{
  BYTE *pbyOut = MAP20_SND_BUF;
  unsigned n = s->wDone;

  if ( nTo > MAP20_SND_MAX )
    nTo = MAP20_SND_MAX;
  if ( n >= nTo )
    return;
  s->wDone = (WORD)nTo;

  const BYTE *const pbyWave = s->abyWave;
  const unsigned nTps = s->dwTps;
  const int bRun = !( s->byFreqHi & 0x80 );
  const int bEnv = bRun && !( s->byFreqHi & 0x40 ) && s->byEnvSpeed &&
                   ( !( s->byVolReg & 0x80 ) || !( s->byModReg & 0x80 ) );
  const unsigned nModFreq = ( s->byModHi & 0x80 ) ? 0 : s->wModFreq;
  const int bHold = s->byMaster & 0x80;
  unsigned nFrac = s->wTickFrac, nFilter = s->wFilter, nModAcc = s->wModAcc, nLevel = s->byLevel;
  DWORD dwWaveAcc = s->dwWaveAcc, dwPitch = s->dwPitch, dwGain = s->dwGain;
  int nEnvDue = bEnv ? ( s->byVolReg & 0x80 ? s->nModTimer : s->byModReg & 0x80 ? s->nVolTimer :
                         s->nVolTimer < s->nModTimer ? s->nVolTimer : s->nModTimer ) : 0;
  int nEnvRun = 0;

  for ( ; n < nTo; ++n )
  {
    nFrac += nTps;
    const unsigned nTicks = nFrac >> 16;
    nFrac &= 0xffff;

    if ( bRun )
    {
      /* The modulator: a step of its table at each carry out of its 12 bits */
      if ( nModFreq )
      {
        nModAcc += nModFreq * nTicks;
        if ( nModAcc >= 0x1000 )
        {
          Map20_SoundModSteps( s, nModAcc >> 12 );
          nModAcc &= 0xfff;
          dwPitch = s->dwPitch;
        }
      }

      /* The wave */
      dwWaveAcc = ( dwWaveAcc + dwPitch * nTicks ) & 0xffffff;

      /* The envelopes, unless $4083 bit 6 holds them or $408A is 0 */
      if ( bEnv )
      {
        nEnvRun += 16 * (int)nTicks;
        if ( nEnvRun >= nEnvDue )
        {
          s->dwPitch = dwPitch;
          Map20_SoundEnvClocks( s, nEnvRun );
          nEnvRun = 0;
          nEnvDue = s->byVolReg & 0x80 ? s->nModTimer : s->byModReg & 0x80 ? s->nVolTimer :
                    s->nVolTimer < s->nModTimer ? s->nVolTimer : s->nModTimer;
          dwPitch = s->dwPitch;
          dwGain = s->dwGain;
        }
      }
    }

    /* The output, held while the wave may be written; the low pass:
       y += ( x - y ) / 4 at 44.1 kHz is about 2 kHz */
    if ( !bHold )
      nLevel = ( pbyWave[ dwWaveAcc >> 18 ] * dwGain ) >> 16;
    nFilter += (int)( ( nLevel << 8 ) - nFilter ) >> 2;
    pbyOut[ n ] = (BYTE)( ( nFilter + 0x80 ) >> 8 );
  }

  if ( nEnvRun )
  {
    s->dwPitch = dwPitch;
    Map20_SoundEnvClocks( s, nEnvRun );
    dwPitch = s->dwPitch;
  }
  s->wTickFrac = (WORD)nFrac;
  s->wFilter = (WORD)nFilter;
  s->wModAcc = (WORD)nModAcc;
  s->byLevel = (BYTE)nLevel;
  s->dwWaveAcc = dwWaveAcc;
  s->dwPitch = dwPitch;
}

/* A write to $4040-$408A: what was played until now with the registers
   as they were */
static void Map20_SoundWrite( WORD wAddr, BYTE byData )
{
  struct Map20_Sound t, *s = &t;

  InfoNES_MemoryCopy( s, MAP20_SND_AT, sizeof t );
  if ( !APU_Mute )
    Map20_SoundRun( s, InfoNES_pAPUNow() );

  if ( wAddr < 0x4080 )
  {
    if ( s->byMaster & 0x80 )
      s->abyWave[ wAddr & 0x3f ] = byData & 0x3f;
  }
  else
  switch ( wAddr )
  {
    case 0x4080:
      if ( !( Map20_Enable & 2 ) )
        break;
      s->byVolReg = byData;
      if ( byData & 0x80 )
        s->byVolGain = byData & 0x3f;
      s->nVolTimer = 8 * ( ( byData & 0x3f ) + 1 ) * ( s->byEnvSpeed + 1 );
      Map20_SoundGain( s );
      break;

    case 0x4082:
      s->wFreq = (WORD)( ( s->wFreq & 0xf00 ) | byData );
      Map20_SoundPitch( s );
      break;

    case 0x4083:
      s->wFreq = (WORD)( ( s->wFreq & 0x0ff ) | ( ( byData & 0x0f ) << 8 ) );
      s->byFreqHi = byData;
      if ( byData & 0x80 )
        s->dwWaveAcc = 0;
      if ( byData & 0x40 )
      {
        s->nVolTimer = 8 * ( ( s->byVolReg & 0x3f ) + 1 ) * ( s->byEnvSpeed + 1 );
        s->nModTimer = 8 * ( ( s->byModReg & 0x3f ) + 1 ) * ( s->byEnvSpeed + 1 );
      }
      Map20_SoundPitch( s );
      break;

    case 0x4084:
      s->byModReg = byData;
      if ( byData & 0x80 )
        s->byModGain = byData & 0x3f;
      s->nModTimer = 8 * ( ( byData & 0x3f ) + 1 ) * ( s->byEnvSpeed + 1 );
      Map20_SoundPitch( s );
      break;

    case 0x4085:
      if ( !( Map20_Enable & 2 ) )
        break;
      s->chModCounter = (signed char)( byData << 1 ) >> 1;
      Map20_SoundPitch( s );
      break;

    case 0x4086:
      s->wModFreq = (WORD)( ( s->wModFreq & 0xf00 ) | byData );
      break;

    case 0x4087:
      s->wModFreq = (WORD)( ( s->wModFreq & 0x0ff ) | ( ( byData & 0x0f ) << 8 ) );
      s->byModHi = byData;
      if ( byData & 0x80 )
      {
        s->wModAcc = 0;
        s->byModPos &= 0x3e;
      }
      break;

    case 0x4088:
      if ( !( Map20_Enable & 2 ) || !( s->byModHi & 0x80 ) )
        break;
      s->abyModTable[ s->byModPos >> 1 ] = byData & 7;
      s->byModPos = (BYTE)( ( s->byModPos + 2 ) & 63 );
      break;

    case 0x4089:
      s->byMaster = byData;
      Map20_SoundGain( s );
      break;

    case 0x408a:
      s->byEnvSpeed = byData;
      break;
  }
  InfoNES_MemoryCopy( MAP20_SND_AT, s, sizeof t );
}

/* A read of $4040-$4097 ( only $4040-$407F, $4090 and $4092 are answered:
   bits 6-7 read as 01 ) */
static BYTE Map20_SoundRead( WORD wAddr )
{
  struct Map20_Sound t, *s = &t;

  InfoNES_MemoryCopy( s, MAP20_SND_AT, sizeof t );
  if ( wAddr < 0x4080 )
  {
    if ( !APU_Mute )
    {
      Map20_SoundRun( s, InfoNES_pAPUNow() );
      InfoNES_MemoryCopy( MAP20_SND_AT, s, sizeof t );
    }
    return (BYTE)( 0x40 | ( ( s->byMaster & 0x80 ) ? s->abyWave[ wAddr & 0x3f ] : s->abyWave[ s->dwWaveAcc >> 18 ] ) );
  }
  if ( wAddr == 0x4090 )
    return (BYTE)( 0x40 | s->byVolGain );
  if ( wAddr == 0x4092 )
    return (BYTE)( 0x40 | s->byModGain );
  return (BYTE)( wAddr >> 8 );
}

/* The sync's end ( InfoNES_pAPUVsync() ): the rest of its samples, added
   to the DPCM's ( pbyWave, nSamples: 0-127 each; with this up to 190 ) */
void Map20_SoundMix( BYTE *pbyWave, unsigned nSamples )
{
  struct Map20_Sound t, *s = &t;
  const BYTE *pbyOut = MAP20_SND_BUF;

  if ( nSamples > MAP20_SND_MAX )
    nSamples = MAP20_SND_MAX;
  InfoNES_MemoryCopy( s, MAP20_SND_AT, sizeof t );
  s->dwTps = MAP20_SND_TPS( nSamples );
  Map20_SoundRun( s, nSamples );
  s->wDone = 0;
  InfoNES_MemoryCopy( MAP20_SND_AT, s, sizeof t );
  for ( unsigned n = 0; n < nSamples; ++n )
    pbyWave[ n ] = (BYTE)( pbyWave[ n ] + pbyOut[ n ] );
}

/* As power on has it */
static void Map20_SoundInit()
{
  struct Map20_Sound t, *s = &t;

  InfoNES_MemorySet( s, 0, sizeof t );
  s->dwTps = MAP20_SND_TPS( 735 );
  s->byFreqHi = 0x80;
  s->byModHi = 0x80;
  s->byVolReg = 0x80;
  s->byModReg = 0x80;
  InfoNES_MemoryCopy( MAP20_SND_AT, s, sizeof t );
}

/*
 * End of InfoNES_Mapper_020_Sound.cpp
 */
