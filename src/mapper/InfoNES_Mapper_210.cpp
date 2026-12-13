/*===================================================================*/
/*                                                                   */
/*                Mapper 210 (Namco 175 and 340)                     */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* What is left of mapper 19's chip without its interrupt counter, its
   sound and its VROM name tables: eight 1K pattern banks ( $8000-$BFFF,
   a register every $800 ) and three 8K program banks ( $E000, $E800,
   $F000 ). The 340 has the mirroring in bits 6-7 of $E000; the 175's is
   wired, and it has RAM at $6000 ( its enable bit at $C000 is not
   looked at here ).
   NES 2.0 submapper 1 is the 175, 2 the 340. Without one: the 175 if the
   header says battery, else the 340, which is right for every game. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 210                                            */
/*-------------------------------------------------------------------*/
void Map210_Init()
{
  Map0_Init();
  MapperInit = Map210_Init;
  MapperWrite = Map210_Write;

  /* The last 8K is fixed; the one before it until the game says */
  ROMBANK2 = ROMLASTPAGE( 1 );
  ROMBANK3 = ROMLASTPAGE( 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 210 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map210_Write( WORD wAddr, BYTE byData )
{
  /* One-screen first page, vertical, one-screen second page, horizontal */
  static const BYTE abyMirror[ 4 ] = { 3, 1, 2, 0 };

  if ( wAddr < 0xc000 )
  {
    PPUBANK[ ( wAddr >> 11 ) & 0x07 ] = VROMPAGE( byData );
    InfoNES_SetupChr();
    return;
  }

  switch ( wAddr & 0xf800 )
  {
    case 0xe000:
      ROMBANK0 = ROMPAGE( byData & 0x3f );
      if ( MapperSub == 2 || ( MapperSub == 0 && !ROM_SRAM ) )
        InfoNES_Mirroring( abyMirror[ byData >> 6 ] );
      break;

    case 0xe800:
      ROMBANK1 = ROMPAGE( byData & 0x3f );
      break;

    case 0xf000:
      ROMBANK2 = ROMPAGE( byData & 0x3f );
      break;
  }
}

#pragma GCC pop_options
