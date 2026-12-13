// unit-sources: src/InfoNES.cpp src/InfoNES_Mapper.cpp src/InfoNES_pAPU.cpp src/K6502.cpp src/NES_Video.cpp src/NES_State.cpp
// unit-flags: -Isrc -Itests
/* Pattern writes through $2006/$2007: a board with pattern RAM beside its ROM (TQROM, mapper 119) writes the
   RAM's pages and never the ROM image; a ROM-only board (NROM) writes nothing; a RAM-only one writes. Each case
   is a small 6502 program run by the core's own CPU. */
#include "unit.h"
#define main host_main
#include "host_main.cpp"   /* the PC harness: the core's callbacks */
#undef main
#include "InfoNES_Mapper.h"
#include "K6502.h"

static BYTE image[ 16 + 8 * 0x4000 + 8 * 0x2000 ];

#define LDA( v )   0xa9, (v)
#define STA( a )   0x8d, (BYTE)( (a) & 0xff ), (BYTE)( (a) >> 8 )

static void run( int nMapper, int nChr, const BYTE *pbyCode, size_t nCode )
{
  static const char *path = "build/unit/chrram.nes";
  memset( image, 0, sizeof image );
  memcpy( image, "NES\x1a", 4 );
  image[ 4 ] = 8;
  image[ 5 ] = (BYTE)nChr;
  image[ 6 ] = (BYTE)( ( nMapper & 0x0f ) << 4 );
  image[ 7 ] = (BYTE)( nMapper & 0xf0 );
  for ( int nBank = 0; nBank < 16; ++nBank )
  {
    BYTE *b = image + 16 + nBank * 0x2000;
    memset( b + 0x100, 0xea, 0x100 );
    memcpy( b + 0x100, pbyCode, nCode );
    b[ 0x200 ] = 0x4c; b[ 0x201 ] = 0x00; b[ 0x202 ] = 0xe2;   /* $E200: jumps to itself */
    b[ 0x1ffa ] = 0x00; b[ 0x1ffb ] = 0xe1;
    b[ 0x1ffc ] = 0x00; b[ 0x1ffd ] = 0xe1;
    b[ 0x1ffe ] = 0x00; b[ 0x1fff ] = 0xe1;
  }
  for ( int i = 0; i < nChr * 0x2000; ++i )
    image[ 16 + 8 * 0x4000 + i ] = (BYTE)( 0x55 ^ ( i >> 10 ) );
  FILE *f = fopen( path, "wb" );
  fwrite( image, 1, 16 + 8 * 0x4000 + nChr * 0x2000, f );
  fclose( f );
  CHECK_EQ( InfoNES_Load( path ), 0 );
  K6502_Reset();
  K6502_Step( 3000 );
}

int main()
{
  /* TQROM: R0 ( 2K at $0000 ) is RAM page 0 ( bit 6 ), R2 ( 1K at $1000 ) is ROM bank 3. $0010 is written with
     $AB, $1010 with $CD. */
  {
    static const BYTE code[] = {
      LDA( 0 ), STA( 0x8000 ), LDA( 0x40 ), STA( 0x8001 ),
      LDA( 2 ), STA( 0x8000 ), LDA( 3 ), STA( 0x8001 ),
      LDA( 0x00 ), STA( 0x2006 ), LDA( 0x10 ), STA( 0x2006 ), LDA( 0xab ), STA( 0x2007 ),
      LDA( 0x10 ), STA( 0x2006 ), LDA( 0x10 ), STA( 0x2006 ), LDA( 0xcd ), STA( 0x2007 ) };
    run( 119, 8, code, sizeof code );
    CHECK( PPUBANK[ 0 ] == CRAMPAGE( 0 ) );
    CHECK( PPUBANK[ 4 ] == VROMPAGE( 3 ) );
    CHECK_EQ( PPUBANK[ 0 ][ 0x10 ], 0xab );         /* the RAM took it */
    CHECK_EQ( VROM[ 3 * 0x400 + 0x10 ], 0x55 ^ 3 ); /* the ROM did not */
    InfoNES_ReleaseRom();
  }
  /* NROM with pattern ROM: nothing changes */
  {
    static const BYTE code[] = { LDA( 0x00 ), STA( 0x2006 ), LDA( 0x10 ), STA( 0x2006 ), LDA( 0xab ), STA( 0x2007 ) };
    run( 0, 1, code, sizeof code );
    CHECK_EQ( VROM[ 0x10 ], 0x55 );
    InfoNES_ReleaseRom();
  }
  /* UNROM with pattern RAM: written */
  {
    static const BYTE code[] = { LDA( 0x00 ), STA( 0x2006 ), LDA( 0x10 ), STA( 0x2006 ), LDA( 0xab ), STA( 0x2007 ) };
    run( 2, 0, code, sizeof code );
    CHECK_EQ( PPUBANK[ 0 ][ 0x10 ], 0xab );
    InfoNES_ReleaseRom();
  }
  return unit_done();
}
