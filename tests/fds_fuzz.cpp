// tests/fds_fuzz.cpp: random calls into the Disk System BIOS' 8K ( $E000-$FFFF ), built with the address and
// undefined behaviour sanitizers ( tests/fds_fuzz.sh ). Each run: a disk ( whole, damaged in one of the ways
// of tests/fds/cases.h, or with random bytes changed ), any side or none in the drive, the machine's memory
// and registers random, the game's interrupt vectors anywhere, and a JSR to an address of the 8K: one of the
// routines', one beside a routine's, or any; then some frames of whatever comes of it, with the adapter's
// registers written at random meanwhile. Nothing may crash the emulator or keep it from coming back: the
// machine in it may hang as it likes.
//
//   fds-fuzz [runs] [first seed]
#include <stddef.h>
#define main host_main
#include "host_main.cpp"
#undef main
#include "fds/machine.h"
#include "fds/cases.h"

static const unsigned g_awRoutine[] =
{
  0xe149, 0xe153, 0xe161, 0xe16b, 0xe171, 0xe178, 0xe17e, 0xe185, 0xe18b, 0xe1b2, 0xe1c7, 0xe1f8, 0xe237, 0xe239,
  0xe2b7, 0xe2bb, 0xe301, 0xe305, 0xe32a, 0xe3e7, 0xe3ea, 0xe445, 0xe484, 0xe492, 0xe4a0, 0xe4da, 0xe4f9, 0xe506,
  0xe5b5, 0xe64d, 0xe685, 0xe68f, 0xe6b0, 0xe6e3, 0xe706, 0xe729, 0xe778, 0xe77c, 0xe77f, 0xe781, 0xe794, 0xe7a3,
  0xe7a7, 0xe7ad, 0xe7bb, 0xe844, 0xe86a, 0xe8b3, 0xe8d2, 0xe8e1, 0xe94f, 0xe97d, 0xe997, 0xe9b1, 0xe9c8, 0xe9d3,
  0xe9eb, 0xea0d, 0xea1a, 0xea1f, 0xea36, 0xea4c, 0xea68, 0xea84, 0xead2, 0xeaea, 0xeafd, 0xeb13, 0xebaf, 0xec22,
  0xee24, 0xee30, 0xfafa, 0xfb11,
};

int main( int argc, char **argv )
{
  int nRuns = argc > 1 ? atoi( argv[ 1 ] ) : 2000;
  unsigned nFirst = argc > 2 ? (unsigned)atoi( argv[ 2 ] ) : 1;
  int nEnded = 0, nRefused = 0, nUnknown = 0;

  for ( int nRun = 0; nRun < nRuns; ++nRun )
  {
    unsigned nSeed = nFirst + (unsigned)nRun;
    static void ( *const apDisk[] )() = { NULL, NULL, NULL, disk_cut_in_file, disk_wrong_block, disk_no_count, disk_file_past_end, disk_nearly_full };
    void ( *pDisk )();
    FdsCall call;
    unsigned wTarget, nKind;

    /* the disk */
    fds_rand_seed( nSeed );
    pDisk = apDisk[ fds_rand() % 8 ];
    if ( pDisk )
      pDisk();
    else
      fds_test_disk( (int)( fds_rand() & 1 ) );
    nKind = fds_rand() % 4;
    if ( nKind == 0 )
      for ( unsigned n = fds_rand() % 40; n; --n )
        fds_image[ fds_rand() % ( nKind + 6000 ) ] = (BYTE)fds_rand();        /* among the first files */
    else
    if ( nKind == 1 )
      for ( unsigned n = fds_rand() % 400; n; --n )
        fds_image[ fds_rand() % fds_image_size ] = (BYTE)fds_rand();         /* anywhere */
    if ( fds_machine() != 0 )
    {
      ++nRefused;
      continue;
    }
    if ( fds_rand() % 4 == 0 )
      NesDisk_AutoSide( 1 );
    nKind = fds_rand() % 6;
    if ( nKind < 2 )
    {
      NesDisk_Insert( nKind == 0 ? -1 : 1 );
      PC = FDS_IDLE_AT;
      fds_poke( FDS_IDLE_AT, 0x4c );
      fds_poke( FDS_IDLE_AT + 1, (BYTE)FDS_IDLE_AT );
      fds_poke( FDS_IDLE_AT + 2, (BYTE)( FDS_IDLE_AT >> 8 ) );
      fds_frames( (int)( fds_rand() % 80 ) );
    }

    /* the machine */
    pad_fixed = (long)( fds_rand() & 0xffff );
    fds_state( nSeed ^ 0x13572468, (int)( fds_rand() & 1 ) );
    if ( fds_rand() & 1 )
      for ( unsigned w = 0xdff6; w < 0xe000; ++w )
        fds_poke( w, (BYTE)fds_rand() );
    RAM[ 0x100 ] = (BYTE)fds_rand();
    RAM[ 0x101 ] = (BYTE)fds_rand();
    if ( fds_rand() & 1 )
      for ( unsigned n = 0; n < 16; n += 2 )
      {
        /* pointers into the game's memory, as a game has them */
        RAM[ n ] = (BYTE)fds_rand();
        RAM[ n + 1 ] = (BYTE)( 0x60 + fds_rand() % 0x70 );
      }
    for ( unsigned n = fds_rand() % 6; n; --n )
      K6502_BusWrite( (WORD)( 0x4020 + fds_rand() % 7 ), (BYTE)fds_rand() );

    /* the call */
    memset( &call, 0, sizeof call );
    call.a = (BYTE)fds_rand();
    call.x = (BYTE)fds_rand();
    call.y = (BYTE)fds_rand();
    call.p = (BYTE)fds_rand();
    call.s = (BYTE)fds_rand();
    nKind = fds_rand() % 4;
    wTarget = g_awRoutine[ fds_rand() % ( sizeof g_awRoutine / sizeof g_awRoutine[ 0 ] ) ];
    if ( nKind == 1 )
      wTarget += fds_rand() % 7 - 3;
    else
    if ( nKind == 2 )
      wTarget = 0xe000 + fds_rand() % 0x2000;
    fds_emit_jsr( &call, wTarget );
    for ( unsigned n = fds_rand() % 6; n; --n )
      fds_emit( &call, (BYTE)fds_rand() );
    if ( fds_rand() & 1 )
    {
      /* and a second one behind it */
      fds_emit_lda( &call, (BYTE)fds_rand() );
      fds_emit_jsr( &call, g_awRoutine[ fds_rand() % ( sizeof g_awRoutine / sizeof g_awRoutine[ 0 ] ) ] );
    }
    fds_emit_done( &call );

    if ( fds_call( &call, 12 ) >= 0 )
      ++nEnded;
    for ( unsigned n = fds_rand() % 8; n; --n )
    {
      /* the adapter's registers under whatever runs now */
      K6502_BusWrite( (WORD)( 0x4020 + fds_rand() % 7 ), (BYTE)fds_rand() );
      K6502_BusRead( (WORD)( 0x4030 + fds_rand() % 4 ) );
      if ( fds_rand() % 8 == 0 )
        NesDisk_Insert( (int)( fds_rand() % 3 ) - 1 );
      fds_frames( 3 );
    }
    nUnknown += NesDisk_UnknownCalls( NULL ) != 0;
  }
  free( ROM );
  ROM = NULL;
  printf( "fds-fuzz: %d runs ( %d came back to the test's code, %d met an address that is no routine, %d disks not taken ), 0 crashing\n",
          nRuns, nEnded, nUnknown, nRefused );
  return 0;
}
