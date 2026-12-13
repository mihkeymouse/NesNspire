/*===================================================================*/
/*                                                                   */
/*               Mapper 31 (NSF-style 4K PRG banks)                  */
/*                                                                   */
/*===================================================================*/

/* The board for music collections ( 2A03 Puritans, Famicompo Pico ):
   eight 4K banks at $8000-$FFFF, set by $5FF8-$5FFF ( any $5xxx, A0-A2
   say which ) as in an NSF file. 8K of pattern RAM, mirroring from the
   header.

   The core switches PRG in 8K pieces, so the 32K the CPU sees is a copy
   here ( in DRAM, the disk system's array, which no cartridge needs for
   itself ): a bank switch copies 4K of the ROM into it. Such programs
   switch banks when a tune starts, not while it plays. */

/*-------------------------------------------------------------------*/
/*  Put a 4K bank at $8000 + nSlot * $1000                           */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map31_Set_Bank( int nSlot, BYTE byBank )
{
  InfoNES_MemoryCopy( &DRAM[ nSlot << 12 ], ROMPAGE( byBank >> 1 ) + ( ( byBank & 1 ) << 12 ), 0x1000 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 31                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map31_Init()
{
  Map0_Init();

  MapperInit = Map31_Init;
  MapperApu = Map31_Apu;

  /* $5FFF starts as $FF, the last bank at $F000; the others are not
     defined: the last 32K of the ROM in order */
  for ( int nSlot = 0; nSlot < 8; ++nSlot )
  {
    Map31_Set_Bank( nSlot, (BYTE)( ROM_8K_Banks * 2 - 8 + nSlot ) );
    ROMBANK[ nSlot >> 1 ] = &DRAM[ ( nSlot >> 1 ) << 13 ];
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 31 Write to APU Function                                  */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map31_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xf000 ) == 0x5000 )
    Map31_Set_Bank( wAddr & 7, byData );
}
