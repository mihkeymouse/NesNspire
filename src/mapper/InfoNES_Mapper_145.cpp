/*===================================================================*/
/*                                                                   */
/*          Mapper 145 (Sachen SA-72007: Sidewinder)                 */
/*                                                                   */
/*===================================================================*/

/* Mapper 0 with one bit in the $4100 area: bit 7 of what is written
   there is the 8K of VROM. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 145                                            */
/*-------------------------------------------------------------------*/
void Map145_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map145_Init;
  MapperApu = Map145_Apu;
}

/*-------------------------------------------------------------------*/
/*  Mapper 145 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map145_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xe100 ) == 0x4100 )
    Map120_Chr8K( byData >> 7 );
}
