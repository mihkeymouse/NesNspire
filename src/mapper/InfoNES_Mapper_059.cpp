/*===================================================================*/
/*                                                                   */
/*               Mapper 59 (BMC-T3H53, BMC-D1038)                    */
/*                                                                   */
/*===================================================================*/

/* A multicart of NROM games whose register is the address written to at
   $8000-$FFFF: A0-A2 the 8K CHR bank, A3 the mirroring, A4-A6 the 16K
   PRG bank ( A7 clear: a 32K game, A4 is left to the CPU ), A8 puts the
   cartridge's switches where the ROM is read ( to the menu they say how
   many games to list ), A9 closes the register until reset.

   The switches read as 0 here: a page of zeroes ( DRAM ) in place of
   the ROM. */

BYTE Map59_Lock;

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 59                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map59_Init()
{
  Map0_Init();

  MapperInit = Map59_Init;
  MapperWrite = Map59_Write;

  InfoNES_MemorySet( DRAM, 0, 0x2000 );
  Map59_Lock = 0;
  Map59_Write( 0x8000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 59 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map59_Write( WORD wAddr, BYTE byData )
{
  DWORD dwBank = ( wAddr >> 4 ) & 7;

  if ( Map59_Lock )
    return;
  Map59_Lock = ( wAddr >> 9 ) & 1;

  if ( wAddr & 0x0100 )
  {
    ROMBANK0 = ROMBANK1 = ROMBANK2 = ROMBANK3 = DRAM;
  }
  else if ( wAddr & 0x0080 )
  {
    Map28_Prg16K( 0, dwBank );
    Map28_Prg16K( 1, dwBank );
  }
  else
  {
    Map28_Prg16K( 0, dwBank & 6 );
    Map28_Prg16K( 1, dwBank | 1 );
  }

  Map36_Chr8K( wAddr & 7 );
  InfoNES_Mirroring( ( wAddr & 0x0008 ) ? 0 : 1 );
}
