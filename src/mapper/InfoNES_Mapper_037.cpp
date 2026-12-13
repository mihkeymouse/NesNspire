/*===================================================================*/
/*                                                                   */
/*   Mapper 37 (Super Mario Bros. + Tetris + Nintendo World Cup)     */
/*                                                                   */
/*===================================================================*/

/* Nintendo's European three-game cartridge: an MMC3 ( Map4_* ) and, where
   its RAM would be, a 3-bit latch at $6000-$7FFF that gives each game its
   part of the ROM: 64K of PRG at 0 ( 0-2 ) or at 64K ( 3 ), 128K at 128K
   ( 4-6 ) or its upper 64K ( 7 ); the first or the second 128K of CHR
   ( bit 2 ). The MMC3 has to have its RAM enabled and writable for a
   write to reach the latch. */

BYTE Map37_Outer;

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 37                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map37_Init()
{
  Map4_Init();

  MapperInit = Map37_Init;
  MapperWrite = Map37_Write;
  MapperSram = Map37_Sram;

  Map37_Outer = 0;
  Map37_Sync();
}

/*-------------------------------------------------------------------*/
/*  Set the MMC3's banks inside the game's part of the ROM           */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map37_Sync()
{
  /* In 8K banks: PRG A17 is bit 2 of the latch; A16 is the MMC3's where
     bit 2 lets it through, and is high when bits 0 and 1 both are */
  DWORD dwAnd = 0x07;
  DWORD dwOr = ( Map37_Outer & 0x04 ) << 2;
  DWORD dwChr = ( Map37_Outer & 0x04 ) << 5;

  if ( ( Map37_Outer & 0x03 ) == 0x03 )
    dwOr |= 0x08;
  else if ( Map37_Outer & 0x04 )
    dwAnd = 0x0f;

  Map12_Mmc3_Prg( dwAnd, dwOr );
  Map12_Mmc3_Chr( 0x7f, dwChr, dwChr, dwChr );
}

/*-------------------------------------------------------------------*/
/*  Mapper 37 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map37_Write( WORD wAddr, BYTE byData )
{
  Map4_Write( wAddr, byData );

  /* $8000 and $8001 are the ones that set banks */
  if ( wAddr < 0xa000 )
    Map37_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 37 Write to SRAM Function                                 */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map37_Sram( WORD wAddr, BYTE byData )
{
  /* $A001 of the MMC3: bit 7 RAM on, bit 6 RAM read-only */
  if ( ( Map4_Regs[ 3 ] & 0xc0 ) == 0x80 )
  {
    Map37_Outer = byData & 0x07;
    Map37_Sync();
  }
}
