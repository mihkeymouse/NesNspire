/*===================================================================*/
/*                                                                   */
/*               Mapper 212 (Super HiK 300-in-1)                     */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* The address of a write to $8000-$FFFF is the register: bits 0-2 the
   16K of program ( at $8000 and at $C000 ) and the 8K of VROM, bit 3
   horizontal mirroring; with bit 14 set bits 1-2 are a 32K bank.
   A read of $6000-$7FFF gives the menu bit 7 as the inverse of A4: the
   core reads that range from memory, so the memory is filled with it. */

/*-------------------------------------------------------------------*/
/*  What a read of $6000-$7FFF gives ( the four solder pads in bits   */
/*  0-3: open )                                                       */
/*-------------------------------------------------------------------*/
static BYTE Map212_Pads( WORD wAddr )
{
  return ( wAddr & 0x10 ) ? 0x00 : 0x80;
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 212                                            */
/*-------------------------------------------------------------------*/
void Map212_Init()
{
  Map0_Init();
  MapperInit = Map212_Init;
  MapperWrite = Map212_Write;
  MapperSram = Map212_Sram;

  for ( int nAddr = 0; nAddr < SRAM_SIZE; ++nAddr )
    SRAM[ nAddr ] = Map212_Pads( (WORD)nAddr );

  Map212_Write( 0x8000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 212 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map212_Write( WORD wAddr, BYTE byData )
{
  DWORD dwBank = wAddr & 0x07;

  (void)byData;
  if ( wAddr & 0x4000 )
    Map203_Prg16( dwBank & 0x06, dwBank | 0x01 );
  else
    Map203_Prg16( dwBank, dwBank );
  Map203_Chr8( dwBank );
  InfoNES_Mirroring( ( wAddr & 0x08 ) ? 0 : 1 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 212 Write to SRAM Function                                */
/*-------------------------------------------------------------------*/
void Map212_Sram( WORD wAddr, BYTE byData )
{
  /* There is no RAM: what the core stored there goes */
  (void)byData;
  SRAM[ wAddr & 0x1fff ] = Map212_Pads( wAddr );
}

#pragma GCC pop_options
