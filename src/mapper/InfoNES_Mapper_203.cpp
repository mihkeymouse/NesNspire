/*===================================================================*/
/*                                                                   */
/*                     Mapper 203 (35-in-1)                          */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* One register at $8000-$FFFF: bits 2-7 the 16K of program, which is
   at $8000 and again at $C000, bits 0-1 the 8K of VROM. */

/*-------------------------------------------------------------------*/
/*  The 16K banks at $8000 and at $C000 ( the multicarts that follow  */
/*  switch whole 16K, 32K and 8K banks and use these two as well )    */
/*-------------------------------------------------------------------*/
void Map203_Prg16( DWORD dwLow, DWORD dwHigh )
{
  ROMBANK0 = ROMPAGE( dwLow << 1 );
  ROMBANK1 = ROMPAGE( ( dwLow << 1 ) + 1 );
  ROMBANK2 = ROMPAGE( dwHigh << 1 );
  ROMBANK3 = ROMPAGE( ( dwHigh << 1 ) + 1 );
}

/*-------------------------------------------------------------------*/
/*  The 8K bank of VROM ( with none: the 8K of pattern RAM )          */
/*-------------------------------------------------------------------*/
void Map203_Chr8( DWORD dwBank )
{
  for ( int nPage = 0; nPage < 8; ++nPage )
    PPUBANK[ nPage ] = VROMPAGE( ( dwBank << 3 ) + nPage );
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 203                                            */
/*-------------------------------------------------------------------*/
void Map203_Init()
{
  /* Everything as mapper 0 has it but the register */
  Map0_Init();
  MapperInit = Map203_Init;
  MapperWrite = Map203_Write;

  Map203_Write( 0x8000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 203 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map203_Write( WORD wAddr, BYTE byData )
{
  (void)wAddr;
  Map203_Prg16( byData >> 2, byData >> 2 );
  Map203_Chr8( byData & 0x03 );
}

#pragma GCC pop_options
