/*===================================================================*/
/*                                                                   */
/*                 Mapper 195 (Waixing FS303)                        */
/*                                                                   */
/*===================================================================*/

/* Mapper 192's kind of board with 4K of pattern RAM in banks 0-3, and
   on one cartridge 4K of work RAM at $5000-$5FFF. Waixing's Chinese
   Captain Tsubasa II, Columbus, God Slayer.

   Not here: on the real board a game picks which bank numbers are RAM
   by writing through the PPU to certain pattern ROM banks ( the core
   has no hook for that ). Banks 0-3 are the setting the common ROM
   images were patched to use. */

/*-------------------------------------------------------------------*/
/*  4K of RAM at $5000-$5FFF ( also for mappers 198 and 199 ), in   */
/*  DRAM past the 32K that Map176_Ram_Page() hands out                */
/*-------------------------------------------------------------------*/
#define Map195_Ram( a )  DRAM[ 0x8000 + ( (a) & 0x0fff ) ]

MAP_SMALL void Map195_Apu( WORD wAddr, BYTE byData )
{
  if ( wAddr >= 0x5000 )
    Map195_Ram( wAddr ) = byData;
}

MAP_SMALL BYTE Map195_ReadApu( WORD wAddr )
{
  return ( wAddr >= 0x5000 ) ? Map195_Ram( wAddr ) : ( wAddr >> 8 );
}

MAP_SMALL void Map195_Ram_Init()
{
  InfoNES_MemorySet( DRAM, 0, DRAM_SIZE );
  MapperApu = Map195_Apu;
  MapperReadApu = Map195_ReadApu;
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 195                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map195_Init()
{
  Map192_Start( 0, 4 );
  MapperInit = Map195_Init;
  Map195_Ram_Init();
}
