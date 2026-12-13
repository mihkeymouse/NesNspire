/*===================================================================*/
/*                                                                   */
/*           Mapper 144 (AGCI 50282: Death Race)                     */
/*                                                                   */
/*===================================================================*/

/* The Color Dreams board ( mapper 11: one register anywhere in
   $8000-$FFFF, bits 0-1 the 32K of PRG, bits 4-7 the 8K of VROM ) with a
   resistor in bit 0's way: the register gets what was written AND what
   the ROM has at that address, but in bit 0 the ROM alone decides. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 144                                            */
/*-------------------------------------------------------------------*/
void Map144_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map144_Init;
  MapperWrite = Map144_Write;
}

/*-------------------------------------------------------------------*/
/*  Mapper 144 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map144_Write( WORD wAddr, BYTE byData )
{
  byData = Map120_RomAt( wAddr ) & ( byData | 0x01 );

  Map120_Prg32K( byData & 0x03 );
  Map120_Chr8K( byData >> 4 );
}
