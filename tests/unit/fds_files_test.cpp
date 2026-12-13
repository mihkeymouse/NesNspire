// unit-sources: src/InfoNES.cpp src/InfoNES_Mapper.cpp src/InfoNES_pAPU.cpp src/K6502.cpp src/NES_Video.cpp src/NES_State.cpp
// unit-flags: -Isrc -Itests -include tests/fds/rw_log.h
/* The Disk System BIOS' file routines ( src/mapper/InfoNES_Mapper_020_Bios.cpp ) on disks made here: a
   game's 6502 code calls LoadFiles, AppendFile, WriteFile, the four file count routines and GetDiskInfo as
   games do, and what they answer and leave in memory and on the disk is held against what a Disk System
   does. No BIOS file is needed. With FDS_BIOS=FILE in the environment the same checks run on that real BIOS
   too ( the ones that are about the emulator alone left out ): that is how these facts were checked. */
#include "unit.h"
#include <stddef.h>
#define main host_main
#include "host_main.cpp"
#undef main
#include "fds/machine.h"
#include "fds/cases.h"

/* the bytes fds_test_disk() makes its files of */
static BYTE g_abyData[ 4096 ];

static BYTE ppu( unsigned wAddr )
{
  return PPUBANK[ wAddr >> 10 ][ wAddr & 0x3ff ];
}

/* A machine with the test disk ( or the one pDisk makes ), nSide in the drive, memory random */
static int machine( void ( *pDisk )() = NULL, int nSide = 0, unsigned nSeed = 1 )
{
  if ( pDisk )
    pDisk();
  else
    fds_test_disk();
  if ( fds_machine() != 0 )
    return -1;
  if ( nSide != 0 )
  {
    NesDisk_Insert( nSide );
    PC = FDS_IDLE_AT;
    fds_poke( FDS_IDLE_AT, 0x4c );
    fds_poke( FDS_IDLE_AT + 1, (BYTE)FDS_IDLE_AT );
    fds_poke( FDS_IDLE_AT + 2, (BYTE)( FDS_IDLE_AT >> 8 ) );
    fds_frames( 100 );
  }
  pad_fixed = 0;
  fds_state( nSeed );
  return 0;
}

/* JSR wRoutine with A and the pointers behind it; the error it answers ( A ), or -1 if it never came back.
   X, Y and the flags are in the CPU's registers afterwards. */
static int bios( unsigned wRoutine, BYTE byA, const unsigned *pwBehind, int nBehind )
{
  FdsCall call;
  memset( &call, 0, sizeof call );
  call.a = byA;
  call.s = 0xf0;
  call.p = 0x04;
  fds_jsr( &call, wRoutine, pwBehind, nBehind );
  if ( fds_call( &call, 900 ) < 0 )
    return -1;
  return A;
}

/* LoadFiles for the IDs at p ( the disk asked for is at AT_DISK_ID already ) */
static int load( const BYTE *pbyList, int n )
{
  fds_list( pbyList, n );
  return bios( 0xe1f8, 0, fds_two_ptrs, 2 );
}

/* The number of files a side says it has, and its n-th file's header block ( or NULL ) */
static int disk_count( int nSide )
{
  const BYTE *p = NesDisk_Data( nSide );
  return p[ 56 ] == 2 ? p[ 57 ] : -1;
}

static const BYTE *disk_file( int nSide, int nFile )
{
  const BYTE *p = NesDisk_Data( nSide ) + 58;
  const BYTE *pEnd = NesDisk_Data( nSide ) + DISK_SIDE_BYTES;
  for ( ; ; )
  {
    if ( p + 17 > pEnd || p[ 0 ] != 3 )
      return NULL;
    if ( nFile-- == 0 )
      return p;
    p += 17 + ( p[ 13 ] | ( p[ 14 ] << 8 ) );
  }
}

