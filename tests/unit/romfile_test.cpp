// unit-flags: -Isrc
/* src/InfoNES_RomFile.h: a .nes file's contents taken in, and every way a file can be wrong refused with
   nothing left behind; the same for a Disk System disk ( a .fds file, with its 16 byte header or without ). */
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

/* A disk of nSides sides, each byte telling where it lies; bHeader: with the .fds file's 16 bytes in front,
   which say nSays sides. Returns the file's size. */
static BYTE disk[ 16 + 9 * DISK_SIDE_BYTES + 100 ];

static size_t make_disk( int nSides, int bHeader, int nSays )
{
  size_t n = 0;
  memset( disk, 0, sizeof disk );
  if ( bHeader )
  {
    memcpy( disk, "FDS\x1a", 4 );
    disk[ 4 ] = (BYTE)nSays;
    n = 16;
  }
  for ( int nSide = 0; nSide < nSides; ++nSide )
  {
    BYTE *p = disk + n;
    for ( int i = 0; i < DISK_SIDE_BYTES; ++i )
      p[ i ] = (BYTE)( i * 7 + nSide * 31 + 3 );
    memcpy( p, "\x01*NINTENDO-HVC*", 15 );
    p[ 21 ] = (BYTE)nSide;
    n += DISK_SIDE_BYTES;
  }
  return n;
}

/* The disk as the core gets it: the sides twice ( as the file has them, and the ones the drive works on ),
   the last 8K left for the BIOS, mapper 20 */
