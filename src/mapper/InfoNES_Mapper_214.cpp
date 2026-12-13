/*===================================================================*/
/*                                                                   */
/*                Mapper 214 (Super Gun 20-in-1)                     */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* The address of a write to $8000-$FFFF is the register: bits 2-3 the
   16K of program ( at $8000 and at $C000 ), bits 0-1 the 8K of VROM.
   The NESdev wiki has no register description of this board: this is
   what FCEUX and Mesen do. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 214                                            */
/*-------------------------------------------------------------------*/
void Map214_Init()
{
  Map0_Init();
  MapperInit = Map214_Init;
  MapperWrite = Map214_Write;

  Map214_Write( 0x8000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 214 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map214_Write( WORD wAddr, BYTE byData )
{
  (void)byData;
  Map203_Prg16( ( wAddr >> 2 ) & 0x03, ( wAddr >> 2 ) & 0x03 );
  Map203_Chr8( wAddr & 0x03 );
}

#pragma GCC pop_options