static void test_load()
{
  static const BYTE abyThree[] = { 0x00, 0x10, 0x20, 0xff };
  static const BYTE abySame[] = { 0x30, 0xff };
  static const BYTE abyWrap[] = { 0x40, 0xff };
  static const BYTE abyBoot[] = { 0xff, 0x00, 0x60 };
  static const BYTE abyHidden[] = { 0x70, 0xff };
  static const BYTE abyOrder[] = { 0x60, 0x50, 0x00, 0xff };
  BYTE abyBefore[ 0x100 ];

  /* Three files by their IDs, from whatever disk is in: to memory, to the pattern tables, to the name tables */
  CHECK_EQ( machine(), 0 );
  fds_ask_any();
  CHECK_EQ( load( abyThree, sizeof abyThree ), 0 );
  CHECK_EQ( X, 0 );
  CHECK_EQ( Y, 3 );                       /* how many were loaded */
  CHECK( F & 0x02 );                      /* and the zero flag says no error */
  CHECK( memcmp( SRAM, g_abyData, 300 ) == 0 );
  {
    int nBad = 0;
    for ( int n = 0; n < 512; ++n )
      nBad += ppu( 0x0800 + n ) != g_abyData[ 300 + n ];
    for ( int n = 0; n < 96; ++n )
      nBad += ppu( 0x2100 + n ) != g_abyData[ 812 + n ];
    CHECK_EQ( nBad, 0 );
  }
  CHECK_EQ( RAM[ 0x0e ], 3 );             /* the BIOS' own count of them */
  CHECK_EQ( RAM[ 0x06 ], 0 );             /* the files still to look at */
  CHECK_EQ( NesDisk_Changed(), 0 );       /* reading changes nothing */

  /* The disk asked for by its ten bytes, and it is that one */
  CHECK_EQ( machine(), 0 );
  fds_ask_side_a();
  CHECK_EQ( load( abyThree, sizeof abyThree ), 0 );
  CHECK_EQ( Y, 3 );

  /* Two files with one ID are both loaded. The one that goes below $0200 is read and stored nowhere, and counts. */
  CHECK_EQ( machine(), 0 );
  fds_ask_any();
  memcpy( abyBefore, RAM + 0x200, 0x100 );
  CHECK_EQ( load( abySame, sizeof abySame ), 0 );
  CHECK_EQ( Y, 2 );
  CHECK( memcmp( SRAM + 0x400, g_abyData + 1164, 40 ) == 0 );
  CHECK( memcmp( abyBefore, RAM + 0x200, 0x100 ) == 0 );    /* ( it is $0180-$027F: none of it is stored ) */

  /* A file that would go past the top of memory: the same */
  CHECK_EQ( machine(), 0 );
  fds_ask_any();
  memcpy( abyBefore, RAM + 0x10, 0x40 );
  CHECK_EQ( load( abyWrap, sizeof abyWrap ), 0 );
  CHECK_EQ( Y, 1 );
  CHECK( memcmp( abyBefore, RAM + 0x10, 0x40 ) == 0 );

  /* A list that starts with $FF: the files for power on, those with an ID up to the disk's 26th byte ( $20 here ) */
  CHECK_EQ( machine(), 0 );
  fds_ask_any();
  CHECK_EQ( load( abyBoot, sizeof abyBoot ), 0 );
  CHECK_EQ( Y, 3 );
  CHECK( memcmp( SRAM, g_abyData, 300 ) == 0 );
  CHECK( memcmp( SRAM + 0x1000, g_abyData, 16 ) != 0 );     /* ( "BIG", ID $60, is not one of them ) */

  /* The order of the list does not matter: the files come in the disk's order */
  CHECK_EQ( machine(), 0 );
  fds_ask_any();
  CHECK_EQ( load( abyOrder, sizeof abyOrder ), 0 );
  CHECK_EQ( Y, 3 );
  CHECK( memcmp( SRAM, g_abyData, 300 ) == 0 );
  CHECK_EQ( SRAM[ 0x800 ], g_abyData[ 1268 ] );
  CHECK( memcmp( SRAM + 0x1000, g_abyData, 4096 ) == 0 );

  /* A file behind the number of files the side says it has is not there */
  CHECK_EQ( machine(), 0 );
  fds_ask_any();
  CHECK_EQ( load( abyHidden, sizeof abyHidden ), 0 );
  CHECK_EQ( Y, 0 );
  CHECK( memcmp( SRAM + 0x900, g_abyData + 1300, 16 ) != 0 );

  /* A list has at most 20 IDs: the 20th is looked at, a 21st is not */
  for ( int nAt = 19; nAt <= 20; ++nAt )
  {
    BYTE abyList[ 24 ];
    CHECK_EQ( machine(), 0 );
    fds_ask_any();
    memset( abyList, 0xee, sizeof abyList );
    abyList[ nAt ] = 0x50;
    CHECK_EQ( load( abyList, sizeof abyList ), 0 );
    CHECK_EQ( Y, nAt == 19 ? 1 : 0 );
  }
}

