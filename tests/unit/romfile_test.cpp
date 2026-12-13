// unit-flags: -Isrc
/* src/InfoNES_RomFile.h: a .nes file's contents taken in, and every way a file can be wrong refused with
   nothing left behind. */
#include "unit.h"
#include <stdlib.h>
#include "InfoNES.h"
#include "InfoNES_RomFile.h"

/* what the header's functions fill (the core's own, in src/InfoNES.cpp) */
BYTE *ROM, *VROM;
BYTE SRAM[ SRAM_SIZE ];
struct NesHeader_tag NesHeader;

static BYTE image[ 16 + 512 + 2 * 0x4000 + 0x2000 + 64 ];

/* A cartridge of nPrg 16K and nChr 8K, each byte telling where it lies */
static size_t make( int nPrg, int nChr, int bTrainer )
{
  size_t n = 16;
  memset( image, 0, sizeof image );
  memcpy( image, "NES\x1a", 4 );
  image[ 4 ] = (BYTE)nPrg;
  image[ 5 ] = (BYTE)nChr;
  image[ 6 ] = bTrainer ? 4 : 0;
  if ( bTrainer )
    for ( int i = 0; i < 512; ++i )
      image[ n++ ] = (BYTE)( 0x80 | i );
  for ( int i = 0; i < nPrg * 0x4000; ++i )
    image[ n++ ] = (BYTE)( i * 3 + 1 );
  for ( int i = 0; i < nChr * 0x2000; ++i )
    image[ n++ ] = (BYTE)( i * 5 + 2 );
  return n;
}

static int nothing_left()
{
  static const struct NesHeader_tag zero = {};
  for ( int i = 0; i < SRAM_SIZE; ++i )
    if ( SRAM[ i ] )
      return 0;
  return ROM == NULL && VROM == NULL && memcmp( &NesHeader, &zero, sizeof zero ) == 0;
}

int main()
{
  size_t n;

  /* A whole cartridge: the program and the pictures are copies, the header is the file's */
  n = make( 2, 1, 0 );
  memset( SRAM, 0x55, SRAM_SIZE );
  CHECK( InfoNES_ReadRomImage( image, n ) == NULL );
  CHECK_EQ( NesHeader.byRomSize, 2 );
  CHECK_EQ( NesHeader.byVRomSize, 1 );
  CHECK( ROM != NULL && ROM != image + 16 && memcmp( ROM, image + 16, 0x8000 ) == 0 );
  CHECK( VROM != NULL && memcmp( VROM, image + 16 + 0x8000, 0x2000 ) == 0 );
  CHECK_EQ( SRAM[ 0 ], 0 );           /* the RAM of the game before is cleared */
  CHECK_EQ( SRAM[ SRAM_SIZE - 1 ], 0 );

  /* More in the file than the header asks for ( a trailer many dumps have ) is fine */
  CHECK( InfoNES_ReadRomImage( image, n + 64 ) == NULL );

  /* With a trainer: it goes to $7000, and the program starts after it */
  n = make( 1, 0, 1 );
  CHECK( InfoNES_ReadRomImage( image, n ) == NULL );
  CHECK( memcmp( &SRAM[ 0x1000 ], image + 16, 512 ) == 0 );
  CHECK( memcmp( ROM, image + 16 + 512, 0x4000 ) == 0 );
  CHECK( VROM == NULL );

  /* One byte short, in every part */
  n = make( 2, 1, 0 );
  CHECK_STR( InfoNES_ReadRomImage( image, n - 1 ), "ROM file is cut short" );
  CHECK( nothing_left() );
  CHECK_STR( InfoNES_ReadRomImage( image, 16 + 0x8000 - 1 ), "ROM file is cut short" );
  CHECK( nothing_left() );
  CHECK_STR( InfoNES_ReadRomImage( image, 16 ), "ROM file is cut short" );
  CHECK( nothing_left() );
  n = make( 1, 0, 1 );
  CHECK_STR( InfoNES_ReadRomImage( image, n - 1 ), "ROM file is cut short" );
  CHECK( nothing_left() );

  /* Not a cartridge: no file, an empty one, less than a header, another file's first bytes */
  CHECK_STR( InfoNES_ReadRomImage( NULL, 0 ), "Not a .nes file" );
  CHECK( nothing_left() );
  CHECK_STR( InfoNES_ReadRomImage( image, 0 ), "Not a .nes file" );
  CHECK_STR( InfoNES_ReadRomImage( image, 15 ), "Not a .nes file" );
  CHECK( nothing_left() );
  n = make( 1, 1, 0 );
  image[ 3 ] = 0;
  CHECK_STR( InfoNES_ReadRomImage( image, n ), "Not a .nes file" );
  CHECK( nothing_left() );

  /* No program; an NES 2.0 header that says 4 MB or more */
  n = make( 0, 1, 0 );
  CHECK_STR( InfoNES_ReadRomImage( image, n ), "ROM has no program" );
  CHECK( nothing_left() );
  n = make( 1, 1, 0 );
  image[ 7 ] = 0x08;
  image[ 9 ] = 0x01;
  CHECK_STR( InfoNES_ReadRomImage( image, n ), "ROM too big (NES 2.0, 4MB or more)" );
  CHECK( nothing_left() );

  /* A good one after a bad one, and a bad one after a good one: nothing of the one before stays */
  n = make( 1, 1, 0 );
  CHECK( InfoNES_ReadRomImage( image, n ) == NULL );
  CHECK( ROM != NULL && VROM != NULL );
  CHECK( InfoNES_ReadRomImage( image, 20 ) != NULL );
  CHECK( nothing_left() );

  /* From an open file: the same, and an empty file is refused */
  {
    const char *pszPath = "build/unit/romfile-test.nes";
    FILE *fp = fopen( pszPath, "wb" );
    n = make( 2, 1, 0 );
    fwrite( image, 1, n, fp );
    fclose( fp );
    fp = fopen( pszPath, "rb" );
    CHECK( InfoNES_ReadRomFile( fp ) == NULL );
    fclose( fp );
    CHECK( ROM != NULL && memcmp( ROM, image + 16, 0x8000 ) == 0 );
    fp = fopen( pszPath, "wb" );
    fclose( fp );
    fp = fopen( pszPath, "rb" );
    CHECK_STR( InfoNES_ReadRomFile( fp ), "Not a .nes file" );
    fclose( fp );
    CHECK( nothing_left() );
    remove( pszPath );
  }

  free( ROM );
  free( VROM );
  return unit_done();
}
