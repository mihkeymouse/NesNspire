/*===================================================================*/
/*                                                                   */
/*     Mapper 120 (Whirlwind Manu LH15: Tobidase Daisakusen)         */
/*                                                                   */
/*===================================================================*/

/* A Famicom Disk System game put on a cartridge. 32K of the ROM stays
   at $8000 for good, one 8K bank of it is switched in at $6000, where
   the disk system had its RAM. One register, in the $4100 area. The
   pattern tables are 8K of RAM. */

/*-------------------------------------------------------------------*/
/*  Bank setting for the mappers from here to 150: one copy of the   */
/*  arithmetic in the program, not one at every place a register is  */
/*  written ( the file is compiled for speed, and none of this is    */
/*  where the time goes )                                            */
/*-------------------------------------------------------------------*/
#define MAP120_ONCE  static __attribute__(( noinline, noclone ))

/* 8K of PRG at $8000 + nSlot * $2000; slot 4 is $6000 */
MAP120_ONCE void Map120_Prg8K( int nSlot, DWORD dwBank )
{
  BYTE *pbyPage = ROMPAGE( dwBank );

  if ( nSlot < 4 )
    ROMBANK[ nSlot ] = pbyPage;
  else
    SRAMBANK = pbyPage;
}

/* 16K of PRG: nHalf 0 at $8000, 1 at $C000 */
MAP120_ONCE void Map120_Prg16K( int nHalf, DWORD dwBank )
{
  Map120_Prg8K( nHalf * 2 + 0, dwBank * 2 + 0 );
  Map120_Prg8K( nHalf * 2 + 1, dwBank * 2 + 1 );
}

/* 32K of PRG at $8000 */
MAP120_ONCE void Map120_Prg32K( DWORD dwBank )
{
  Map120_Prg16K( 0, dwBank * 2 + 0 );
  Map120_Prg16K( 1, dwBank * 2 + 1 );
}

/* 1K of VROM at nSlot * $400. InfoNES_SetupChr() is the caller's. ( On a
   cartridge without VROM the numbers wrap into its 8K of CHR RAM. ) */
MAP120_ONCE void Map120_Chr1K( int nSlot, DWORD dwBank )
{
  PPUBANK[ nSlot ] = VROMPAGE( dwBank );
}

/* 8K of VROM at $0000 ( nothing changes on a cartridge with CHR RAM ) */
MAP120_ONCE void Map120_Chr8K( DWORD dwBank )
{
  for ( int n = 0; n < 8; ++n )
    Map120_Chr1K( n, dwBank * 8 + n );
  InfoNES_SetupChr();
}

/* What the ROM says at an address that is written to: on a board with
   bus conflicts the register gets the written value AND this */
MAP120_ONCE BYTE Map120_RomAt( WORD wAddr )
{
  return ROMBANK[ ( wAddr >> 13 ) & 3 ][ wAddr & 0x1fff ];
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 120                                            */
/*-------------------------------------------------------------------*/
void Map120_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map120_Init;
  MapperApu = Map120_Apu;

  /* The third 32K of the ROM, hard-wired */
  Map120_Prg32K( 2 );

  /* ROM at $6000 */
  Map120_Prg8K( 4, 0 );

  /* Wired on the board */
  InfoNES_Mirroring( 1 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 120 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map120_Apu( WORD wAddr, BYTE byData )
{
  /* $41FF as the game writes it; the board looks at A15-A13 and A8 */
  if ( ( wAddr & 0xe100 ) == 0x4100 )
    Map120_Prg8K( 4, byData & 0x07 );
}