static void test_wrong_disk()
{
  static const BYTE abyOne[] = { 0x00, 0xff };
  /* which of the ten bytes differs: the maker 4, the game's name and kind 5, the version 6, the side 7, the
     disk 8, the two after it 9 and $10 */
  static const BYTE abyError[ 10 ] = { 0x04, 0x05, 0x05, 0x05, 0x05, 0x06, 0x07, 0x08, 0x09, 0x10 };

  for ( int n = 0; n < 10; ++n )
  {
    CHECK_EQ( machine(), 0 );
    fds_ask_side_a();
    fds_poke( AT_DISK_ID + n, (BYTE)( fds_id_side_a[ n ] + 1 ) );
    memset( SRAM, 0x11, 300 );
    CHECK_EQ( load( abyOne, sizeof abyOne ), abyError[ n ] );
    CHECK_EQ( X, abyError[ n ] );
    CHECK_EQ( Y, 0 );
    CHECK( !( F & 0x02 ) );
    CHECK_EQ( SRAM[ 0 ], 0x11 );          /* nothing was loaded */
    /* $FF there: any */
    fds_poke( AT_DISK_ID + n, 0xff );
    CHECK_EQ( load( abyOne, sizeof abyOne ), 0 );
    CHECK_EQ( Y, 1 );
  }

  /* Side B in the drive and side A asked for: error 7, the drive told to stop */
  CHECK_EQ( machine( NULL, 1 ), 0 );
  fds_ask_side_a();
  CHECK_EQ( load( abyOne, sizeof abyOne ), 0x07 );
  CHECK_EQ( NesDisk_Side(), 1 );
  CHECK_EQ( RAM[ 0xfa ] & 0x02, 0x02 );   /* ( the BIOS' copy of $4025 ) */

  /* No disk: error 1 */
  CHECK_EQ( machine( NULL, -1 ), 0 );
  fds_ask_any();
  CHECK_EQ( load( abyOne, sizeof abyOne ), 0x01 );
  CHECK_EQ( Y, 0 );

  if ( !fds_bios )
  {
    /* The emulator's own: with NesDisk_AutoSide() on, the side that is asked for is put in, if it is the
       only one that fits what is asked for */
    static const BYTE abyB[] = { 0x02, 0xff };
    CHECK_EQ( machine( NULL, 1 ), 0 );
    NesDisk_AutoSide( 1 );
    fds_ask_side_a();
    CHECK_EQ( load( abyOne, sizeof abyOne ), 0 );
    CHECK_EQ( Y, 1 );
    CHECK_EQ( NesDisk_Side(), 0 );
    CHECK( memcmp( SRAM, g_abyData, 300 ) == 0 );
    /* and back: side B by its number alone */
    fds_ask_any();
    fds_poke( AT_DISK_ID + 6, 0x01 );
    CHECK_EQ( load( abyB, sizeof abyB ), 0 );
    CHECK_EQ( Y, 1 );
    CHECK_EQ( NesDisk_Side(), 1 );
    CHECK( memcmp( SRAM + 0xb00, g_abyData + 1500, 100 ) == 0 );
    /* a game's name no side has: the error, and the side stays */
    fds_ask_side_a();
    fds_poke( AT_DISK_ID + 2, 'X' );
    CHECK_EQ( load( abyOne, sizeof abyOne ), 0x05 );
    CHECK_EQ( NesDisk_Side(), 1 );
    /* what two sides fit ( any side of this game but the one that is in... there is one ): put in;
       what fits none but the one in the drive needs no change */
    fds_ask_any();
    CHECK_EQ( load( abyB, sizeof abyB ), 0 );
    CHECK_EQ( NesDisk_Side(), 1 );
  }
}

