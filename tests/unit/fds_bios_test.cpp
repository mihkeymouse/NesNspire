// unit-sources: src/InfoNES.cpp src/InfoNES_Mapper.cpp src/InfoNES_pAPU.cpp src/K6502.cpp src/NES_Video.cpp src/NES_State.cpp
// unit-flags: -Isrc -Itests -include tests/fds/rw_log.h
/* The emulator's own Disk System BIOS ( src/mapper/InfoNES_Mapper_020_Bios.cpp ) against results a real BIOS
   gave, written down in tests/unit/fds_bios_table.h: every case of tests/fds/cases.h ( the screen, picture
   memory, pad, delay and disk routines, the pieces of the disk routines games call themselves ) and the three
   ways a game is started, from the seeds in the table. The registers after the call must be the real BIOS',
   and so must the digest of everything else tests/fds_diff.cpp compares ( all of the memory, the picture and
   sprite memory, the PPU's registers, the disk, the side in the drive, every write to a register in order ).
   No BIOS file is needed: tests/fds_diff.sh compares with a real one directly, for many more seeds, when
   there is one. */
#include "unit.h"
#include <stddef.h>
#define main host_main
#include "host_main.cpp"
#undef main
#include "fds/machine.h"
#include "fds/cases.h"
#include "fds_bios_table.h"

static FdsOutcome g_out;

int main()
{
  int nRows = (int)( sizeof fds_bios_table / sizeof fds_bios_table[ 0 ] ), nCases = 0, nBoots = 0;

  fds_bios = NULL;            /* the emulator's own */
  for ( int i = 0; i < nRows; ++i )
  {
    const FdsBiosRow *r = &fds_bios_table[ i ];
    const char *pszName;
    int bad = unit_failed;

    if ( r->nCase >= 0 )
    {
      CHECK( r->nCase < FDS_CASES );
      if ( r->nCase >= FDS_CASES )
        continue;
      pszName = fds_cases[ r->nCase ].pszName;
      fds_case_run( &fds_cases[ r->nCase ], (unsigned)r->nSeed, &g_out );
      ++nCases;
    }
    else
    {
      int nKind = -1 - r->nCase;
      CHECK( nKind < 3 );
      if ( nKind >= 3 )
        continue;
      pszName = fds_boot_kinds[ nKind ];
      fds_boot_run( nKind, (unsigned)r->nSeed, &g_out );
      fds_boot_mask( nKind, &g_out );
      ++nBoots;
    }
    CHECK( g_out.nFrames >= 0 );                       /* it came to its end */
    CHECK_EQ( g_out.byUnknown, 0 );                    /* no call to an address the emulator does not know */
    CHECK_EQ( g_out.wPc, r->wPc );
    CHECK_EQ( g_out.a, r->a );
    CHECK_EQ( g_out.x, r->x );
    CHECK_EQ( g_out.y, r->y );
    CHECK_EQ( g_out.p, r->p );
    CHECK_EQ( g_out.s, r->s );
    CHECK_EQ( fds_digest( &g_out ), r->nDigest );
    if ( unit_failed != bad )
      fprintf( stderr, "  ( that was \"%s\", seed %d )\n", pszName, r->nSeed );
  }
  /* the clock marks the time cases use measure what they should: loops of known length */
  for ( int nCase = 0; nCase < FDS_CASES; ++nCase )
  {
    if ( !strcmp( fds_cases[ nCase ].pszName, "clocks: the marks on a loop of 505" ) )
    {
      fds_case_run( &fds_cases[ nCase ], 1, &g_out );
      CHECK_EQ( g_out.nMarkClocks, FDS_CLOCKS_LOOP );
      ++nCases;
    }
    if ( !strcmp( fds_cases[ nCase ].pszName, "clocks: the marks on loops over five frames" ) )
    {
      fds_case_run( &fds_cases[ nCase ], 2, &g_out );
      CHECK_EQ( g_out.nMarkClocks, FDS_CLOCKS_LOOPS );
      ++nCases;
    }
  }
  CHECK( nCases >= FDS_CASES + 2 );
  nCases -= 2;
  /* every case and every way to start is in the table */
  CHECK( nCases >= FDS_CASES );
  CHECK( nBoots >= 3 );
  return unit_done();
}
