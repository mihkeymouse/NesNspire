// unit-sources: src/InfoNES.cpp src/InfoNES_Mapper.cpp src/InfoNES_pAPU.cpp src/K6502.cpp src/NES_Video.cpp src/NES_State.cpp
// unit-flags: -Isrc -Itests
/* Small discrete boards whose bank registers had bits or addresses missing: Color Dreams (mapper 11, all of its
   2 program and 4 pattern bank bits) and mapper 241 (a write anywhere in $8000-$FFFF). */
#include "unit.h"
#define main host_main
#include "host_main.cpp"   /* the PC harness: the core's callbacks */
#undef main
#include "InfoNES_Mapper.h"

static BYTE image[ 16 + 16 * 0x4000 + 16 * 0x2000 ];

static void load( int nMapper, int nPrg16, int nChr8 )
{
  static const char *path = "build/unit/boards.nes";
  memset( image, 0, sizeof image );
  memcpy( image, "NES\x1a", 4 );
  image[ 4 ] = (BYTE)nPrg16;
  image[ 5 ] = (BYTE)nChr8;
  image[ 6 ] = (BYTE)( ( nMapper & 0x0f ) << 4 );
  image[ 7 ] = (BYTE)( nMapper & 0xf0 );
  FILE *f = fopen( path, "wb" );
  fwrite( image, 1, 16 + nPrg16 * 0x4000 + nChr8 * 0x2000, f );
  fclose( f );
  CHECK_EQ( InfoNES_Load( path ), 0 );
}

int main()
{
  /* Color Dreams, 128K program and 128K pattern ROM: $73 is program bank 3, pattern bank 7; $F2 bank 2 and 15 */
  load( 11, 8, 16 );
  MapperWrite( 0x8000, 0x73 );
  CHECK( ROMBANK0 == ROMPAGE( 12 ) && ROMBANK3 == ROMPAGE( 15 ) );
  CHECK( PPUBANK[ 0 ] == VROMPAGE( 56 ) && PPUBANK[ 7 ] == VROMPAGE( 63 ) );
  MapperWrite( 0xc000, 0xf2 );
  CHECK( ROMBANK0 == ROMPAGE( 8 ) );
  CHECK( PPUBANK[ 0 ] == VROMPAGE( 120 ) );
  InfoNES_ReleaseRom();

  /* Mapper 241, 256K: a write at $C123 is as one at $8000 */
  load( 241, 16, 1 );
  MapperWrite( 0xc123, 5 );
  CHECK( ROMBANK0 == ROMPAGE( 20 ) && ROMBANK3 == ROMPAGE( 23 ) );
  MapperWrite( 0x8000, 2 );
  CHECK( ROMBANK0 == ROMPAGE( 8 ) );
  InfoNES_ReleaseRom();
  return unit_done();
}
