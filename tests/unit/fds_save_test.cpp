// unit-sources: src/InfoNES.cpp src/InfoNES_pAPU.cpp src/K6502.cpp src/NES_Video.cpp
// unit-plain-sources: src/InfoNES_Mapper.cpp src/NES_State.cpp
// unit-flags: -Isrc -Itests -include tests/fds/rw_log.h
/* What a Disk System game wrote to its disk, kept in a file of its own ( NesDisk_SaveChanges /
   NesDisk_LoadChanges, src/NES_State.cpp ), and a disk game in a state file ( NesState_Save / Load ):
   the round trip of both, and every way a file is refused without the running game being touched ( no
   file, cut short, a byte spoiled, another disk's, not such a file at all ). The files are made in
   build/unit and removed. */
#include "unit.h"
#include <stddef.h>
#include <stdlib.h>
#define main host_main
#include "host_main.cpp"
#undef main
#include "fds/machine.h"
#include "fds/cases.h"
#include "NES_State.h"

#define SAVE_PATH   "build/unit/fds_save.sav"
#define OTHER_PATH  "build/unit/fds_save_other.sav"
#define STATE_PATH  "build/unit/fds_save.st"
#define ALL_SIDES   ( 2 * DISK_SIDE_BYTES )

static BYTE g_abyChanged[ ALL_SIDES ];
static BYTE g_abyFile[ 1 << 20 ];

static long file_size( const char *pszPath )
{
  FILE *fp = fopen( pszPath, "rb" );
  long n;
  if ( !fp )
    return -1;
  fseek( fp, 0, SEEK_END );
  n = ftell( fp );
  fclose( fp );
  return n;
}

static size_t file_read( const char *pszPath )
{
  FILE *fp = fopen( pszPath, "rb" );
  size_t n = 0;
  if ( fp )
  {
    n = fread( g_abyFile, 1, sizeof g_abyFile, fp );
    fclose( fp );
  }
  return n;
}

static void file_write( const char *pszPath, size_t n )
{
  FILE *fp = fopen( pszPath, "wb" );
  if ( fp )
  {
    fwrite( g_abyFile, 1, n, fp );
    fclose( fp );
  }
}

/* The test disk ( with its 16-byte header or without ), side A in, memory from a seed */
static void machine( int bHeader = 1, unsigned nSeed = 3 )
{
  fds_test_disk( bHeader );
  CHECK_EQ( fds_machine(), 0 );
  pad_fixed = 0;
  fds_state( nSeed );
}

static int disk_is_original()
{
  return memcmp( NesDisk_Data( 0 ), NesDisk_Original( 0 ), ALL_SIDES ) == 0;
}

/* What a game might write: a few bytes on side A, a run on side B, the last byte of side B */
static void change_disk()
{
  NesDisk_Data( 0 )[ 57 ] = 3;
  NesDisk_Data( 0 )[ 1000 ] ^= 0xff;
  memset( NesDisk_Data( 1 ) + 5000, 0x5a, 300 );
  NesDisk_Data( 1 )[ DISK_SIDE_BYTES - 1 ] = 0x77;
  NesDisk_SetChanged( 1 );
  memcpy( g_abyChanged, NesDisk_Data( 0 ), ALL_SIDES );
}

