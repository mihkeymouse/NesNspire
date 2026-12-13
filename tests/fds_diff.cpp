// tests/fds_diff.cpp: the emulator's own Disk System BIOS ( src/mapper/InfoNES_Mapper_020_Bios.cpp ) against
// a real one. Every case of tests/fds/cases.h is run from the same machine state on both, for a number of
// seeds, and everything a game could see afterwards is compared: the registers and flags, all of the
// memory ( of the stack's page: what is above the stack pointer ), the picture and sprite memory, the PPU's
// address registers, the disk, and every write to a register of the PPU, the sound chip or the disk
// adapter, in order. What is not compared: the time a routine takes ( the emulator's are done at once ),
// and the writes of A to $4024 that a real BIOS makes with every byte it reads.
//
//   fds-diff BIOSFILE [-n seeds] [-s first seed] [-c text in the case's name] [-t] [-v]
// -t prints the table tests/unit/fds_bios_table.h has: the real BIOS' results for the first seeds.
#include <stddef.h>
#define main host_main
#include "host_main.cpp"
#undef main
#include "fds/machine.h"
#include "fds/cases.h"

static FdsOutcome g_mine, g_ref, g_again;

/*
 *  The machine as a game gets it from the BIOS. After a reset with a game running: everything. After
 *  power on: the registers, the zero page ( but $18-$1F, the rows of the BIOS' last letter, which is
 *  another shape in the emulator's ), $0100-$0103, $0300-$0302, the 32K of the game's memory, the colours
 *  and the PPU's registers. What a real BIOS' own screens leave in the rest of the memory, in the name
 *  tables, the pattern tables and the sprites is not in the emulator's, and the writes on the way are
 *  others. A disk that takes over by NMI: the registers, $00-$0F, $F9-$FF, $0100-$0103, the game's memory.
 */
static int fds_boot_compare( int nKind, const FdsOutcome *pMine, const FdsOutcome *pRef, int bVerbose )
{
  int nDiff = 0, nShow = bVerbose ? 400 : 12;

  if ( nKind == 2 )
    return fds_compare( pMine, pRef, nShow );
#define BOOT_FIELD( f, name ) \
  if ( pMine->f != pRef->f ) { ++nDiff; printf( "    %s: %02X, the reference %02X\n", name, (unsigned)pMine->f, (unsigned)pRef->f ); }
  BOOT_FIELD( wPc, "PC" )
  BOOT_FIELD( a, "A" )
  BOOT_FIELD( x, "X" )
  BOOT_FIELD( y, "Y" )
  BOOT_FIELD( p, "flags" )
  BOOT_FIELD( s, "S" )
  BOOT_FIELD( byPpuR0, "$2000" )
  BOOT_FIELD( byPpuR1, "$2001" )
  nDiff += fds_diff_bytes( "memory", 0x100, pMine->abyRam + 0x100, pRef->abyRam + 0x100, 4, nShow ) != 0;
  nDiff += fds_diff_bytes( "memory", 0x6000, pMine->abySram, pRef->abySram, 0x2000, nShow ) != 0;
  nDiff += fds_diff_bytes( "memory", 0x8000, pMine->abyDram, pRef->abyDram, 0x6000, nShow ) != 0;
  if ( nKind == 0 )
  {
    BOOT_FIELD( wPpuAddr, "the PPU's address" )
    BOOT_FIELD( wPpuTemp, "the PPU's other address" )
    BOOT_FIELD( byPpuLatch, "the PPU's first/second write" )
    nDiff += fds_diff_bytes( "memory", 0, pMine->abyRam, pRef->abyRam, 0x18, nShow ) != 0;
    nDiff += fds_diff_bytes( "memory", 0x20, pMine->abyRam + 0x20, pRef->abyRam + 0x20, 0xe0, nShow ) != 0;
    nDiff += fds_diff_bytes( "memory", 0x300, pMine->abyRam + 0x300, pRef->abyRam + 0x300, 3, nShow ) != 0;
    nDiff += fds_diff_bytes( "colours", 0x3f00, pMine->abyPpu + 0x3f00, pRef->abyPpu + 0x3f00, 0x20, nShow ) != 0;
    /* the letters' tiles: the first plane is all set in both */
    for ( int n = 0; n < 41 * 16; ++n )
      if ( !( n & 8 ) && pMine->abyPpu[ 0x1000 + n ] != pRef->abyPpu[ 0x1000 + n ] )
      {
        ++nDiff;
        printf( "    pattern table $%04X: %02X, the reference %02X\n", 0x1000 + n, pMine->abyPpu[ 0x1000 + n ], pRef->abyPpu[ 0x1000 + n ] );
        break;
      }
  }
  else
  {
    nDiff += fds_diff_bytes( "memory", 0, pMine->abyRam, pRef->abyRam, 0x10, nShow ) != 0;
    nDiff += fds_diff_bytes( "memory", 0xf9, pMine->abyRam + 0xf9, pRef->abyRam + 0xf9, 7, nShow ) != 0;
  }
#undef BOOT_FIELD
  return nDiff;
}

