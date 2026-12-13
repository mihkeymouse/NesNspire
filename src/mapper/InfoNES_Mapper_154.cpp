/*===================================================================*/
/*                                                                   */
/*                  Mapper 154 (Namcot 3453)                         */
/*                                                                   */
/*===================================================================*/

/* Devil Man's board: mapper 88's ( the Namco 108 with the two halves of
   128K of VROM on the two pattern tables ) with a one-screen switch
   added. Bit 6 of any byte written to $8000-$FFFF picks which of the two
   name tables is shown everywhere; the Namco 108 itself only listens at
   $8000-$9FFF and to the low six bits. */

/* ( Map88's functions are called where they are: at -O3 the compiler would
     copy them into this file's ) */
void Map88_Init() __attribute__((noinline));
void Map88_Write( WORD wAddr, BYTE byData ) __attribute__((noinline));

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 154                                            */
/*-------------------------------------------------------------------*/
void Map154_Init()
{
  Map88_Init();
  MapperInit = Map154_Init;
  MapperWrite = Map154_Write;

  /* ( the switch as it is after a write with bit 6 clear ) */
  InfoNES_Mirroring( 3 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 154 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map154_Write( WORD wAddr, BYTE byData )
{
  InfoNES_Mirroring( ( byData & 0x40 ) ? 2 : 3 );

  if ( wAddr < 0xa000 )
    Map88_Write( wAddr & 0x8001, byData & 0x3f );
}
