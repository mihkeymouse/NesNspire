/*===================================================================*/
/*                                                                   */
/*   Mapper 125 (Whirlwind Manu LH32: Monty no Doki Doki Daisassou)  */
/*                                                                   */
/*===================================================================*/

/* A Famicom Disk System game put on a cartridge. $8000, $A000 and $E000
   are fixed ROM, $C000-$DFFF is 8K of RAM, and a register at $6000-$7FFF
   picks the 8K of ROM that is read there. The pattern tables are RAM.
   ( The game still writes the disk system's sound registers; the
   cartridge had no sound chip either. )
   The RAM is the first 8K of DRAM, the disk system's memory. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 125                                            */
/*-------------------------------------------------------------------*/
void Map125_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map125_Init;
  MapperWrite = Map125_Write;
  MapperSram = Map125_Sram;

  InfoNES_MemorySet( DRAM, 0, 0x2000 );

  Map120_Prg8K( 4, 0 );
  Map120_Prg8K( 0, 12 );
  Map120_Prg8K( 1, 13 );
  ROMBANK2 = DRAM;
  Map120_Prg8K( 3, 15 );

  /* Wired on the board */
  InfoNES_Mirroring( 1 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 125 Write to SRAM Function                                */
/*-------------------------------------------------------------------*/
void Map125_Sram( WORD wAddr, BYTE byData )
{
  Map120_Prg8K( 4, byData & 0x0f );
}

/*-------------------------------------------------------------------*/
/*  Mapper 125 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map125_Write( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xe000 ) == 0xc000 )
    DRAM[ wAddr & 0x1fff ] = byData;
}