int main( int argc, char **argv )
{
  static BYTE abyBios[ 0x2000 ];
  const char *pszOnly = NULL;
  int nSeeds = 20, nFirst = 1, bTable = 0, bVerbose = 0, nBad = 0, nRuns = 0;
  FILE *fp;

  if ( argc < 2 )
  {
    fprintf( stderr, "usage: fds-diff BIOSFILE [-n seeds] [-s first seed] [-c name] [-t] [-v]\n" );
    return 2;
  }
  for ( int i = 2; i < argc; ++i )
  {
    if ( !strcmp( argv[ i ], "-n" ) && i + 1 < argc ) nSeeds = atoi( argv[ ++i ] );
    else if ( !strcmp( argv[ i ], "-s" ) && i + 1 < argc ) nFirst = atoi( argv[ ++i ] );
    else if ( !strcmp( argv[ i ], "-c" ) && i + 1 < argc ) pszOnly = argv[ ++i ];
    else if ( !strcmp( argv[ i ], "-t" ) ) bTable = 1;
    else if ( !strcmp( argv[ i ], "-v" ) ) bVerbose = 1;
  }
  fp = fopen( argv[ 1 ], "rb" );
  if ( !fp || fread( abyBios, 1, 0x2000, fp ) != 0x2000 )
  {
    fprintf( stderr, "fds-diff: %s is not a BIOS' 8K\n", argv[ 1 ] );
    return 2;
  }
  fclose( fp );

  for ( int nCase = 0; nCase < FDS_CASES; ++nCase )
  {
    const FdsCase *pCase = &fds_cases[ nCase ];
    int nCaseBad = 0;

    if ( pszOnly && !strstr( pCase->pszName, pszOnly ) )
      continue;
    for ( int nSeed = nFirst; nSeed < nFirst + nSeeds; ++nSeed )
    {
      fds_bios = NULL;
      fds_case_run( pCase, (unsigned)nSeed, &g_mine );
      fds_bios = abyBios;
      fds_case_run( pCase, (unsigned)nSeed, &g_ref );
      ++nRuns;

      if ( bTable )
      {
        printf( "  { %2d, %2d, 0x%02x, 0x%02x, 0x%02x, 0x%02x, 0x%02x, 0x%04x, 0x%08xu },   /* %s */\n", nCase, nSeed,
                g_ref.a, g_ref.x, g_ref.y, g_ref.p, g_ref.s, g_ref.wPc, fds_digest( &g_ref ), pCase->pszName );
      }
      if ( g_ref.nFrames < 0 || g_mine.nFrames < 0 || g_mine.byUnknown ||
           fds_digest( &g_mine ) != fds_digest( &g_ref ) )
      {
        if ( nCaseBad++ < ( bVerbose ? 100 : 2 ) )
        {
          printf( "%s, seed %d: DIFFERENT\n", pCase->pszName, nSeed );
          if ( g_ref.nFrames < 0 )
            printf( "    the reference did not come to an end ( PC $%04X )\n", g_ref.wPc );
          if ( g_mine.nFrames < 0 )
            printf( "    the emulator's did not come to an end ( PC $%04X )\n", g_mine.wPc );
          if ( g_mine.byUnknown )
            printf( "    a call to an address that is no routine of the emulator's\n" );
          fds_compare( &g_mine, &g_ref );
        }
      }
      else
      if ( bVerbose )
        printf( "%s, seed %d: the same ( A %02X X %02X Y %02X P %02X S %02X, %u register writes, %d frames, the reference %d )\n",
                pCase->pszName, nSeed, g_ref.a, g_ref.x, g_ref.y, g_ref.p, g_ref.s, g_ref.nWrites, g_mine.nFrames, g_ref.nFrames );

      /* The test itself: the same run twice gives the same */
      if ( nSeed == nFirst )
      {
        fds_bios = abyBios;
        fds_case_run( pCase, (unsigned)nSeed, &g_again );
        if ( fds_digest( &g_again ) != fds_digest( &g_ref ) || g_again.nFrames != g_ref.nFrames )
        {
          printf( "%s, seed %d: the reference run twice is not the same twice\n", pCase->pszName, nSeed );
          fds_compare( &g_again, &g_ref );
          ++nCaseBad;
        }
      }
    }
    if ( nCaseBad )
    {
      ++nBad;
      if ( !bTable )
        printf( "%s: %d of %d seeds differ\n", pCase->pszName, nCaseBad, nSeeds );
    }
  }
  /* Power on and reset */
  memcpy( fds_boot_text, abyBios + 0x0d37, sizeof fds_boot_text );
  for ( int nKind = 0; nKind < 3; ++nKind )
  {
    static const char *apszKind[] = { "power on: to the game by its reset vector", "power on: a disk that takes over by NMI", "reset with a game running" };
    int nCaseBad = 0;

    if ( pszOnly && !strstr( apszKind[ nKind ], pszOnly ) )
      continue;
    for ( int nSeed = nFirst; nSeed < nFirst + ( nSeeds < 8 ? nSeeds : 8 ); ++nSeed )
    {
      fds_bios = NULL;
      fds_boot_run( nKind, (unsigned)nSeed, &g_mine );
      fds_bios = abyBios;
      fds_boot_run( nKind, (unsigned)nSeed, &g_ref );
      ++nRuns;
      if ( getenv( "FDS_DUMP" ) )
      {
        FILE *fpDump = fopen( getenv( "FDS_DUMP" ), "wb" );
        fwrite( &g_ref, sizeof g_ref, 1, fpDump );
        fclose( fpDump );
      }
      if ( bVerbose )
      {
        printf( "reference: PC %04X A %02X X %02X Y %02X P %02X S %02X, %u writes\n", g_ref.wPc, g_ref.a, g_ref.x, g_ref.y, g_ref.p, g_ref.s, g_ref.nWrites );
        for ( int i = 0; i < 0x110; ++i )
          printf( "%02X%s", g_ref.abyRam[ i ], ( i & 31 ) == 31 ? "\n" : " " );
        printf( "\n" );
      }
      if ( g_ref.nFrames < 0 || g_mine.nFrames < 0 || fds_boot_compare( nKind, &g_mine, &g_ref, bVerbose ) )
      {
        if ( nCaseBad++ < 2 )
          printf( "%s, seed %d: DIFFERENT ( frames %d, the reference %d )\n", apszKind[ nKind ], nSeed, g_mine.nFrames, g_ref.nFrames );
      }
      else
      if ( bVerbose )
        printf( "%s, seed %d: the same ( %d frames, the reference %d )\n", apszKind[ nKind ], nSeed, g_mine.nFrames, g_ref.nFrames );
    }
    nBad += nCaseBad != 0;
  }

  free( ROM );
  ROM = NULL;
  if ( !bTable )
    printf( "fds-diff: %d runs, %d cases, %d differing\n", nRuns, FDS_CASES, nBad );
  return nBad ? 1 : 0;
}
