/*===================================================================*/
/*                                                                   */
/*       Mapper 148 (Sachen SA-008-A and Tengen 800008)              */
/*                                                                   */
/*===================================================================*/

/* Mapper 79's register ( bit 3 the 32K of PRG, bits 0-2 the 8K of VROM )
   moved to $8000-$FFFF, where the ROM answers too: the register gets
   what was written AND what the ROM has at that address. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 148                                            */
/*-------------------------------------------------------------------*/
void Map148_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map148_Init;
  MapperWrite = Map148_Write;
}

/*-------------------------------------------------------------------*/
/*  Mapper 148 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map148_Write( WORD wAddr, BYTE byData )
{
  byData &= Map120_RomAt( wAddr );

  Map120_Prg32K( ( byData >> 3 ) & 0x01 );
  Map120_Chr8K( byData & 0x07 );
}