static void test_damaged()
{
  static const BYTE abyFour[] = { 0x00, 0x10, 0x20, 0x30, 0xff };

  /* A side that ends behind its third file's header: the two before it are loaded, then error $25 ( no
     block of data where one has to be ). The BIOS tries twice, and its count of files is of both tries:
     three headers that were asked for, twice. */
  CHECK_EQ( machine( disk_cut_in_file ), 0 );
  fds_ask_any();
  CHECK_EQ( load( abyFour, sizeof abyFour ), 0x25 );
  CHECK_EQ( Y, 6 );
  CHECK( memcmp( SRAM, g_abyData, 300 ) == 0 );

  /* A file's header block that says it is data: $24 */
  CHECK_EQ( machine( disk_wrong_block ), 0 );
  fds_ask_any();
  CHECK_EQ( load( abyFour, sizeof abyFour ), 0x24 );
  CHECK_EQ( Y, 2 );                       /* ( the first file, in each of the two tries ) */

  /* No block with the number of files: $23 */
  CHECK_EQ( machine( disk_no_count ), 0 );
  fds_ask_any();
  CHECK_EQ( load( abyFour, sizeof abyFour ), 0x23 );
  CHECK_EQ( Y, 0 );

  /* A file whose header says more bytes than the side has: in this emulator's drive no block is there, $25 */
  CHECK_EQ( machine( disk_file_past_end ), 0 );
  fds_ask_any();
  CHECK_EQ( load( abyFour, sizeof abyFour ), 0x25 );
  CHECK_EQ( Y, 4 );

  /* The first block's text changed under a running game: $21 */
  CHECK_EQ( machine(), 0 );
  NesDisk_Data( 0 )[ 5 ] ^= 0x20;
  fds_ask_any();
  CHECK_EQ( load( abyFour, sizeof abyFour ), 0x21 );
  /* and its kind of block: $22 */
  CHECK_EQ( machine(), 0 );
  NesDisk_Data( 0 )[ 0 ] = 2;
  fds_ask_any();
  CHECK_EQ( load( abyFour, sizeof abyFour ), 0x22 );
}

