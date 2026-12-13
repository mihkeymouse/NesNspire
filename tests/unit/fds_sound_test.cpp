// unit-sources: src/InfoNES.cpp src/InfoNES_pAPU.cpp src/K6502.cpp src/NES_Video.cpp
// unit-plain-sources: src/InfoNES_Mapper.cpp src/NES_State.cpp
// unit-flags: -Isrc -Itests -include tests/fds/rw_log.h
/* The Disk System's sound channel ( src/mapper/InfoNES_Mapper_020_Sound.cpp ) through its registers: silent
   after power on; a square wave's pitch counted in the output ( rising edges over ten frames ) and its height
   at each master volume; the wave held by $4083 bit 7; the wave RAM written only while $4089 bit 7 lets it,
   and read back; the volume envelope down and up, read at $4090; the modulator's counter scaling the pitch
   ( $4085, $4084 ), its table ( $4088, written only while $4087 bit 7 is set ) run by its own pitch; and a
   state saved in the middle of a note going on with the same samples. A cartridge's sound is not touched
   ( tests/apu_test, tests/check: the same as before ).
   The expected pitches are worked out from the NESdev wiki's description of the chip ( "FDS audio" ): a
   step every 16 clocks, the wave's 64 steps at 2^24 of its accumulator, a frame of 29780.5 clocks made
   into 735 samples, the modulator's "temp" of 64 for no change. */
#include "unit.h"
#include <stddef.h>
#define main host_main
#include "host_main.cpp"
#undef main
#include "fds/machine.h"
#include "fds/cases.h"
#include "NES_State.h"

#define STATE_PATH  "build/unit/fds_sound.st"

static BYTE g_abySnd[ 60 * 735 ];
static int g_nSnd;

static void tap( int nSamples, BYTE *w1, BYTE *w2, BYTE *w3, BYTE *w4, BYTE *w5 )
{
  (void)w1; (void)w2; (void)w3; (void)w4;
  for ( int n = 0; n < nSamples && g_nSnd < (int)sizeof g_abySnd; ++n )
    g_abySnd[ g_nSnd++ ] = w5[ n ];
}

static void machine()
{
  fds_test_disk();
  CHECK_EQ( fds_machine(), 0 );
  pad_fixed = 0;
  APU_Mute = 0;
  sound_tap = tap;
  fds_state( 7 );
  F |= 0x04;
}

static void wr( unsigned wAddr, BYTE byData ) { K6502_BusWrite( (WORD)wAddr, byData ); }
static BYTE rd( unsigned wAddr ) { return K6502_BusRead( (WORD)wAddr ); }

/* The frames' samples, from the next frame on */
static void listen( int nFrames )
{
  g_nSnd = 0;
  fds_frames( nFrames );
}

static int highest() { int m = 0; for ( int n = 0; n < g_nSnd; ++n ) if ( g_abySnd[ n ] > m ) m = g_abySnd[ n ]; return m; }
static int lowest() { int m = 255; for ( int n = 0; n < g_nSnd; ++n ) if ( g_abySnd[ n ] < m ) m = g_abySnd[ n ]; return m; }

/* Rising edges through the middle of nLow..nHigh */
static int edges( int nLow, int nHigh )
{
  int nMid = ( nLow + nHigh ) / 2, nUp = g_abySnd[ 0 ] > nMid, nCount = 0;
  for ( int n = 1; n < g_nSnd; ++n )
  {
    int bUp = g_abySnd[ n ] > nMid;
    nCount += bUp && !nUp;
    nUp = bUp;
  }
  return nCount;
}

/* A square: 32 steps of 63, 32 of 0; full volume ( 32, no envelope ), no modulation, pitch nFreq */
static void square( unsigned nFreq )
{
  wr( 0x4089, 0x80 );
  for ( int n = 0; n < 64; ++n )
    wr( 0x4040 + n, n < 32 ? 63 : 0 );
  wr( 0x4089, 0x00 );
  wr( 0x4080, 0x80 | 32 );
  wr( 0x4084, 0x80 );
  wr( 0x4085, 0x00 );
  wr( 0x4087, 0x80 );
  wr( 0x4082, (BYTE)nFreq );
  wr( 0x4083, (BYTE)( nFreq >> 8 ) );
}

