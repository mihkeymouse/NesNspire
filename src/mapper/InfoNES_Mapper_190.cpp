/*===================================================================*/
/*                                                                   */
/*             Mapper 190 (Zemina: Magic Kid GooGoo)                 */
/*                                                                   */
/*===================================================================*/

/* A 16K program bank at $8000 and the first 16K of the ROM always at
   $C000; four 2K pattern banks; 8K of RAM at $6000.

     $8000-$9FFF : program bank 0-7  ( the value's bits 0-2 )
     $C000-$DFFF : program bank 8-15 ( the same, address bit 14 as bit 3 )
     $A000-$BFFF : the 2K pattern bank of place 0-3 ( the address's bits
                   0-1 ); the value is the bank

   The one cartridge has vertical mirroring: set here, as the other
   emulators do, whatever the header says. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 190                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map190_Init()
{
  /* A cartridge without a mapper, then what this board has */
  Map0_Init();
  MapperInit = Map190_Init;
  MapperWrite = Map190_Write;

  /* The first 16K at both places */
  ROMBANK0 = ROMBANK2 = ROMPAGE( 0 );
  ROMBANK1 = ROMBANK3 = ROMPAGE( 1 );

  /* Pattern bank 0 in the four places */
  for ( WORD wPlace = 0; wPlace < 4; ++wPlace )
    Map190_Write( 0xa000 | wPlace, 0 );

  InfoNES_Mirroring( 1 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 190 Write Function                                        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map190_Write( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xe000 ) == 0xa000 )
  {
    const int nPage = ( wAddr & 3 ) << 1;

    PPUBANK[ nPage ]     = VROMPAGE( (DWORD)byData << 1 );
    PPUBANK[ nPage + 1 ] = VROMPAGE( ( (DWORD)byData << 1 ) + 1 );
    InfoNES_SetupChr();
  }
  else if ( !( wAddr & 0x2000 ) )
  {
    const DWORD dwPage = ( ( wAddr >> 10 ) & 0x10 ) | ( ( byData & 7 ) << 1 );

    ROMBANK0 = ROMPAGE( dwPage );
    ROMBANK1 = ROMPAGE( dwPage + 1 );
  }
}