static void save_file()
{
  size_t n;

  remove( SAVE_PATH );
  /* nothing written to the disk: no file ( and one there before is removed ) */
  machine();
  CHECK_EQ( NesDisk_Changed(), 0 );
  CHECK_EQ( NesDisk_SaveChanges( SAVE_PATH ), 0 );
  CHECK_EQ( file_size( SAVE_PATH ), -1 );
  file_write( SAVE_PATH, 10 );
  CHECK_EQ( NesDisk_SaveChanges( SAVE_PATH ), 0 );
  CHECK_EQ( file_size( SAVE_PATH ), -1 );

  /* changes: a small file; the disk is no longer "changed" ( it is as the file has it ) */
  change_disk();
  CHECK_EQ( NesDisk_Changed(), 1 );
  CHECK_EQ( NesDisk_SaveChanges( SAVE_PATH ), 0 );
  CHECK_EQ( NesDisk_Changed(), 0 );
  CHECK( file_size( SAVE_PATH ) > 32 && file_size( SAVE_PATH ) < 4096 );
  /* the .fds file's own copy is as it was */
  CHECK_EQ( NesDisk_Original( 0 )[ 57 ], FDS_TEST_FILES_A );

  /* the next start: the disk as the .fds file has it, then the changes */
  machine();
  CHECK( disk_is_original() );
  CHECK_EQ( NesDisk_LoadChanges( SAVE_PATH ), 0 );
  CHECK( memcmp( NesDisk_Data( 0 ), g_abyChanged, ALL_SIDES ) == 0 );
  CHECK_EQ( NesDisk_Changed(), 0 );
  /* the same disk from a .fds file without the 16-byte header takes the same file */
  machine( 0 );
  CHECK_EQ( NesDisk_LoadChanges( SAVE_PATH ), 0 );
  CHECK( memcmp( NesDisk_Data( 0 ), g_abyChanged, ALL_SIDES ) == 0 );

  /* refused, the disk untouched: no file */
  machine();
  CHECK_EQ( NesDisk_LoadChanges( "build/unit/no-such-file.sav" ), -1 );
  CHECK( disk_is_original() );
  /* cut short anywhere */
  n = file_read( SAVE_PATH );
  CHECK( n > 32 );
  for ( size_t nCut = 0; nCut < n; nCut += ( nCut < 40 ? 1 : 7 ) )
  {
    file_write( OTHER_PATH, nCut );
    CHECK_EQ( NesDisk_LoadChanges( OTHER_PATH ), -1 );
  }
  CHECK( disk_is_original() );
  /* any byte spoiled ( the header's reserved words aside ) */
  for ( size_t i = 0; i < n; ++i )
  {
    if ( i >= 28 && i < 40 )
      continue;
    g_abyFile[ i ] ^= 0x01;
    file_write( OTHER_PATH, n );
    g_abyFile[ i ] ^= 0x01;
    if ( NesDisk_LoadChanges( OTHER_PATH ) != -1 )
    {
      CHECK( !"a save file with a byte spoiled was taken" );
      fprintf( stderr, "  ( byte %u of %u )\n", (unsigned)i, (unsigned)n );
      break;
    }
  }
  CHECK( disk_is_original() );
  /* a file longer than it says is still taken whole ( the bytes after it are not read ) */
  file_write( OTHER_PATH, n );
  CHECK_EQ( NesDisk_LoadChanges( OTHER_PATH ), 0 );
  CHECK( memcmp( NesDisk_Data( 0 ), g_abyChanged, ALL_SIDES ) == 0 );
  /* another disk's: a disk whose game has another name */
  machine();
  NesDisk_Original( 0 )[ 16 ] = 'X';
  CHECK_EQ( NesDisk_LoadChanges( SAVE_PATH ), -1 );
  NesDisk_Original( 0 )[ 16 ] = 'T';
  /* a disk with one side only */
  {
    BYTE *p = fds_image_begin( 1, 1 );
    static BYTE aby[ 16 ];
    p = fds_put_header( p, "TST", 0, 0, 0x20 );
    p = fds_put_count( p, 1 );
    fds_put_file( p, 0, 0x00, "FIRST", 0x6000, FDS_PRG, aby, sizeof aby );
    CHECK_EQ( fds_machine(), 0 );
    CHECK_EQ( NesDisk_LoadChanges( SAVE_PATH ), -1 );
    CHECK( memcmp( NesDisk_Data( 0 ), NesDisk_Original( 0 ), DISK_SIDE_BYTES ) == 0 );
  }
  /* not such a file: a battery save of a cartridge ( 8K ), a state file */
  machine();
  memset( g_abyFile, 0x42, 8192 );
  file_write( OTHER_PATH, 8192 );
  CHECK_EQ( NesDisk_LoadChanges( OTHER_PATH ), -1 );
  CHECK_EQ( NesState_Save( OTHER_PATH, NULL, 0 ), 0 );
  CHECK_EQ( NesDisk_LoadChanges( OTHER_PATH ), -1 );
  CHECK( disk_is_original() );

  /* a game that is no disk game has no disk to save */
  remove( OTHER_PATH );
}

/* A disk game's state: the disk, the 32K of RAM, the side in the drive ( and one being changed ), the
   adapter, back as they were when it was saved, whatever the running game did since */
