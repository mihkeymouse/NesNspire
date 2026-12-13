/*===================================================================*/
/*                                                                   */
/*          Mapper 165 (MMC3 with the MMC2's pattern latches)        */
/*                                                                   */
/*===================================================================*/

/* The board of an unlicensed Fire Emblem. Program banks, mirroring and
   the scanline counter are the MMC3's ( Map4 ); the pattern memory is
   switched 4K at a time, as the MMC2 does it: $0000-$0FFF is the bank of
   R0 or of R1, $1000-$1FFF that of R2 or of R4, and which of the two
   depends on whether tile $FD or tile $FE of that pattern table was
   fetched last. The registers hold 1K numbers ( bank = register / 4 );
   bank 0 is 4K of RAM, every other one VROM.

   The core tells the mapper of the background's $FD and $FE tiles only
   ( as for mappers 9 and 10 ): not of the sprites', and not of what the
   game reads through $2007, which is how this game sets a latch by hand.
   For the last, the address register is looked at once a scanline while
   the PPU is not drawing: it is on the PPU's address lines then, where
   the board sees it. A latch address that is set and left again within
   the same scanline is missed. */

/* ( Map4's functions are called where they are: at -O3 the compiler would
     copy them into this file's ) */
void Map4_Init() __attribute__((noinline));
void Map4_Write( WORD wAddr, BYTE byData ) __attribute__((noinline));
void Map4_HSync() __attribute__((noinline));

BYTE Map165_Latch[ 2 ];   /* per pattern table: 0 after tile $FD, 1 after tile $FE */

/*-------------------------------------------------------------------*/
/*  Set the pattern banks                                            */
/*-------------------------------------------------------------------*/
__attribute__((noinline)) void Map165_Sync()
{
  /* R0, R1, R2, R4 as Map4 keeps them */
  const DWORD adwBank[ 2 ] =
  {
    ( Map165_Latch[ 0 ] ? Map4_Chr23 : Map4_Chr01 ) >> 2,
    ( Map165_Latch[ 1 ] ? Map4_Chr6 : Map4_Chr4 ) >> 2
  };

  /* ( a loop, not eight copies of its body ) */
#pragma GCC unroll 1
  for ( int nPage = 0; nPage < 8; ++nPage )
  {
    const DWORD dwBank = adwBank[ nPage >> 2 ];
    PPUBANK[ nPage ] = dwBank ? VROMPAGE( ( dwBank << 2 ) | ( nPage & 3 ) ) : CRAMPAGE( nPage & 3 );
  }

  /* $2007 writes go to the RAM, not into the VROM */
  byVramWriteEnable = !adwBank[ 0 ] || !adwBank[ 1 ];
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 165                                            */
/*-------------------------------------------------------------------*/
void Map165_Init()
{
  Map4_Init();
  MapperInit = Map165_Init;
  MapperWrite = Map165_Write;
  MapperHSync = Map165_HSync;
  MapperPPU = Map165_PPU;

  Map165_Latch[ 0 ] = Map165_Latch[ 1 ] = 0;
  Map165_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 165 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map165_Write( WORD wAddr, BYTE byData )
{
  /* ( a background row looked up under the registers as they were is no longer good: InfoNES.cpp, BgRow ) */
  ++BgGen;

  Map4_Write( wAddr, byData );

  /* Map4 has put the MMC3's eight banks in place */
  if ( wAddr < 0xa000 )
    Map165_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 165 PPU Function                                          */
/*-------------------------------------------------------------------*/
__attribute__((noinline)) void Map165_PPU( WORD wAddr )
{
  const WORD wTile = wAddr & 0x2ff0;

  if ( wTile == 0x0fd0 || wTile == 0x0fe0 )
  {
    const BYTE byLatch = ( wTile == 0x0fe0 );
    const int nTable = ( wAddr >> 12 ) & 1;

    if ( Map165_Latch[ nTable ] != byLatch )
    {
      Map165_Latch[ nTable ] = byLatch;
      Map165_Sync();
    }
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 165 H-Sync Function                                       */
/*-------------------------------------------------------------------*/
void Map165_HSync()
{
  if ( PPU_Scanline > 239 || !( PPU_R1 & ( R1_SHOW_SCR | R1_SHOW_SP ) ) )
    Map165_PPU( PPU_Addr );

  Map4_HSync();
}
