/*===================================================================*/
/*                                                                   */
/*          Mapper 216 (RCM: Bonza, Magic Jewelry II)                */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* The address of a write to $8000-$FFFF is the register: bit 0 the 32K
   of program, bits 1-3 the 8K of VROM. A read of $5000 gives 0 ( Bonza
   looks there for its card reader ). The NESdev wiki has no register
   description of this board: this is what FCEUX and Mesen do. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 216                                            */
/*-------------------------------------------------------------------*/
void Map216_Init()
{
  Map0_Init();
  MapperInit = Map216_Init;
  MapperWrite = Map216_Write;
  MapperReadApu = Map216_ReadApu;

  Map216_Write( 0x8000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 216 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map216_Write( WORD wAddr, BYTE byData )
{
  DWORD dwBank = ( wAddr & 0x01 ) << 1;

  (void)byData;
  Map203_Prg16( dwBank, dwBank + 1 );
  Map203_Chr8( ( wAddr >> 1 ) & 0x07 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 216 Read from APU Function                                */
/*-------------------------------------------------------------------*/
BYTE Map216_ReadApu( WORD wAddr )
{
  return ( wAddr == 0x5000 ) ? 0 : (BYTE)( wAddr >> 8 );
}

#pragma GCC pop_options
