/*===================================================================*/
/*                                                                   */
/*                  Mapper 174 (NTDEC 5-in-1)                        */
/*                                                                   */
/*===================================================================*/

/* A multicart of small games made of three logic chips: the address of
   any write to $8000-$FFFF is the register ( the value written is not
   looked at ). Mapper 58 with the bits in other places.

     A7      : 0 = one 16K program bank at $8000 and again at $C000,
               1 = a 32K bank
     A6-A4   : the 16K bank ( its low bit is not used for a 32K bank )
     A3-A1   : the 8K pattern bank
     A0      : mirroring, 1 = horizontal

   The menu is left by the reset button on the real thing, which keeps
   the register; a reset here is a power cycle and gives the menu. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 174                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map174_Init()
{
  /* A cartridge without a mapper, then what this board adds */
  Map0_Init();
  MapperInit = Map174_Init;
  MapperWrite = Map174_Write;

  /* All bits are 0 at power-on */
  Map174_Write( 0x8000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 174 Write Function                                        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map174_Write( WORD wAddr, BYTE byData )
{
  DWORD dwLow = ( wAddr >> 3 ) & 0x0e;    /* the 16K bank in 8K pages */
  DWORD dwHigh = dwLow;

  if ( wAddr & 0x80 )
  {
    dwLow &= 0x0c;
    dwHigh = dwLow + 2;
  }
  ROMBANK0 = ROMPAGE( dwLow );
  ROMBANK1 = ROMPAGE( dwLow + 1 );
  ROMBANK2 = ROMPAGE( dwHigh );
  ROMBANK3 = ROMPAGE( dwHigh + 1 );

  Map172_Set_Chr( ( wAddr >> 1 ) & 7 );
  InfoNES_Mirroring( ( wAddr & 1 ) ? 0 : 1 );
}
