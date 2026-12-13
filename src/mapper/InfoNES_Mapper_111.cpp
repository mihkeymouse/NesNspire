/*===================================================================*/
/*                                                                   */
/*               Mapper 111 (GTROM, "Cheapocabra")                   */
/*                                                                   */
/*===================================================================*/

/* Membler Industries' homebrew board ( Anguna, The Incident, NEScape ):
   512K of PRG in 32K banks and 32K of RAM for the PPU: two 8K banks of
   patterns and two sets of four name tables. One register at
   $5000-$5FFF and $7000-$7FFF: bits 0-3 the PRG bank, bit 4 the pattern
   bank, bit 5 the name table set, bits 6-7 two LEDs.

   Not done: writing the flash ROM, the LEDs, the spare RAM at the PPU's
   $3000-$3EFF, and the other cartridge with this number ( a Chinese
   Ninja Ryukenden with CHR ROM on an MMC1 clone ). */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 111                                            */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map111_Init()
{
  Map0_Init();

  MapperInit = Map111_Init;
  MapperApu = Map111_Apu;
  MapperSram = Map111_Apu;

  Map111_Apu( 0x5000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 111 Write to APU and to SRAM Function                     */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map111_Apu( WORD wAddr, BYTE byData )
{
  /* $5000-$5FFF and $7000-$7FFF */
  if ( ( wAddr & 0xd000 ) != 0x5000 )
    return;

  Map28_Prg16K( 0, ( byData & 0x0f ) * 2 );
  Map28_Prg16K( 1, ( byData & 0x0f ) * 2 + 1 );
  Map28_Cram8K( ( byData >> 4 ) & 1 );

  /* The name tables: the console's own place for the first set, the
     third 8K of the pattern RAM array for the second */
  for ( int nPage = 0; nPage < 4; ++nPage )
    PPUBANK[ NAME_TABLE0 + nPage ] = ( byData & 0x20 ) ? CRAMPAGE( 16 + nPage ) : VRAMPAGE( nPage );
}
