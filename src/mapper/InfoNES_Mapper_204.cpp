/*===================================================================*/
/*                                                                   */
/*                     Mapper 204 (64-in-1)                          */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* The address of a write to $8000-$FFFF is the register: bits 1-2 a
   32K block of program and of VROM, bit 0 the 16K ( and 8K of VROM )
   in it, which is then at $8000 and at $C000; the block 3 is 32K as a
   whole. Bit 4: horizontal mirroring. The NESdev wiki has no register
   description of this board: this is what FCEUX and Mesen do. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 204                                            */
/*-------------------------------------------------------------------*/
void Map204_Init()
{
  Map0_Init();
  MapperInit = Map204_Init;
  MapperWrite = Map204_Write;

  /* All address lines high: the last 32K, where the menu is */
  Map204_Write( 0xffff, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 204 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map204_Write( WORD wAddr, BYTE byData )
{
  DWORD dwLow = wAddr & 0x07;
  DWORD dwHigh = dwLow;

  (void)byData;
  if ( ( wAddr & 0x06 ) == 0x06 )
  {
    dwLow = 6;
    dwHigh = 7;
  }
  Map203_Prg16( dwLow, dwHigh );
  Map203_Chr8( dwLow );
  InfoNES_Mirroring( ( wAddr & 0x10 ) ? 0 : 1 );
}

#pragma GCC pop_options
