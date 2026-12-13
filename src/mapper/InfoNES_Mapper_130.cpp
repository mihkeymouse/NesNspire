/*===================================================================*/
/*                                                                   */
/*             Mapper 130 (7-in-1 NS03, "BMC-12-IN-1")               */
/*                                                                   */
/*===================================================================*/

/* The number the NESdev wiki files under NES 2.0 mapper 331. Three
   registers: $A000 and $C000 each a 4K VROM bank ( bits 3-7 ) for one
   pattern table and a 16K PRG bank ( bits 0-2 ), $E000 the 128K of
   both ROMs the game is in, the mirroring, and 32K instead of 16K PRG
   banks.
   Approximate: the board uses the PRG bank of $A000 while the picture
   is drawn from the left pattern table and that of $C000 while from the
   right one. Here it is always $A000's ( the wiki's advice to programs
   is to write the same number to both ). */

BYTE Map130_Regs[ 3 ];

/*-------------------------------------------------------------------*/
/*  Set the banks                                                    */
/*-------------------------------------------------------------------*/
void Map130_Sync()
{
  const DWORD dwOuter = Map130_Regs[ 2 ] & 0x03;
  const DWORD dwInner = Map130_Regs[ 0 ] & 0x07;
  const DWORD dwWide = ( Map130_Regs[ 2 ] >> 3 ) & 1;

  /* 32K, or 16K with the outer bank's last 16K at $C000 */
  Map120_Prg16K( 0, ( dwOuter << 3 ) | ( dwInner & ~dwWide ) );
  Map120_Prg16K( 1, ( dwOuter << 3 ) | ( dwWide ? ( dwInner | 1 ) : 7 ) );

  for ( int n = 0; n < 8; ++n )
    Map120_Chr1K( n, ( dwOuter << 7 ) | ( ( Map130_Regs[ n >> 2 ] >> 3 ) << 2 ) | ( n & 3 ) );
  InfoNES_SetupChr();

  InfoNES_Mirroring( ( Map130_Regs[ 2 ] & 0x04 ) ? 0 : 1 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 130                                            */
/*-------------------------------------------------------------------*/
void Map130_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map130_Init;
  MapperWrite = Map130_Write;

  Map130_Regs[ 0 ] = Map130_Regs[ 1 ] = Map130_Regs[ 2 ] = 0;
  Map130_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 130 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map130_Write( WORD wAddr, BYTE byData )
{
  if ( wAddr < 0xa000 )
    return;

  Map130_Regs[ ( wAddr >> 13 ) - 5 ] = byData;
  Map130_Sync();
}
