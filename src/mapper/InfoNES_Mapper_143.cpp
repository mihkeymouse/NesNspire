/*===================================================================*/
/*                                                                   */
/*      Mapper 143 (Sachen NROM with a protection: Dancing Blocks)   */
/*                                                                   */
/*===================================================================*/

/* Mapper 0 and two small chips: a read in the $4100 area gives back the
   low six bits of its own address, inverted. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 143                                            */
/*-------------------------------------------------------------------*/
void Map143_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map143_Init;
  MapperReadApu = Map143_ReadApu;
}

/*-------------------------------------------------------------------*/
/*  Mapper 143 Read from APU Function                                */
/*-------------------------------------------------------------------*/
BYTE Map143_ReadApu( WORD wAddr )
{
  if ( ( wAddr & 0xe100 ) != 0x4100 )
    return Map0_ReadApu( wAddr );

  /* Bits 6-7 are not driven: what was last on the bus, the $41-$5F */
  return ( ( wAddr >> 8 ) & 0xc0 ) | ( ~wAddr & 0x3f );
}