static void state_file()
{
  static BYTE abySram[ 0x2000 ], abyDram[ 0x6000 ], abyRam[ 0x800 ];
  BYTE by4030, by4032;
  int nSideLater;

  remove( STATE_PATH );
  machine( 1, 11 );
  change_disk();
  NesDisk_SetChanged( 0 );
  /* the adapter: timer running, mirroring horizontal, the motor on; side B being put in */
  K6502_BusWrite( 0x4020, 0x34 );
  K6502_BusWrite( 0x4021, 0x12 );
  K6502_BusWrite( 0x4022, 0x03 );
  K6502_BusWrite( 0x4025, 0x2d );
  NesDisk_Insert( 1 );
  fds_frames( 3 );
  memcpy( abySram, SRAM, sizeof abySram );
  memcpy( abyDram, DRAM, sizeof abyDram );
  memcpy( abyRam, RAM, sizeof abyRam );
  CHECK_EQ( NesState_Save( STATE_PATH, NULL, 1234 ), 0 );
  /* what happens after it, for comparison */
  fds_frames( 100 );
  by4030 = K6502_BusRead( 0x4030 ) & 0x08;
  by4032 = K6502_BusRead( 0x4032 );
  nSideLater = NesDisk_Side();

  /* a fresh start of the same disk, something else done, then the state */
  machine( 1, 99 );
  K6502_BusWrite( 0x4025, 0x26 );
  NesDisk_Data( 0 )[ 2000 ] ^= 0x10;
  fds_frames( 10 );
  CHECK_EQ( NesState_Load( STATE_PATH ), 0 );
  CHECK( memcmp( NesDisk_Data( 0 ), g_abyChanged, ALL_SIDES ) == 0 );
  CHECK( memcmp( SRAM, abySram, sizeof abySram ) == 0 );
  CHECK( memcmp( DRAM, abyDram, sizeof abyDram ) == 0 );       /* ( the adapter's variables are in it too ) */
  CHECK( memcmp( RAM, abyRam, sizeof abyRam ) == 0 );
  CHECK_EQ( NesDisk_Side(), 1 );
  CHECK_EQ( NesDisk_Changed(), 1 );                           /* the disk is not what the save file has */
  CHECK( PPUBANK[ NAME_TABLE0 ] == PPUBANK[ NAME_TABLE1 ] );   /* horizontal again */
  fds_frames( 100 );
  CHECK_EQ( K6502_BusRead( 0x4030 ) & 0x08, by4030 );
  CHECK_EQ( K6502_BusRead( 0x4032 ), by4032 );
  CHECK_EQ( NesDisk_Side(), nSideLater );

  /* refused, the game untouched: cut short, a byte spoiled, another disk's */
  {
    size_t n = file_read( STATE_PATH );
    machine( 1, 99 );
    memcpy( abyDram, DRAM, sizeof abyDram );
    CHECK( n > 1000 );
    file_write( OTHER_PATH, n - 1 );
    CHECK_EQ( NesState_Load( OTHER_PATH ), -1 );
    file_write( OTHER_PATH, n / 2 );
    CHECK_EQ( NesState_Load( OTHER_PATH ), -1 );
    g_abyFile[ n - 10 ] ^= 0x40;
    file_write( OTHER_PATH, n );
    CHECK_EQ( NesState_Load( OTHER_PATH ), -1 );
    CHECK( disk_is_original() );
    CHECK( memcmp( DRAM, abyDram, sizeof abyDram ) == 0 );
    CHECK_EQ( NesDisk_Side(), 0 );
  }
  {
    BYTE *p = fds_image_begin( 2, 1 );
    static BYTE aby[ 16 ];
    p = fds_put_header( p, "OTH", 0, 0, 0x20 );
    p = fds_put_count( p, 1 );
    fds_put_file( p, 0, 0x00, "FIRST", 0x6000, FDS_PRG, aby, sizeof aby );
    CHECK_EQ( fds_machine(), 0 );
    CHECK_EQ( NesState_Load( STATE_PATH ), -1 );
    CHECK( memcmp( NesDisk_Data( 0 ), NesDisk_Original( 0 ), ALL_SIDES ) == 0 );
  }
  remove( STATE_PATH );
  remove( OTHER_PATH );
}

int main()
{
  save_file();
  state_file();
  remove( SAVE_PATH );
  free( ROM );
  ROM = NULL;
  return unit_done();
}
