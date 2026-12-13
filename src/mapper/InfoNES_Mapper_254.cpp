/*===================================================================*/
/*                                                                   */
/*           Mapper 254 (Pikachu Y2K, a Felix the Cat hack)          */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* An MMC3 ( mapper 4, all of it ) with a copy protection: until the
   game first writes to $8000, what it reads from the RAM at $6000 is
   XORed with the last value written to $A001.
   The core reads that RAM directly, so the RAM itself is kept XORed
   for as long as that lasts. Not done for a cartridge whose header says
   battery: the core then never tells the mapper of a write to $6000. */

BYTE Map254_Mask;          /* $A001 */
BYTE Map254_Plain;         /* $8000 was written to: no more of it */

/*-------------------------------------------------------------------*/
/*  XOR all of the RAM                                               */
/*-------------------------------------------------------------------*/
static void Map254_Xor( BYTE byMask )
{
  for ( int nAddr = 0; nAddr < SRAM_SIZE; ++nAddr )
    SRAM[ nAddr ] ^= byMask;
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 254                                            */
/*-------------------------------------------------------------------*/
void Map254_Init()
{
  Map4_Init();
  MapperInit = Map254_Init;
  MapperWrite = Map254_Write;
  MapperSram = Map254_Sram;

  Map254_Mask = 0;
  Map254_Plain = ROM_SRAM;
}

/*-------------------------------------------------------------------*/
/*  Mapper 254 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map254_Write( WORD wAddr, BYTE byData )
{
  if ( !Map254_Plain )
  {
    if ( ( wAddr & 0xe001 ) == 0x8000 )
    {
      Map254_Xor( Map254_Mask );
      Map254_Plain = 1;
    }
    else if ( ( wAddr & 0xe001 ) == 0xa001 )
    {
      Map254_Xor( Map254_Mask ^ byData );
      Map254_Mask = byData;
    }
  }
  Map4_Write( wAddr, byData );
}

/*-------------------------------------------------------------------*/
/*  Mapper 254 Write to SRAM Function                                */
/*-------------------------------------------------------------------*/
void Map254_Sram( WORD wAddr, BYTE byData )
{
  if ( !Map254_Plain )
    SRAM[ wAddr & 0x1fff ] = byData ^ Map254_Mask;
}

#pragma GCC pop_options
