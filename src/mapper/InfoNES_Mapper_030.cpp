/*===================================================================*/
/*                                                                   */
/*                     Mapper 30 (UNROM 512)                         */
/*                                                                   */
/*===================================================================*/

/* The homebrew board of RetroUSB and InfiniteNESLives ( many homebrew
   games, Mega Man II 30th Anniversary Edition ): UNROM with 512K of
   PRG and 32K of pattern RAM in 8K banks. One register: bits 0-4 the 16K
   bank at $8000, bits 5-6 the pattern RAM bank, bit 7 the name tables on
   the boards where they are switched. The last 16K stays at $C000.

   Not done: writing the flash ROM ( games that save into themselves do
   not keep it ), the LEDs of submapper 4, bus conflicts. The four-screen
   variant has its name tables in the console's memory here, not in the
   last 8K of the pattern RAM. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 30                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map30_Init()
{
  Map0_Init();

  MapperInit = Map30_Init;
  MapperWrite = Map30_Write;

  ROMBANK2 = ROMLASTPAGE( 1 );
  ROMBANK3 = ROMLASTPAGE( 0 );
  Map30_Write( 0xc000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 30 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map30_Write( WORD wAddr, BYTE byData )
{
  /* On a board that can write its flash ROM ( the battery bit, or what
     the submapper says ) the register is at $C000-$FFFF only: $8000-$BFFF
     are commands to the flash chip */
  if ( wAddr < 0xc000 && ( MapperSub ? MapperSub != 2 : ROM_SRAM ) )
    return;

  Map28_Prg16K( 0, byData & 0x1f );
  Map28_Cram8K( byData >> 5 );

  if ( MapperSub == 3 )
  {
    /* Bit 7: horizontal or vertical mirroring */
    InfoNES_Mirroring( byData >> 7 );
  }
  else if ( ROM_FourScr && !ROM_Mirroring )
  {
    /* The header's "four screens, horizontal" is this board's one
       screen, bit 7 says which ( InfoNES_Mirroring() would make four ) */
    PPUBANK[ NAME_TABLE0 ] = PPUBANK[ NAME_TABLE1 ] =
    PPUBANK[ NAME_TABLE2 ] = PPUBANK[ NAME_TABLE3 ] = VRAMPAGE( byData >> 7 );
  }
}
