/*===================================================================*/
/*                                                                   */
/*                 Mapper 224 (Jncota KT-008)                        */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* An MMC3 clone ( mapper 4's code and registers ) for 1024K of program:
   bit 2 of a register at $5000 picks the 512K half. The NESdev wiki
   only says that the chip is the one of NES 2.0 mapper 268, whose other
   five registers and other bits of this one are not done here: this is
   as much as Mesen does. */

BYTE Map224_Outer;

/*-------------------------------------------------------------------*/
/*  Set the banks                                                    */
/*-------------------------------------------------------------------*/
void Map224_Sync()
{
  Map205_Banks( 0x3f, (DWORD)Map224_Outer << 6, 0xff, 0 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 224                                            */
/*-------------------------------------------------------------------*/
void Map224_Init()
{
  Map4_Init();
  MapperInit = Map224_Init;
  MapperWrite = Map224_Write;
  MapperApu = Map224_Apu;

  Map224_Outer = 0;
  Map224_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 224 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map224_Write( WORD wAddr, BYTE byData )
{
  Map4_Write( wAddr, byData );
  if ( wAddr < 0xa000 )
    Map224_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 224 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map224_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xf007 ) == 0x5000 )
  {
    Map224_Outer = ( byData >> 2 ) & 0x01;
    Map224_Sync();
  }
}

#pragma GCC pop_options
