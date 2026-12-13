/*===================================================================*/
/*                                                                   */
/*          Mapper 207 (Taito X1-005, Fudou Myouou Den)              */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* Mapper 80's chip on a board where bit 7 of the two 2K pattern bank
   registers goes to the name table RAM: $7EF0 says which of its two
   pages is at $2000 and $2400, $7EF1 at $2800 and $2C00. The chip's
   own mirroring register ( $7EF6 ) is not connected. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 207                                            */
/*-------------------------------------------------------------------*/
void Map207_Init()
{
  Map80_Init();
  MapperInit = Map207_Init;
  MapperSram = Map207_Sram;
}

/*-------------------------------------------------------------------*/
/*  Mapper 207 Write to SRAM Function                                */
/*-------------------------------------------------------------------*/
void Map207_Sram( WORD wAddr, BYTE byData )
{
  /* The chip does not look at A7: $7E70-$7E7F are the registers too */
  wAddr |= 0x80;

  if ( wAddr == 0x7ef6 )
    return;

  if ( wAddr == 0x7ef0 || wAddr == 0x7ef1 )
  {
    int nTable = ( wAddr == 0x7ef0 ) ? NAME_TABLE0 : NAME_TABLE2;
    PPUBANK[ nTable ] = PPUBANK[ nTable + 1 ] = VRAMPAGE( byData >> 7 );
  }

  /* The banks: bit 7 is not a part of the number there either */
  Map80_Sram( wAddr, byData );
}

#pragma GCC pop_options
