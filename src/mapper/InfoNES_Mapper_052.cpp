/*===================================================================*/
/*                                                                   */
/*          Mapper 52 (Realtec 8213 and alike: MMC3 multicart)       */
/*                                                                   */
/*===================================================================*/

/* Multicarts of MMC3 games ( Mario Party 7-in-1 ): an MMC3 ( Map4_* ) and
   a latch at $6000-$7FFF, written through the MMC3's RAM enable, that
   places a game in the ROM: 128K or 256K of PRG and of CHR. Bit 7 closes
   the latch until reset; the RAM that is at the same addresses gets what
   is written afterwards. Of the board variants that the NES 2.0
   submapper tells apart ( 13, 14: pattern RAM beside the ROM ) only the
   plain one is done. */

BYTE Map52_Outer;

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 52                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map52_Init()
{
  Map4_Init();

  MapperInit = Map52_Init;
  MapperWrite = Map52_Write;
  MapperSram = Map52_Sram;

  Map52_Outer = 0;
  Map52_Sync();
}

/*-------------------------------------------------------------------*/
/*  Set the MMC3's banks inside the game's part of the ROM           */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map52_Sync()
{
  /* PRG in 8K banks: bit 3 takes A17 from bit 0 instead of the MMC3;
     bits 1 and 2 are A18 and A19 */
  DWORD dwPrgAnd = ( Map52_Outer & 0x08 ) ? 0x0f : 0x1f;
  DWORD dwPrgOr = ( ( Map52_Outer & 0x07 ) << 4 ) & ~dwPrgAnd;

  /* CHR in 1K banks: bit 6 takes A17 from bit 4 instead of the MMC3;
     bit 5 is A18, bit 2 A19 */
  DWORD dwChrAnd = ( Map52_Outer & 0x40 ) ? 0x7f : 0xff;
  DWORD dwChrOr = ( ( ( Map52_Outer & 0x30 ) << 3 ) | ( ( Map52_Outer & 0x04 ) << 7 ) ) & ~dwChrAnd;

  Map12_Mmc3_Prg( dwPrgAnd, dwPrgOr );
  Map12_Mmc3_Chr( dwChrAnd, dwChrOr, dwChrOr, dwChrOr );
}

/*-------------------------------------------------------------------*/
/*  Mapper 52 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map52_Write( WORD wAddr, BYTE byData )
{
  Map4_Write( wAddr, byData );

  /* $8000 and $8001 are the ones that set banks */
  if ( wAddr < 0xa000 )
    Map52_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 52 Write to SRAM Function                                 */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map52_Sram( WORD wAddr, BYTE byData )
{
  /* $A001 of the MMC3: bit 7 RAM on, bit 6 RAM read-only */
  if ( !( Map52_Outer & 0x80 ) && ( Map4_Regs[ 3 ] & 0xc0 ) == 0x80 )
  {
    Map52_Outer = byData;
    Map52_Sync();
  }
}
