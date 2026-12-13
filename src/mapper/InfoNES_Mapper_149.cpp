/*===================================================================*/
/*                                                                   */
/*        Mapper 149 (Sachen SA-0036: Taiwan Mahjong 16)             */
/*                                                                   */
/*===================================================================*/

/* Mapper 145's one bit ( bit 7: the 8K of VROM ) moved to $8000-$FFFF,
   where the ROM answers too: the register gets what was written AND
   what the ROM has at that address. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 149                                            */
/*-------------------------------------------------------------------*/
void Map149_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map149_Init;
  MapperWrite = Map149_Write;
}

/*-------------------------------------------------------------------*/
/*  Mapper 149 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map149_Write( WORD wAddr, BYTE byData )
{
  Map120_Chr8K( ( byData & Map120_RomAt( wAddr ) ) >> 7 );
}
