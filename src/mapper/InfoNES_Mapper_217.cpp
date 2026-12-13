/*===================================================================*/
/*                                                                   */
/*               Mapper 217 (500-in-1, 2000-in-1)                    */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* The address of a write to $8000-$FFFF is the register: bits 2-3 the
   32K of program, bits 0-3 the 8K of VROM. The NESdev wiki has no
   register description of this board: this is what FCEUX does ( older
   emulators had an MMC3 board under this number ). */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 217                                            */
/*-------------------------------------------------------------------*/
void Map217_Init()
{
  Map0_Init();
  MapperInit = Map217_Init;
  MapperWrite = Map217_Write;

  Map217_Write( 0x8000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 217 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map217_Write( WORD wAddr, BYTE byData )
{
  DWORD dwBank = ( wAddr >> 1 ) & 0x06;

  (void)byData;
  Map203_Prg16( dwBank, dwBank + 1 );
  Map203_Chr8( wAddr & 0x0f );
}

#pragma GCC pop_options
