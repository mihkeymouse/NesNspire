/*===================================================================*/
/*                                                                   */
/*          Mapper 104 (Pegasus 5-in-1, the "Golden Five")           */
/*                                                                   */
/*===================================================================*/

/* Five Codemasters games ( Micro Machines, Dizzy, Big Nose ) of 256K
   each. $8000-$BFFF: bits 0-2 the game, bit 3 closes this register
   until the power is switched off. $C000-$FFFF: the 16K bank of the game
   at $8000; its last 16K stays at $C000.

   The cartridge holds the first register at 0 for a moment after power
   on, and its program counts on that: it writes a locked game number
   there about 0.06 seconds in, which must not arrive, before it shows
   its menu. How long the moment is is not known: eight frames here. */

BYTE Map104_Outer;
BYTE Map104_Inner;
BYTE Map104_Hold;       /* frames left of the moment after power on */

#define MAP104_HOLD_FRAMES  8

/*-------------------------------------------------------------------*/
/*  Set the PRG banks                                                */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map104_Sync()
{
  DWORD dwGame = ( Map104_Outer & 0x07 ) << 4;

  Map28_Prg16K( 0, dwGame | Map104_Inner );
  Map28_Prg16K( 1, dwGame | 0x0f );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 104                                            */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map104_Init()
{
  Map0_Init();

  MapperInit = Map104_Init;
  MapperWrite = Map104_Write;
  MapperVSync = Map104_VSync;

  Map104_Outer = 0;
  Map104_Inner = 0;
  Map104_Hold = MAP104_HOLD_FRAMES;
  Map104_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 104 Write Function                                        */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map104_Write( WORD wAddr, BYTE byData )
{
  if ( wAddr >= 0xc000 )
    Map104_Inner = byData & 0x0f;
  else if ( !Map104_Hold && !( Map104_Outer & 0x08 ) )
    Map104_Outer = byData & 0x0f;

  Map104_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 104 V-Sync Function                                       */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map104_VSync()
{
  if ( Map104_Hold )
    --Map104_Hold;
}
