/*===================================================================*/
/*                                                                   */
/*          Mapper 250 (Nitra: Time Diver Avenger)                   */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* An MMC3 ( mapper 4, all of it ) wired the other way: A10 is the
   chip's A0, and what it gets as data is the low byte of the address.
   What the game writes is not looked at.
   ( Queen Bee V has one more chip on the board that changes the 8K of
   program at $8000; the description does not say when: not done. ) */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 250                                            */
/*-------------------------------------------------------------------*/
void Map250_Init()
{
  Map4_Init();
  MapperInit = Map250_Init;
  MapperWrite = Map250_Write;
}

/*-------------------------------------------------------------------*/
/*  Mapper 250 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map250_Write( WORD wAddr, BYTE byData )
{
  (void)byData;
  Map4_Write( ( wAddr & 0xe000 ) | ( ( wAddr >> 10 ) & 0x01 ), (BYTE)wAddr );
}

#pragma GCC pop_options
