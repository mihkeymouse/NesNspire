// tests/fds_diff.cpp: the emulator's own Disk System BIOS ( src/mapper/InfoNES_Mapper_020_Bios.cpp ) against
// a real one. Every case of tests/fds/cases.h is run from the same machine state on both, for a number of
// seeds, and everything a game could see afterwards is compared: the registers and flags, all of the
// memory ( of the stack's page: what is above the stack pointer ), the picture and sprite memory, the PPU's
// address registers, the disk, and every write to a register of the PPU, the sound chip or the disk
// adapter, in order. What is not compared: the time a routine takes ( the emulator's are done at once ),
// and the writes of A to $4024 that a real BIOS makes with every byte it reads.
//
//   fds-diff BIOSFILE [-n seeds] [-s first seed] [-c text in the case's name] [-t] [-v]
// -t prints the file tests/unit/fds_bios_table.h: the real BIOS' results for the seeds run ( registers, and a
//    digest of the rest ), which tests/unit/fds_bios_test.cpp holds the emulator's BIOS to without a BIOS file:
//      build/host/fds-diff BIOSFILE -t -n 3 > tests/unit/fds_bios_table.h
//    ( again whenever tests/fds/cases.h or machine.h change what a case does )
#include <stddef.h>
#define main host_main
#include "host_main.cpp"
#undef main
#include "fds/machine.h"
#include "fds/cases.h"

static FdsOutcome g_mine, g_ref, g_again;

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

  if ( bTable )
    printf( "/* tests/unit/fds_bios_table.h: what a real Disk System BIOS gave in the cases of tests/fds/cases.h\n"
            "   ( case: its number there, or -1 - n for fds_boot_kinds[ n ] ), from the seeds given. Made by\n"
            "   build/host/fds-diff BIOSFILE -t -n %d ( tests/fds_diff.cpp ): the registers after the call,\n"
            "   the place it ended at, and fds_digest() of everything else compared. Results, no BIOS code. */\n"
            "struct FdsBiosRow { int nCase, nSeed; unsigned char a, x, y, p, s; unsigned short wPc; unsigned nDigest; };\n"
            "static const FdsBiosRow fds_bios_table[] =\n{\n", nSeeds );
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
    const char *const *apszKind = fds_boot_kinds;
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
      if ( bVerbose )
      {
        printf( "reference: PC %04X A %02X X %02X Y %02X P %02X S %02X, %u writes\n", g_ref.wPc, g_ref.a, g_ref.x, g_ref.y, g_ref.p, g_ref.s, g_ref.nWrites );
        for ( int i = 0; i < 0x110; ++i )
          printf( "%02X%s", g_ref.abyRam[ i ], ( i & 31 ) == 31 ? "\n" : " " );
        printf( "\n" );
      }
      fds_boot_mask( nKind, &g_mine );
      fds_boot_mask( nKind, &g_ref );
      if ( bTable )
        printf( "  { %2d, %2d, 0x%02x, 0x%02x, 0x%02x, 0x%02x, 0x%02x, 0x%04x, 0x%08xu },   /* %s */\n", -1 - nKind, nSeed,
                g_ref.a, g_ref.x, g_ref.y, g_ref.p, g_ref.s, g_ref.wPc, fds_digest( &g_ref ), apszKind[ nKind ] );
      if ( g_ref.nFrames < 0 || g_mine.nFrames < 0 || fds_compare( &g_mine, &g_ref, bVerbose ? 400 : 12 ) )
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
  if ( bTable )
    printf( "};\n" );
  if ( !bTable )
    printf( "fds-diff: %d runs, %d cases, %d differing\n", nRuns, FDS_CASES, nBad );
  return nBad ? 1 : 0;
}