static void test_write()
{
  static const BYTE abyNew[] = { 0x80, 0xff };
  static const BYTE abyOld[] = { 0x20, 0x30, 0xff };
  const BYTE *p;

  /* AppendFile: behind the side's last file ( the one the number of files does not count is gone ) */
  CHECK_EQ( machine(), 0 );
  fds_ask_side_a();
  fds_file_header( 0x80, 100, AT_DATA, 0 );
  CHECK_EQ( disk_count( 0 ), 8 );
  CHECK_EQ( bios( 0xe237, 0x00, fds_write_ptrs, 2 ), 0 );
  CHECK_EQ( X, 0 );
  CHECK( F & 0x02 );
  CHECK_EQ( disk_count( 0 ), 9 );
  p = disk_file( 0, 8 );
  CHECK( p != NULL );
  if ( p )
  {
    CHECK_EQ( p[ 1 ], 8 );                                  /* its number */
    CHECK_EQ( p[ 2 ], 0x80 );                               /* its ID */
    CHECK( memcmp( p + 3, "NEWFILE ", 8 ) == 0 );
    CHECK_EQ( p[ 11 ] | ( p[ 12 ] << 8 ), 0x6c00 );         /* where it loads */
    CHECK_EQ( p[ 13 ] | ( p[ 14 ] << 8 ), 100 );
    CHECK_EQ( p[ 15 ], 0 );                                 /* its kind */
    CHECK_EQ( p[ 16 ], 4 );                                 /* the data block */
    CHECK( memcmp( p + 17, SRAM + ( AT_DATA - 0x6000 ), 100 ) == 0 );
  }
  CHECK( disk_file( 0, 9 ) == NULL );
  CHECK_EQ( NesDisk_Changed(), 1 );
  /* the .fds file's own bytes are as they were, and so is the other side */
  CHECK( memcmp( NesDisk_Original( 0 ), fds_image + 16, 2 * DISK_SIDE_BYTES ) == 0 );
  CHECK( memcmp( NesDisk_Data( 1 ), fds_image + 16 + DISK_SIDE_BYTES, DISK_SIDE_BYTES ) == 0 );
  /* and it loads */
  memset( SRAM + 0xc00, 0, 100 );
  CHECK_EQ( load( abyNew, sizeof abyNew ), 0 );
  CHECK_EQ( Y, 1 );
  CHECK( memcmp( SRAM + 0xc00, SRAM + ( AT_DATA - 0x6000 ), 100 ) == 0 );

  /* WriteFile with A = 2: as the third file; the files that were behind are gone */
  CHECK_EQ( machine(), 0 );
  fds_ask_side_a();
  fds_file_header( 0x80, 300, AT_DATA, 0 );
  CHECK_EQ( bios( 0xe239, 0x02, fds_write_ptrs, 2 ), 0 );
  CHECK_EQ( disk_count( 0 ), 3 );
  p = disk_file( 0, 2 );
  CHECK( p != NULL && p[ 1 ] == 2 && p[ 2 ] == 0x80 && ( p[ 13 ] | ( p[ 14 ] << 8 ) ) == 300 );
  CHECK( p != NULL && memcmp( p + 17, SRAM + ( AT_DATA - 0x6000 ), 300 ) == 0 );
  CHECK( disk_file( 0, 1 ) != NULL && disk_file( 0, 1 )[ 2 ] == 0x10 );      /* the ones before it stay */
  CHECK_EQ( load( abyOld, sizeof abyOld ), 0 );
  CHECK_EQ( Y, 0 );
  CHECK_EQ( load( abyNew, sizeof abyNew ), 0 );
  CHECK_EQ( Y, 1 );

  /* WriteFile with A = $FF is AppendFile */
  CHECK_EQ( machine(), 0 );
  fds_ask_side_a();
  fds_file_header( 0x81, 7, AT_DATA, 0 );
  CHECK_EQ( bios( 0xe239, 0xff, fds_write_ptrs, 2 ), 0 );
  CHECK_EQ( disk_count( 0 ), 9 );
  CHECK( disk_file( 0, 8 ) != NULL && disk_file( 0, 8 )[ 2 ] == 0x81 );

  /* A file from the picture memory ( its header's last byte not 0 ): the bytes at that address there */
  CHECK_EQ( machine(), 0 );
  fds_ask_side_a();
  fds_file_header( 0x82, 64, 0x0400, 1 );
  CHECK_EQ( bios( 0xe237, 0x00, fds_write_ptrs, 2 ), 0 );
  p = disk_file( 0, 8 );
  CHECK( p != NULL && p[ 15 ] == 1 );
  if ( p )
  {
    int nBad = 0;
    for ( int n = 0; n < 64; ++n )
      nBad += p[ 17 + n ] != ppu( 0x0400 + n );
    CHECK_EQ( nBad, 0 );
  }

  /* On side B, which has two files */
  CHECK_EQ( machine( NULL, 1 ), 0 );
  fds_ask_any();
  fds_file_header( 0x83, 20, AT_DATA, 0 );
  CHECK_EQ( bios( 0xe237, 0x00, fds_write_ptrs, 2 ), 0 );
  CHECK_EQ( disk_count( 1 ), 3 );
  CHECK_EQ( disk_count( 0 ), 8 );
  CHECK( disk_file( 1, 2 ) != NULL && disk_file( 1, 2 )[ 2 ] == 0x83 );
  CHECK( memcmp( NesDisk_Data( 0 ), fds_image + 16, DISK_SIDE_BYTES ) == 0 );

  /* Another disk than is asked for, no disk: the error, and the disk as it was */
  CHECK_EQ( machine(), 0 );
  fds_ask_side_a();
  fds_poke( AT_DISK_ID + 6, 0x01 );
  fds_file_header( 0x80, 100, AT_DATA, 0 );
  CHECK_EQ( bios( 0xe237, 0x00, fds_write_ptrs, 2 ), 0x07 );
  CHECK( memcmp( NesDisk_Data( 0 ), fds_image + 16, 2 * DISK_SIDE_BYTES ) == 0 );
  CHECK_EQ( NesDisk_Changed(), 0 );
  CHECK_EQ( machine( NULL, -1 ), 0 );
  fds_ask_any();
  fds_file_header( 0x80, 100, AT_DATA, 0 );
  CHECK_EQ( bios( 0xe237, 0x00, fds_write_ptrs, 2 ), 0x01 );
  CHECK( memcmp( NesDisk_Data( 0 ), fds_image + 16, 2 * DISK_SIDE_BYTES ) == 0 );

  /* A file the side has no room for: an error, and the number of files as before */
  CHECK_EQ( machine( disk_nearly_full ), 0 );
  fds_ask_any();
  fds_file_header( 0x80, 0x3800, 0x6000, 0 );
  CHECK( bios( 0xe237, 0x00, fds_write_ptrs, 2 ) > 0 );
  CHECK_EQ( disk_count( 0 ), 2 );
  /* one that fits */
  fds_file_header( 0x80, 0x2000, 0x6000, 0 );
  CHECK_EQ( bios( 0xe237, 0x00, fds_write_ptrs, 2 ), 0 );
  CHECK_EQ( disk_count( 0 ), 3 );
}

