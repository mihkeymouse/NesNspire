// unit-sources: src/InfoNES.cpp src/InfoNES_Mapper.cpp src/InfoNES_pAPU.cpp src/K6502.cpp src/NES_Video.cpp src/NES_State.cpp
// unit-flags: -Isrc -Itests
/* src/InfoNES_Mapper.h: a bank number from a game's register always lands inside the cartridge, for every size
   of cartridge, and the mask that stands for a division gives what the division gives. */
#include "unit.h"
#define main host_main
#include "host_main.cpp"   /* the PC harness: the core's callbacks */
#undef main
#include "InfoNES_Mapper.h"

int main()
{
  static BYTE rom[ 255 * 0x4000 ];
  static BYTE vrom[ 255 * 0x2000 ];
  ROM = rom;
  VROM = vrom;

  for ( int nPrg = 1; nPrg <= 255; ++nPrg )
  {
    int nChr = ( nPrg * 7 ) % 256;   /* every size of pictures too, 0 ( pattern RAM ) among them */
    memset( &NesHeader, 0, sizeof NesHeader );
    NesHeader.byRomSize = (BYTE)nPrg;
    NesHeader.byVRomSize = (BYTE)nChr;
    InfoNES_SetupBanks();

    const DWORD dwPrg = (DWORD)nPrg * 2;
    const DWORD dwChr = nChr ? (DWORD)nChr * 8 : 8;
    CHECK_EQ( ROM_8K_Banks, dwPrg );
    CHECK_EQ( VROM_1K_Banks, dwChr );
    const bool bPrgPow2 = ( dwPrg & ( dwPrg - 1 ) ) == 0;
    const bool bChrPow2 = ( dwChr & ( dwChr - 1 ) ) == 0;
    const BYTE *pbyChr = nChr ? vrom : PPURAM;

    int nOutside = 0, nWrap = 0, nPage = 0;
    for ( DWORD dw = 0; dw < 2100; ++dw )
    {
      /* inside the cartridge, on a bank's first byte */
      const BYTE *p = ROMPAGE( dw );
      if ( p < rom || p >= rom + dwPrg * 0x2000 || ( ( p - rom ) & 0x1fff ) )
        ++nOutside;
      p = VROMPAGE( dw );
      if ( p < pbyChr || p >= pbyChr + dwChr * 0x400 || ( ( p - pbyChr ) & 0x3ff ) )
        ++nOutside;
      /* the wrap is the division's remainder, for every size */
      if ( InfoNES_RomWrap( dw ) != dw % dwPrg || InfoNES_VromWrap( dw ) != dw % dwChr )
        ++nWrap;
      /* a size that is a power of two: the page is the remainder's too */
      if ( bPrgPow2 && ROMPAGE( dw ) != rom + ( dw % dwPrg ) * 0x2000 )
        ++nPage;
      if ( bChrPow2 && VROMPAGE( dw ) != pbyChr + ( dw % dwChr ) * 0x400 )
        ++nPage;
    }
    CHECK_EQ( nOutside, 0 );
    CHECK_EQ( nWrap, 0 );
    CHECK_EQ( nPage, 0 );

    /* the last banks, as every mapper's reset asks for them */
    CHECK( ROMLASTPAGE( 0 ) == rom + ( dwPrg - 1 ) * 0x2000 );
    CHECK( ROMLASTPAGE( 1 ) == rom + ( dwPrg - 2 ) * 0x2000 );
  }

  /* Pattern RAM pages: 32 of them, the first 8 in PPURAM's pattern tables, never in its name tables */
  for ( DWORD dw = 0; dw < 300; ++dw )
  {
    const BYTE *p = CRAMPAGE( dw );
    const bool bLow = p >= PPURAM && p + 0x400 <= PPURAM + 0x2000;
    const bool bExt = p >= CRAM_Ext && p + 0x400 <= CRAM_Ext + CRAM_EXT_SIZE;
    CHECK( bLow || bExt );
  }

  ROM = NULL;
  VROM = NULL;
  return unit_done();
}
