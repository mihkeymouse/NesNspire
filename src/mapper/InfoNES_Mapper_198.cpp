/*===================================================================*/
/*                                                                   */
/*   Mapper 198 (Xianfeng Cartoon: Tunshi Tiandi - Sanguo Waizhuan)  */
/*                                                                   */
/*===================================================================*/

/* An MMC3 with 8K of pattern RAM, 8K of battery RAM at $6000 and 4K
   more RAM at $5000-$5FFF, for the Chinese Destiny of an Emperor II.
   Its 640K of program is in two chips: program banks $00-$3F are the
   512K one, $40-$4F the 128K one ( which has the two fixed banks, the
   ROM's last ), so that with bit 6 set a bank number counts 4 bits.

   The MMC3 is Map4's; the RAM at $5000 is mapper 195's. */

/*-------------------------------------------------------------------*/
/*  A program bank number as the two chips take it                   */
/*-------------------------------------------------------------------*/
MAP_SMALL static BYTE *Map198_Page( DWORD dwBank )
{
  return ROMPAGE( ( dwBank & 0x40 ) ? ( 0x40 | ( dwBank & 0x0f ) ) : ( dwBank & 0x3f ) );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 198                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map198_Init()
{
  Map4_Init();
  MapperInit = Map198_Init;
  MapperWrite = Map198_Write;
  Map195_Ram_Init();
}

/*-------------------------------------------------------------------*/
/*  Mapper 198 Write Function                                        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map198_Write( WORD wAddr, BYTE byData )
{
  Map4_Write( wAddr, byData );

  /* The two switched program banks, after Map4 has set its own */
  if ( wAddr < 0xa000 )
  {
    if ( Map4_Prg_Swap() )
      ROMBANK2 = Map198_Page( Map4_Prg0 );
    else
      ROMBANK0 = Map198_Page( Map4_Prg0 );
    ROMBANK1 = Map198_Page( Map4_Prg1 );
  }
}
