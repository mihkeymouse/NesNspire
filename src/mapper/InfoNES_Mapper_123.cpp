/*===================================================================*/
/*                                                                   */
/*           Mapper 123 (Kasheng H2288: scrambled MMC3)              */
/*                                                                   */
/*===================================================================*/

/* An MMC3 ( mapper 4's code ) whose eight bank registers are numbered
   in another order, and a register at $5800 that can put 16K or 32K of
   the ROM at $8000-$FFFF over whatever the MMC3 says. */

BYTE Map123_Reg;    /* $5800 */

/*-------------------------------------------------------------------*/
/*  Set the PRG banks                                                */
/*-------------------------------------------------------------------*/
void Map123_Sync()
{
  /* Bits 5, 2, 4, 0 are the 16K bank number; bit 1: its bit 0 is
     the address line instead ( 32K ) */
  const DWORD dwBank = ( Map123_Reg & 0x05 ) | ( ( Map123_Reg >> 3 ) & 0x02 ) | ( ( Map123_Reg >> 2 ) & 0x08 );
  const DWORD dwWide = ( Map123_Reg >> 1 ) & 1;

  if ( Map123_Reg & 0x40 )
  {
    Map120_Prg16K( 0, dwBank & ~dwWide );
    Map120_Prg16K( 1, dwBank | dwWide );
  }
  else
  {
    Map4_Set_CPU_Banks();
  }
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 123                                            */
/*-------------------------------------------------------------------*/
void Map123_Init()
{
  /* An MMC3, but: */
  Map4_Init();
  MapperInit = Map123_Init;
  MapperWrite = Map123_Write;
  MapperApu = Map123_Apu;

  Map123_Reg = 0;
}

/*-------------------------------------------------------------------*/
/*  Mapper 123 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map123_Write( WORD wAddr, BYTE byData )
{
  /* Which MMC3 register a number written to $8000 means */
  static const BYTE abyIndex[ 8 ] = { 0, 3, 1, 5, 6, 7, 2, 4 };

  if ( ( wAddr & 0xe001 ) == 0x8000 )
    byData = ( byData & 0xc0 ) | abyIndex[ byData & 0x07 ];

  Map4_Write( wAddr, byData );

  /* The MMC3 has just set its own banks */
  if ( wAddr < 0xa000 )
    Map123_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 123 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map123_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xf800 ) == 0x5800 )
  {
    Map123_Reg = byData;
    Map123_Sync();
  }
}