/* The periods in ten frames ( 7350 samples ) at pitch nFreq and the modulator's temp nTemp ( 64: none ):
   2^24 / ( nFreq * nTemp ) steps of 16 clocks a period, 29780.5 clocks a frame */
static double periods( unsigned nFreq, unsigned nTemp )
{
  return 10 * 29780.5 / 16 / ( 16777216.0 / ( nFreq * nTemp ) );
}

static void silent_at_start()
{
  machine();
  listen( 5 );
  CHECK_EQ( g_nSnd, 5 * 735 );
  CHECK_EQ( highest(), 0 );
  /* as power on leaves it: the gains 0 */
  CHECK_EQ( rd( 0x4090 ), 0x40 );
  CHECK_EQ( rd( 0x4092 ), 0x40 );
}

static void pitch_and_volume()
{
  static const unsigned anFreq[] = { 256, 1024, 2000 };
  for ( unsigned f = 0; f < sizeof anFreq / sizeof anFreq[ 0 ]; ++f )
  {
    machine();
    square( anFreq[ f ] );
    fds_frames( 1 );
    listen( 10 );
    double d = periods( anFreq[ f ], 64 );
    int nEdges = edges( 0, 63 );
    CHECK( nEdges >= (int)d - 1 && nEdges <= (int)d + 1 );
    if ( !( nEdges >= (int)d - 1 && nEdges <= (int)d + 1 ) )
      fprintf( stderr, "  pitch %u: %d periods, %.1f expected\n", anFreq[ f ], nEdges, d );
    /* ( a slow wave: the low pass reaches the top and the bottom ) */
    if ( anFreq[ f ] <= 1024 )
    {
      CHECK_EQ( highest(), 63 );
      CHECK_EQ( lowest(), 0 );
    }
  }

  /* the master volume: full, 2/3, 2/4, 2/5 of 63 ( 31.5: 31 ) */
  static const int anTop[ 4 ] = { 63, 42, 31, 25 };
  for ( int m = 0; m < 4; ++m )
  {
    machine();
    square( 256 );
    wr( 0x4089, (BYTE)m );
    fds_frames( 1 );
    listen( 4 );
    CHECK_EQ( highest(), anTop[ m ] );
  }

  /* the volume: half */
  machine();
  square( 256 );
  wr( 0x4080, 0x80 | 16 );
  fds_frames( 1 );
  listen( 4 );
  CHECK_EQ( highest(), 31 );
  /* above 32 it is 32 */
  wr( 0x4080, 0x80 | 50 );
  CHECK_EQ( rd( 0x4090 ), 0x40 | 50 );
  fds_frames( 1 );
  listen( 4 );
  CHECK_EQ( highest(), 63 );
  /* none */
  wr( 0x4080, 0x80 );
  fds_frames( 1 );
  listen( 4 );
  CHECK_EQ( highest(), 0 );
}

static void halt_and_wave_ram()
{
  machine();
  square( 1024 );
  fds_frames( 1 );
  /* bit 7 of $4083: the wave stands at its first step ( 63 ) */
  wr( 0x4083, 0x80 | 4 );
  fds_frames( 1 );
  listen( 3 );
  CHECK_EQ( lowest(), 63 );
  CHECK_EQ( highest(), 63 );
  /* reads of the wave RAM: the step being played while $4089 bit 7 is clear, bits 6-7 01 */
  CHECK_EQ( rd( 0x4055 ), 0x40 | 63 );
  /* not written while $4089 bit 7 is clear */
  wr( 0x4040, 10 );
  wr( 0x4089, 0x80 );
  CHECK_EQ( rd( 0x4040 ), 0x40 | 63 );
  CHECK_EQ( rd( 0x4060 ), 0x40 | 0 );
  /* written while it is set: 6 bits */
  wr( 0x4040, 0xd0 | 10 );
  CHECK_EQ( rd( 0x4040 ), 0x40 | 0x10 | 10 );
  /* and the output held at the level it had ( 63 ) meanwhile */
  listen( 2 );
  CHECK_EQ( lowest(), 63 );
  wr( 0x4089, 0x00 );
  fds_frames( 1 );
  listen( 2 );
  CHECK_EQ( highest(), 26 );    /* ( the new first step: 26 of 63 ) */
  CHECK_EQ( lowest(), 26 );
}

