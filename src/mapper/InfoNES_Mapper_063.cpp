/*===================================================================*/
/*                                                                   */
/*       Mapper 63 (NTDEC TH2291-3: "Powerful 250-in-1")             */
/*                                                                   */
/*===================================================================*/

/* A multicart of NROM games ( also the "Hello Kitty 255-in-1" and, as
   submapper 1, an 82-in-1 ) whose register is the address written to at
   $8000-$FFFF: A0 the mirroring, A1 set for a 32K game, A2-A9 the 16K
   PRG bank, A10 makes the 8K of pattern RAM read-only. Submapper 1 has a
   bank bit less and the read-only bit at A9.

   The menu counts the games by looking for banks that are not there:
   those read as nothing is driving the bus, which for a plain read is
   the high byte of the address. A 32K picture of that is kept in DRAM. */

/*-------------------------------------------------------------------*/
/*  16K of PRG, or of nothing where the ROM has ended                */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map63_Prg16K( int nSlot, DWORD dwBank )
{
  if ( dwBank < NesHeader.byRomSize )
  {
    Map28_Prg16K( nSlot, dwBank );
  }
  else
  {
    ROMBANK[ nSlot * 2 ]     = &DRAM[ nSlot * 0x4000 ];
    ROMBANK[ nSlot * 2 + 1 ] = &DRAM[ nSlot * 0x4000 + 0x2000 ];
  }
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 63                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map63_Init()
{
  Map0_Init();

  MapperInit = Map63_Init;
  MapperWrite = Map63_Write;

  for ( int nAddr = 0; nAddr < 0x8000; ++nAddr )
    DRAM[ nAddr ] = 0x80 + ( nAddr >> 8 );

  Map63_Write( 0x8000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 63 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map63_Write( WORD wAddr, BYTE byData )
{
  DWORD dwBank = ( wAddr >> 2 ) & ( MapperSub == 1 ? 0x7f : 0xff );

  if ( wAddr & 0x0002 )
  {
    Map63_Prg16K( 0, dwBank & ~1u );
    Map63_Prg16K( 1, dwBank | 1 );
  }
  else
  {
    Map63_Prg16K( 0, dwBank );
    Map63_Prg16K( 1, dwBank );
  }

  byVramWriteEnable = NesHeader.byVRomSize == 0 && !( wAddr & ( MapperSub == 1 ? 0x0200 : 0x0400 ) );
  InfoNES_Mirroring( ( wAddr & 0x0001 ) ? 0 : 1 );
}