static void check_disk( const BYTE *pbySides, int nSides )
{
  const size_t nBytes = (size_t)nSides * DISK_SIDE_BYTES;
  CHECK_EQ( NesDisk_Sides(), nSides );
  CHECK( memcmp( NesHeader.byID, "FDS\x1a", 4 ) == 0 );
  CHECK_EQ( ( NesHeader.byInfo1 >> 4 ) | ( NesHeader.byInfo2 & 0xf0 ), 20 );
  CHECK_EQ( NesHeader.byVRomSize, 0 );
  CHECK( VROM == NULL );
  CHECK( ROM != NULL );
  if ( !ROM )
    return;
  CHECK( (size_t)NesHeader.byRomSize * 0x4000 >= 2 * nBytes + 0x2000 );
  CHECK( NesDisk_Original( 0 ) == ROM && memcmp( ROM, pbySides, nBytes ) == 0 );
  CHECK( NesDisk_Data( 0 ) == ROM + nBytes && memcmp( NesDisk_Data( 0 ), pbySides, nBytes ) == 0 );
  CHECK( NesDisk_Data( nSides - 1 ) + DISK_SIDE_BYTES <= NesDisk_Bios() );
  CHECK( NesDisk_Bios() + 0x2000 == ROM + (size_t)NesHeader.byRomSize * 0x4000 );
  CHECK_EQ( NesDisk_Data( nSides - 1 )[ 21 ], nSides - 1 );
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

  /* A disk: one to eight sides, with the .fds header and without */
  for ( int nSides = 1; nSides <= DISK_MAX_SIDES; ++nSides )
  {
    n = make_disk( nSides, 1, nSides );
    CHECK( InfoNES_ReadRomImage( disk, n ) == NULL );
    check_disk( disk + 16, nSides );
    CHECK_EQ( SRAM[ 0 ], 0 );
    n = make_disk( nSides, 0, 0 );
    CHECK( InfoNES_ReadRomImage( disk, n ) == NULL );
    check_disk( disk, nSides );
  }
  /* The header's number of sides counts where the file is longer; a header that says none: as many as there are */
  n = make_disk( 3, 1, 2 );
  CHECK( InfoNES_ReadRomImage( disk, n ) == NULL );
  check_disk( disk + 16, 2 );
  n = make_disk( 3, 1, 0 );
  CHECK( InfoNES_ReadRomImage( disk, n ) == NULL );
  check_disk( disk + 16, 3 );
  /* More bytes than whole sides ( some files have a trailer ): the whole sides */
  n = make_disk( 2, 0, 0 );
  CHECK( InfoNES_ReadRomImage( disk, n + 100 ) == NULL );
  check_disk( disk, 2 );
  n = make_disk( 1, 1, 1 );
  CHECK( InfoNES_ReadRomImage( disk, n + 100 ) == NULL );
  check_disk( disk + 16, 1 );

  /* Cut short: a header that promises more sides than the file has, a side one byte short, only a header */
  n = make_disk( 1, 1, 2 );
  CHECK_STR( InfoNES_ReadRomImage( disk, n ), "Disk image is cut short" );
  CHECK( nothing_left() );
  n = make_disk( 2, 1, 2 );
  CHECK_STR( InfoNES_ReadRomImage( disk, n - 1 ), "Disk image is cut short" );
  CHECK( nothing_left() );
  n = make_disk( 1, 1, 1 );
  CHECK_STR( InfoNES_ReadRomImage( disk, n - 1 ), "Disk image is cut short" );
  CHECK_STR( InfoNES_ReadRomImage( disk, 16 ), "Disk image is cut short" );
  CHECK_STR( InfoNES_ReadRomImage( disk, 15 ), "Disk image is cut short" );
  CHECK_STR( InfoNES_ReadRomImage( disk, 4 ), "Disk image is cut short" );
  CHECK( nothing_left() );
  n = make_disk( 1, 0, 0 );
  CHECK_STR( InfoNES_ReadRomImage( disk, n - 1 ), "Disk image is cut short" );
  CHECK_STR( InfoNES_ReadRomImage( disk, 15 ), "Disk image is cut short" );
  CHECK( nothing_left() );
  CHECK_STR( InfoNES_ReadRomImage( disk, 14 ), "Not a .nes file" );    /* too short to tell it is a disk */

  /* More sides than the emulator takes */
  n = make_disk( 9, 1, 9 );
  CHECK_STR( InfoNES_ReadRomImage( disk, n ), "Disk image has too many sides" );
  CHECK( nothing_left() );
  n = make_disk( 9, 0, 0 );
  CHECK_STR( InfoNES_ReadRomImage( disk, n ), "Disk image has too many sides" );
  CHECK( nothing_left() );
  n = make_disk( 1, 1, 255 );
  CHECK_STR( InfoNES_ReadRomImage( disk, n ), "Disk image is cut short" );

  /* The .fds header in front of something that is no disk's first block */
  n = make_disk( 1, 1, 1 );
  disk[ 16 ] = 2;
  CHECK_STR( InfoNES_ReadRomImage( disk, n ), "Not a Disk System disk" );
  CHECK( nothing_left() );
  n = make_disk( 1, 1, 1 );
  disk[ 16 + 14 ] = '+';
  CHECK_STR( InfoNES_ReadRomImage( disk, n ), "Not a Disk System disk" );
  CHECK( nothing_left() );
  /* ( later sides are not looked at here: a side that is no disk's is the drive's business ) */
  n = make_disk( 2, 1, 2 );
  memset( disk + 16 + DISK_SIDE_BYTES, 0xff, DISK_SIDE_BYTES );
  CHECK( InfoNES_ReadRomImage( disk, n ) == NULL );
  CHECK_EQ( NesDisk_Sides(), 2 );

  /* What the list of games reads from a file's first bytes */
  n = make_disk( 2, 1, 2 );
  CHECK_EQ( NesDisk_PeekSides( disk, 16 ), 2 );
  disk[ 4 ] = 0;
  CHECK_EQ( NesDisk_PeekSides( disk, 16 ), -1 );
  CHECK_EQ( NesDisk_PeekSides( disk, 15 ), 0 );
  CHECK_EQ( NesDisk_PeekSides( disk + 16, 16 ), -1 );
  CHECK_EQ( NesDisk_PeekSides( disk + 16, 14 ), 0 );
  make( 1, 1, 0 );
  CHECK_EQ( NesDisk_PeekSides( image, 16 ), 0 );

  /* A cartridge after a disk is a cartridge, and a disk after a cartridge has none of its pictures */
  n = make_disk( 1, 1, 1 );
  CHECK( InfoNES_ReadRomImage( disk, n ) == NULL );
  n = make( 1, 1, 0 );
  CHECK( InfoNES_ReadRomImage( image, n ) == NULL );
  CHECK_EQ( NesDisk_Sides(), 0 );
  CHECK( VROM != NULL );
  n = make_disk( 1, 1, 1 );
  CHECK( InfoNES_ReadRomImage( disk, n ) == NULL );
  check_disk( disk + 16, 1 );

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
    fp = fopen( pszPath, "wb" );
    n = make_disk( 2, 1, 2 );
    fwrite( disk, 1, n, fp );
    fclose( fp );
    fp = fopen( pszPath, "rb" );
    CHECK( InfoNES_ReadRomFile( fp ) == NULL );
    fclose( fp );
    check_disk( disk + 16, 2 );
    remove( pszPath );
  }

  free( ROM );
  free( VROM );
  return unit_done();
}