static void envelopes()
{
  /* $408A = $E8 ( the BIOS' ), speed 0: a step every 8 * 1 * 233 = 1864 clocks, 32 to 0 in 59648 clocks:
     the second frame's end */
  machine();
  square( 256 );
  wr( 0x408a, 0xe8 );
  wr( 0x4080, 0x00 );            /* down, from 32 */
  CHECK_EQ( rd( 0x4090 ), 0x40 | 32 );
  fds_frames( 1 );
  int nAfterOne = rd( 0x4090 ) & 0x3f;
  CHECK( nAfterOne >= 32 - 29780 / 1864 - 1 && nAfterOne <= 32 - 29780 / 1864 + 1 );
  fds_frames( 2 );
  CHECK_EQ( rd( 0x4090 ), 0x40 );
  listen( 2 );
  CHECK_EQ( highest(), 0 );
  /* up, from 0, stops at 32 */
  wr( 0x4080, 0x40 );
  fds_frames( 3 );
  CHECK_EQ( rd( 0x4090 ), 0x40 | 32 );
  /* $4083 bit 6 holds it */
  wr( 0x4080, 0x80 | 20 );
  wr( 0x4080, 0x00 );
  wr( 0x4083, 0x40 | 1 );
  fds_frames( 2 );
  CHECK_EQ( rd( 0x4090 ), 0x40 | 20 );
  /* and so does $408A = 0 */
  wr( 0x4083, 0x01 );
  wr( 0x408a, 0x00 );
  fds_frames( 2 );
  CHECK_EQ( rd( 0x4090 ), 0x40 | 20 );
  /* the modulator's envelope the same way, read at $4092 */
  wr( 0x408a, 0xe8 );
  wr( 0x4084, 0x80 | 10 );
  CHECK_EQ( rd( 0x4092 ), 0x40 | 10 );
  wr( 0x4084, 0x40 );
  fds_frames( 2 );
  CHECK_EQ( rd( 0x4092 ), 0x40 | 32 );
}

