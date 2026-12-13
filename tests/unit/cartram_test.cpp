// unit-sources: src/InfoNES.cpp src/InfoNES_Mapper.cpp src/InfoNES_pAPU.cpp src/K6502.cpp src/NES_Video.cpp src/NES_State.cpp
// unit-flags: -Isrc -Itests
/* $6000-$7FFF on a cartridge with a battery: the battery bit says only that the RAM is kept in a file. A mapper
   with registers there still gets the writes (Taito X1-005, mapper 80), a mapper with RAM pages there reads the
   page it chose (MMC5), and a plain board's RAM is the battery file's, as it always was. Each case is a small
   6502 program run by the core's own CPU. */
#include "unit.h"
#define main host_main
#include "host_main.cpp"   /* the PC harness: the core's callbacks */
#undef main
#include "InfoNES_Mapper.h"
#include "K6502.h"

static BYTE image[ 16 + 8 * 0x4000 + 8 * 0x2000 ];

/* A cartridge: mapper, 128K of program (every 8K bank the same program at $E100, and vectors to it), 64K of
   pictures; battery or not. Each 8K bank's byte at $x000 is its number, to tell banks apart. */
static const char *make( int nMapper, int bBattery, const BYTE *pbyCode, size_t nCode )
{
  static const char *path = "build/unit/cartram.nes";
  memset( image, 0, sizeof image );
  memcpy( image, "NES\x1a", 4 );
  image[ 4 ] = 8;
  image[ 5 ] = 8;
  image[ 6 ] = (BYTE)( ( nMapper & 0x0f ) << 4 | ( bBattery ? 2 : 0 ) );
  image[ 7 ] = (BYTE)( nMapper & 0xf0 );
  for ( int nBank = 0; nBank < 16; ++nBank )
  {
    BYTE *b = image + 16 + nBank * 0x2000;
    b[ 0 ] = (BYTE)nBank;
    memcpy( b + 0x100, pbyCode, nCode );
    b[ 0x1ffa ] = 0x00; b[ 0x1ffb ] = 0xe1;   /* NMI, reset, IRQ: $E100 */
    b[ 0x1ffc ] = 0x00; b[ 0x1ffd ] = 0xe1;
    b[ 0x1ffe ] = 0x00; b[ 0x1fff ] = 0xe1;
  }
  FILE *f = fopen( path, "wb" );
  fwrite( image, 1, sizeof image, f );
  fclose( f );
  return path;
}

static void run( const char *path )
{
  CHECK_EQ( InfoNES_Load( path ), 0 );
  memset( SRAM, 0, SRAM_SIZE );
  K6502_Reset();
  K6502_Step( 3000 );
}

#define LDA( v )   0xa9, (v)
#define STA( a )   0x8d, (BYTE)( (a) & 0xff ), (BYTE)( (a) >> 8 )
#define LDA_A( a ) 0xad, (BYTE)( (a) & 0xff ), (BYTE)( (a) >> 8 )
#define LOOP       0x4c, 0x00, 0xe2   /* (the program is at $E100; $E200 jumps to itself) */

int main()
{
  /* Taito X1-005 with a battery: the program bank at $8000 is set by a write to $7EFA, a mirroring write to
     $7EF6 leaves it as it is, and the RAM at $7F00 is written and read back. */
  for ( int bBattery = 0; bBattery <= 1; ++bBattery )
  {
    static const BYTE code[] = {
      LDA( 5 ), STA( 0x7efa ), LDA( 0xa3 ), STA( 0x7ef8 ), LDA( 0x5a ), STA( 0x7f10 ), LDA_A( 0x7f10 ), STA( 0x0000 ),
      LDA( 1 ), STA( 0x7ef6 ), LDA_A( 0x8000 ), STA( 0x0001 ), LOOP };
    BYTE prog[ 0x110 ];
    memset( prog, 0xea, sizeof prog );   /* (NOPs up to the loop at $E200) */
    memcpy( prog, code, sizeof code - 3 );
    prog[ 0x100 ] = 0x4c; prog[ 0x101 ] = 0x00; prog[ 0x102 ] = 0xe2;
    run( make( 80, bBattery, prog, 0x103 ) );
    CHECK_EQ( ROM_SRAM != 0, bBattery );
    CHECK( ROMBANK0 == ROMPAGE( 5 ) );   /* the register was written, and $7EF6 did not move the bank */
    CHECK_EQ( RAM[ 1 ], 5 );
    CHECK_EQ( RAM[ 0 ], 0x5a );
    CHECK_EQ( SRAM[ 0x1f10 ], 0x5a );    /* (the battery file holds the mapper's RAM) */
  }

  /* MMC5 with a battery: RAM page 0 is the battery's RAM, page 1 another; each reads back what was written to
     it, through $6000 and through $8000. */
  for ( int bBattery = 0; bBattery <= 1; ++bBattery )
  {
    static const BYTE code[] = {
      LDA( 2 ), STA( 0x5102 ), LDA( 1 ), STA( 0x5103 ),           /* RAM writes allowed */
      LDA( 0 ), STA( 0x5113 ), LDA( 0x11 ), STA( 0x6000 ),         /* page 0 */
      LDA( 1 ), STA( 0x5113 ), LDA( 0x22 ), STA( 0x6000 ),         /* page 1 */
      LDA_A( 0x6000 ), STA( 0x0000 ),
      LDA( 0 ), STA( 0x5113 ), LDA_A( 0x6000 ), STA( 0x0001 ) };
    BYTE prog[ 0x110 ];
    memset( prog, 0xea, sizeof prog );
    memcpy( prog, code, sizeof code );
    prog[ 0x100 ] = 0x4c; prog[ 0x101 ] = 0x00; prog[ 0x102 ] = 0xe2;
    run( make( 5, bBattery, prog, 0x103 ) );
    CHECK_EQ( RAM[ 0 ], 0x22 );
    CHECK_EQ( RAM[ 1 ], 0x11 );
    CHECK_EQ( SRAM[ 0 ], 0x11 );         /* page 0 is what the battery file keeps */
    CHECK( SRAMBANK == SRAM );
  }

  /* A plain board with a battery (MMC1, as Zelda's): the RAM is the file's, written and read */
  {
    BYTE prog[ 0x110 ];
    static const BYTE code[] = { LDA( 0x77 ), STA( 0x6123 ), LDA_A( 0x6123 ), STA( 0x0002 ) };
    memset( prog, 0xea, sizeof prog );
    memcpy( prog, code, sizeof code );
    prog[ 0x100 ] = 0x4c; prog[ 0x101 ] = 0x00; prog[ 0x102 ] = 0xe2;
    run( make( 1, 1, prog, 0x103 ) );
    CHECK_EQ( SRAM_PLAIN, 1 );
    CHECK_EQ( RAM[ 2 ], 0x77 );
    CHECK_EQ( SRAM[ 0x123 ], 0x77 );
  }

  InfoNES_ReleaseRom();
  return unit_done();
}
