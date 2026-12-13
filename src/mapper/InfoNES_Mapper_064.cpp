/*===================================================================*/
/*                                                                   */
/*                    Mapper 64 (Tengen RAMBO-1)                     */
/*                                                                   */
/*===================================================================*/

/* Tengen's RAMBO-1 ( Klax, Rolling Thunder, Shinobi, Skull & Crossbones,
   Hard Drivin' ): the chip of mapper 158 ( InfoNES_Mapper_158.cpp: its
   banks, 1K mode and interrupt counter ), with a mirroring register in
   place of 158's name tables from the pattern banks:
     $A000  bit 0: vertical ( 0 ) or horizontal ( 1 ) mirroring, as the MMC3's
   Map158_Sync() leaves the name tables alone while MapperInit is this
   mapper's. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 64                                             */
/*-------------------------------------------------------------------*/
void Map64_Init()
{
  /* the chip, then this board's own: mirroring from the header until the
     game sets it */
  Map158_Init();
  MapperInit = Map64_Init;
  MapperWrite = Map64_Write;
  InfoNES_Mirroring( ROM_Mirroring ? 1 : 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 64 Write Function                                         */
/*-------------------------------------------------------------------*/
void Map64_Write( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xe001 ) == 0xa000 )
  {
    if ( !ROM_FourScr )
      InfoNES_Mirroring( ( byData & 0x01 ) ? 0 : 1 );
  }
  else
    Map158_Write( wAddr, byData );
}
