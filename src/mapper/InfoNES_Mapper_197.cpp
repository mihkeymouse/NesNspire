/*===================================================================*/
/*                                                                   */
/*          Mapper 197 (MMC3 wired for 512K of pattern ROM)          */
/*                                                                   */
/*===================================================================*/

/* An MMC3 whose pattern bank numbers count 2K instead of 1K: the ROM's
   lowest switched address line is the PPU's own, and the MMC3 is shown
   the PPU's address lines shifted, so that only four of its six pattern
   registers are ever looked at. Hacks of games made for mappers 90 and
   91: Super Fighter III, Mortal Kombat III Special.

   Which registers, by the wiring ( a NES 2.0 header's submapper; the
   numbers are the 1K places of a plain MMC3 ):
     0, 3 : places 0, 1, 4, 5  ( register 0 as 4K, registers 2 and 3 )
     1    : places 2, 3, 6, 7  ( register 1 as 4K, registers 4 and 5 )
     2    : places 0, 3, 4, 7  ( registers 0, 1, 2 and 5 )
   Submapper 3 ( 1995 Super 2-in-1 ) has a register at $6000-$7FFF that
   is written when the MMC3's RAM is enabled and writable: bit 3 splits
   the program into two halves of 128K, bit 0 says which one.

   The MMC3 is Map4's. */

BYTE Map197_Outer;   /* submapper 3's register */

/*-------------------------------------------------------------------*/
/*  Set the banks, after Map4 has set its own                        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map197_Sync()
{
  static const BYTE abyPlace[ 3 ][ 4 ] = { { 0, 1, 4, 5 }, { 2, 3, 6, 7 }, { 0, 3, 4, 7 } };
  const BYTE *pbyPlace = abyPlace[ ( MapperSub == 1 || MapperSub == 2 ) ? MapperSub : 0 ];
  DWORD adwBank[ 8 ];

  Map192_Mmc3_Chr( adwBank );
  for ( int nPage = 0; nPage < 8; ++nPage )
    PPUBANK[ nPage ] = VROMPAGE( ( adwBank[ pbyPlace[ nPage >> 1 ] ] << 1 ) | ( nPage & 1 ) );
  InfoNES_SetupChr();

  if ( MapperSub == 3 )
  {
    /* 256K as the MMC3 has it, or 128K and the register's bit above */
    const DWORD dwAnd = ( Map197_Outer & 8 ) ? 0x0f : 0x1f;
    const DWORD dwOr = ( Map197_Outer & 8 ) ? ( ( Map197_Outer & 1 ) << 4 ) : 0;
    const DWORD dwLow = Map4_Prg_Swap() ? 0x3e : Map4_Prg0;
    const DWORD dwMid = Map4_Prg_Swap() ? Map4_Prg0 : 0x3e;

    ROMBANK0 = ROMPAGE( ( dwLow & dwAnd ) | dwOr );
    ROMBANK1 = ROMPAGE( ( Map4_Prg1 & dwAnd ) | dwOr );
    ROMBANK2 = ROMPAGE( ( dwMid & dwAnd ) | dwOr );
    ROMBANK3 = ROMPAGE( ( 0x3f & dwAnd ) | dwOr );
  }
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 197                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map197_Init()
{
  Map4_Init();
  MapperInit = Map197_Init;
  MapperWrite = Map197_Write;
  if ( MapperSub == 3 )
    MapperSram = Map197_Sram;

  Map197_Outer = 0;
  Map197_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 197 Write Function                                        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map197_Write( WORD wAddr, BYTE byData )
{
  Map4_Write( wAddr, byData );

  /* $8000 and $8001 are what moves banks */
  if ( wAddr < 0xa000 )
    Map197_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 197 Write to SRAM Function ( submapper 3 )                */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map197_Sram( WORD wAddr, BYTE byData )
{
  /* $A001: bit 7 enables the RAM, bit 6 protects it */
  if ( ( Map4_Regs[ 3 ] & 0xc0 ) == 0x80 )
  {
    Map197_Outer = byData;
    Map197_Sync();
  }
}