static void test_count()
{
  static const BYTE abyLast[] = { 0x60, 0xff };

  /* SetFileCount: A is the number; SetFileCount1: A + 1 */
  CHECK_EQ( machine(), 0 );
  fds_ask_side_a();
  CHECK_EQ( bios( 0xe305, 0x05, fds_one_ptr, 1 ), 0 );
  CHECK_EQ( disk_count( 0 ), 5 );
  CHECK_EQ( bios( 0xe301, 0x05, fds_one_ptr, 1 ), 0 );
  CHECK_EQ( disk_count( 0 ), 6 );
  /* ( the files are still on the disk: the last is seen again with the number 8 ) */
  CHECK_EQ( load( abyLast, sizeof abyLast ), 0 );
  CHECK_EQ( Y, 0 );
  CHECK_EQ( bios( 0xe305, 0x08, fds_one_ptr, 1 ), 0 );
  CHECK_EQ( load( abyLast, sizeof abyLast ), 0 );
  CHECK_EQ( Y, 1 );

  /* CheckFileCount: A becomes the number, if the side has that many; error $31 if it has fewer */
  CHECK_EQ( machine(), 0 );
  fds_ask_side_a();
  CHECK_EQ( bios( 0xe2b7, 0x03, fds_one_ptr, 1 ), 0 );
  CHECK_EQ( disk_count( 0 ), 3 );
  CHECK_EQ( bios( 0xe2b7, 0x03, fds_one_ptr, 1 ), 0 );
  CHECK_EQ( disk_count( 0 ), 3 );
  CHECK_EQ( bios( 0xe2b7, 0x04, fds_one_ptr, 1 ), 0x31 );
  CHECK_EQ( disk_count( 0 ), 3 );

  /* AdjustFileCount: A fewer; $31 if there are not that many */
  CHECK_EQ( machine(), 0 );
  fds_ask_side_a();
  CHECK_EQ( bios( 0xe2bb, 0x03, fds_one_ptr, 1 ), 0 );
  CHECK_EQ( disk_count( 0 ), 5 );
  CHECK_EQ( bios( 0xe2bb, 0x06, fds_one_ptr, 1 ), 0x31 );
  CHECK_EQ( disk_count( 0 ), 5 );
  CHECK_EQ( bios( 0xe2bb, 0x05, fds_one_ptr, 1 ), 0 );
  CHECK_EQ( disk_count( 0 ), 0 );

  /* Another disk: the error, nothing written */
  CHECK_EQ( machine(), 0 );
  fds_ask_side_a();
  fds_poke( AT_DISK_ID, 0x02 );
  CHECK_EQ( bios( 0xe305, 0x01, fds_one_ptr, 1 ), 0x04 );
  CHECK_EQ( bios( 0xe2bb, 0x01, fds_one_ptr, 1 ), 0x04 );
  CHECK_EQ( disk_count( 0 ), 8 );
  CHECK_EQ( NesDisk_Changed(), 0 );
}