static void modulator()
{
  /* the counter at +63, gain 32, the modulator stopped: temp = ( 63 * 32 + $400 ) >> 4 = 190 */
  machine();
  square( 256 );
  wr( 0x4084, 0x80 | 32 );
  wr( 0x4085, 0x3f );
  fds_frames( 1 );
  listen( 10 );
  double d = periods( 256, 190 );
  int nEdges = edges( 0, 63 );
  CHECK( nEdges >= (int)d - 1 && nEdges <= (int)d + 1 );
  if ( !( nEdges >= (int)d - 1 && nEdges <= (int)d + 1 ) )
    fprintf( stderr, "  counter +63: %d periods, %.1f expected\n", nEdges, d );
  /* at -64: -2048 + $400 >> 4, 8 bits: 192 ( the same as +64 would be ) */
  wr( 0x4085, 0x40 );
  fds_frames( 1 );
  listen( 10 );
  d = periods( 256, 192 );
  nEdges = edges( 0, 63 );
  CHECK( nEdges >= (int)d - 1 && nEdges <= (int)d + 1 );
  /* -1 at gain 32: -32 + $400 >> 4 = 62, no rounding up for a negative */
  wr( 0x4085, 0x7f );
  fds_frames( 1 );
  listen( 10 );
  d = periods( 256, 62 );
  nEdges = edges( 0, 63 );
  CHECK( nEdges >= (int)d - 1 && nEdges <= (int)d + 1 );
  /* +1 at gain 1: 1, rounded up by 2: ( 1 + $20 + $400 ) >> 4 = 66 ( at a pitch high enough to tell it from
     65 ); -1: no rounding, 63 */
  wr( 0x4084, 0x80 | 1 );
  wr( 0x4085, 0x01 );
  wr( 0x4082, 2000 & 0xff );
  wr( 0x4083, 2000 >> 8 );
  fds_frames( 1 );
  listen( 10 );
  d = periods( 2000, 66 );
  nEdges = edges( 0, 63 );
  CHECK( nEdges >= (int)d - 1 && nEdges <= (int)d + 1 );
  if ( !( nEdges >= (int)d - 1 && nEdges <= (int)d + 1 ) )
    fprintf( stderr, "  counter +1, gain 1: %d periods, %.1f expected\n", nEdges, d );
  wr( 0x4085, 0x7f );
  fds_frames( 1 );
  listen( 10 );
  d = periods( 2000, 63 );
  nEdges = edges( 0, 63 );
  CHECK( nEdges >= (int)d - 1 && nEdges <= (int)d + 1 );

  /* the table: written while $4087 bit 7 is set, 32 entries; all 4 ( the counter to 0 ): run by the
     modulator, the pitch is the plain one again within a step */
  machine();
  square( 256 );
  wr( 0x4084, 0x80 | 32 );
  wr( 0x4087, 0x80 );
  for ( int n = 0; n < 32; ++n )
    wr( 0x4088, 4 );
  wr( 0x4085, 0x3f );
  wr( 0x4086, 0xff );
  wr( 0x4087, 0x0f );            /* running, a step every 16 * 4096 / 4095 clocks */
  fds_frames( 1 );
  listen( 10 );
  d = periods( 256, 64 );
  nEdges = edges( 0, 63 );
  CHECK( nEdges >= (int)d - 1 && nEdges <= (int)d + 1 );
  /* not written while it runs: still all 4 ( all +1 would have the pitch climb ) */
  for ( int n = 0; n < 32; ++n )
    wr( 0x4088, 1 );
  wr( 0x4085, 0x3f );
  fds_frames( 1 );
  listen( 10 );
  nEdges = edges( 0, 63 );
  CHECK( nEdges >= (int)d - 1 && nEdges <= (int)d + 1 );

  /* all +1 at a slow pitch: the counter climbs 0, 1, 2 ... one at each step of the table ( each entry is
     stepped on twice ), so the pitch goes up: more periods in the second five frames than in the first */
  machine();
  square( 256 );
  wr( 0x4084, 0x80 | 32 );
  wr( 0x4087, 0x80 );
  for ( int n = 0; n < 32; ++n )
    wr( 0x4088, 1 );
  wr( 0x4085, 0x00 );
  wr( 0x4086, 0x10 );
  wr( 0x4087, 0x00 );            /* a step every 16 * 4096 / 16 clocks: 7.3 a frame */
  listen( 5 );
  int nFirst = edges( 0, 63 );
  listen( 5 );
  int nSecond = edges( 0, 63 );
  CHECK( nSecond > nFirst );

  /* all -1: the counter down from 0, 7.3 a frame, the temp from 64 down by 2 a step ( to 6 in four frames;
     below -32 it would wrap round to 254 ): in the second two frames under half the periods of the first two */
  machine();
  square( 2000 );
  wr( 0x4084, 0x80 | 32 );
  wr( 0x4087, 0x80 );
  for ( int n = 0; n < 32; ++n )
    wr( 0x4088, 7 );
  wr( 0x4085, 0x00 );
  wr( 0x4086, 0x10 );
  wr( 0x4087, 0x00 );
  listen( 2 );
  nFirst = edges( 0, 63 );
  listen( 2 );
  nSecond = edges( 0, 63 );
  CHECK( nSecond * 2 < nFirst );
  if ( !( nSecond * 2 < nFirst ) )
    fprintf( stderr, "  all -1: %d then %d periods\n", nFirst, nSecond );
}

static void state_round_trip()
{
  /* a modulated note with its envelope going: saved, ten frames heard; loaded, the same ten frames */
  static BYTE abyFirst[ 10 * 735 ];
  machine();
  square( 700 );
  wr( 0x4080, 0x00 | 3 );
  wr( 0x4084, 0x80 | 7 );
  wr( 0x4087, 0x80 );
  for ( int n = 0; n < 32; ++n )
    wr( 0x4088, ( n * 5 ) & 7 );
  wr( 0x4086, 0x40 );
  wr( 0x4087, 0x01 );
  fds_frames( 3 );
  CHECK_EQ( NesState_Save( STATE_PATH, NULL, 0 ), 0 );
  listen( 10 );
  CHECK_EQ( g_nSnd, 10 * 735 );
  memcpy( abyFirst, g_abySnd, sizeof abyFirst );
  CHECK( highest() > 0 );
  CHECK_EQ( NesState_Load( STATE_PATH ), 0 );
  listen( 10 );
  CHECK_EQ( g_nSnd, 10 * 735 );
  CHECK( memcmp( abyFirst, g_abySnd, sizeof abyFirst ) == 0 );
  remove( STATE_PATH );
}

int main()
{
  silent_at_start();
  pitch_and_volume();
  halt_and_wave_ram();
  envelopes();
  modulator();
  state_round_trip();
  free( ROM );
  ROM = NULL;
  return unit_done();
}
