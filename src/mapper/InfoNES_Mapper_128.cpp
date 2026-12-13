/*===================================================================*/
/*                                                                   */
/*               Mapper 128 (T-262 multicarts)                       */
/*                                                                   */
/*===================================================================*/

/* The number the NESdev wiki files under NES 2.0 mapper 265. A write
   anywhere in $8000-$FFFF is kept twice: the address it went to picks
   the game ( 128K outer bank, kind of board, mirroring ) until its bit
   13 locks that, the value is the game's own 16K bank. 8K of CHR RAM. */

WORD Map128_Addr;
BYTE Map128_Data;

/*-------------------------------------------------------------------*/
/*  Set the banks                                                    */
/*-------------------------------------------------------------------*/
void Map128_Sync()
{
  /* Address bits 9, 8, 6, 5: the outer bank */
  const DWORD dwOuter = ( ( ( Map128_Addr >> 5 ) & 0x03 ) | ( ( Map128_Addr >> 6 ) & 0x0c ) ) << 3;
  const DWORD dwInner = Map128_Data & 0x07;
  const DWORD dwWide = Map128_Addr & 0x01;             /* 32K: the bank's bit 0 is the address line */

  /* Bit 7: the same 16K twice ( NROM ), else the last one at $C000 ( UNROM ) */
  Map120_Prg16K( 0, ( dwOuter | dwInner ) & ~dwWide );
  Map120_Prg16K( 1, dwOuter | ( ( Map128_Addr & 0x80 ) ? dwInner : 7 ) | dwWide );

  InfoNES_Mirroring( ( Map128_Addr & 0x02 ) ? 0 : 1 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 128                                            */
/*-------------------------------------------------------------------*/
void Map128_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map128_Init;
  MapperWrite = Map128_Write;

  Map128_Addr = 0;
  Map128_Data = 0;
  Map128_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 128 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map128_Write( WORD wAddr, BYTE byData )
{
  if ( !( Map128_Addr & 0x2000 ) )
    Map128_Addr = wAddr;
  Map128_Data = byData;
  Map128_Sync();
}