static void test_info()
{
  static const unsigned awInfo[ 1 ] = { AT_INFO };
  static const char *const apszName[ 8 ] = { "FIRST   ", "PATTERNS", "NAMES   ", "LOWMEM  ", "SAMEID  ", "WRAP    ", "ONEBYTE ", "BIG     " };
  static const BYTE abyId[ 8 ] = { 0x00, 0x10, 0x20, 0x30, 0x30, 0x40, 0x50, 0x60 };

  /* The disk's ten bytes, the number of files, each file's ID and name, and what the files take on the
     disk: 261 bytes and its own for each, the high byte first */
  CHECK_EQ( machine(), 0 );
  memset( RAM + AT_INFO, 0xee, 0x80 );
  CHECK_EQ( bios( 0xe32a, 0x00, awInfo, 1 ), 0 );
  CHECK( memcmp( RAM + AT_INFO, fds_id_side_a, 10 ) == 0 );
  CHECK_EQ( RAM[ AT_INFO + 10 ], 8 );
  for ( int n = 0; n < 8; ++n )
  {
    CHECK_EQ( RAM[ AT_INFO + 11 + 9 * n ], abyId[ n ] );
    CHECK( memcmp( RAM + AT_INFO + 12 + 9 * n, apszName[ n ], 8 ) == 0 );
  }
  /* 300 + 512 + 96 + 256 + 40 + 64 + 1 + 4096 + 8 * 261 = 7453 = $1D1D */
  CHECK_EQ( RAM[ AT_INFO + 11 + 72 ], 0x1d );
  CHECK_EQ( RAM[ AT_INFO + 12 + 72 ], 0x1d );
  CHECK_EQ( RAM[ AT_INFO + 13 + 72 ], 0xee );

  /* Side B: two files, 32 + 100 + 2 * 261 = 654 = $028E */
  CHECK_EQ( machine( NULL, 1 ), 0 );
  memset( RAM + AT_INFO, 0xee, 0x80 );
  CHECK_EQ( bios( 0xe32a, 0x00, awInfo, 1 ), 0 );
  CHECK_EQ( RAM[ AT_INFO + 6 ], 1 );                        /* the side */
  CHECK_EQ( RAM[ AT_INFO + 10 ], 2 );
  CHECK_EQ( RAM[ AT_INFO + 11 ], 0x01 );
  CHECK( memcmp( RAM + AT_INFO + 12, "SAVE    ", 8 ) == 0 );
  CHECK_EQ( RAM[ AT_INFO + 11 + 18 ], 0x02 );
  CHECK_EQ( RAM[ AT_INFO + 12 + 18 ], 0x8e );

  /* No disk: error 1 */
  CHECK_EQ( machine( NULL, -1 ), 0 );
  CHECK_EQ( bios( 0xe32a, 0x00, awInfo, 1 ), 0x01 );
}

int main()
{
  static BYTE abyBios[ 0x2000 ];
  const char *pszBios = getenv( "FDS_BIOS" );

  if ( pszBios )
  {
    FILE *fp = fopen( pszBios, "rb" );
    if ( fp && fread( abyBios, 1, 0x2000, fp ) == 0x2000 )
      fds_bios = abyBios;
    if ( fp )
      fclose( fp );
  }
  fds_rand_seed( 20 );
  fds_rand_bytes( g_abyData, sizeof g_abyData );

  test_load();
  test_wrong_disk();
  test_damaged();
  test_write();
  test_count();
  test_info();

  free( ROM );
  ROM = NULL;
  if ( fds_bios )
    printf( "on the BIOS file: " );
  return unit_done();
}
