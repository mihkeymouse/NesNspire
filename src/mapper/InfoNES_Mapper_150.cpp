/*===================================================================*/
/*                                                                   */
/*     Mapper 150 (Sachen SA-015 / SA-630, the "74LS374N" chip)      */
/*                                                                   */
/*===================================================================*/

/* Sachen's later small games ( Tasac, Poker II, Strategist, Shogi
   Gakuen ). $4100 picks one of eight three bit registers, $4101 writes
   it and reads it back: 4 is the top bit of the 8K VROM bank and 6 its
   two low bits, 5 the 32K of PRG, 7 the mirroring.
   The board's solder pad ( data bit 2 from the bus, or always 1 ) is
   taken as "from the bus"; with the other setting Shogi Gakuen only
   shows another copyright line. */

BYTE Map150_Cmd;
BYTE Map150_Regs[ 8 ];

/*-------------------------------------------------------------------*/
/*  Set the banks and the mirroring                                  */
/*-------------------------------------------------------------------*/
void Map150_Sync()
{
  /* All but the lower right alike, horizontal, vertical, one screen */
  static const BYTE abyMirror[ 4 ] = { 5, 0, 1, 2 };

  Map120_Prg32K( Map150_Regs[ 5 ] & 0x03 );
  Map120_Chr8K( ( ( Map150_Regs[ 4 ] & 0x01 ) << 2 ) | ( Map150_Regs[ 6 ] & 0x03 ) );
  InfoNES_Mirroring( abyMirror[ ( Map150_Regs[ 7 ] >> 1 ) & 0x03 ] );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 150                                            */
/*-------------------------------------------------------------------*/
void Map150_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map150_Init;
  MapperApu = Map150_Apu;
  MapperSram = Map150_Apu;    /* the chip does not look at A13 */
  MapperReadApu = Map150_ReadApu;

  Map150_Cmd = 0;
  InfoNES_MemorySet( Map150_Regs, 0, sizeof Map150_Regs );
  Map150_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 150 Write to APU ( and SRAM ) Function                    */
/*-------------------------------------------------------------------*/
void Map150_Apu( WORD wAddr, BYTE byData )
{
  switch ( wAddr & 0xc101 )
  {
    case 0x4100:
      Map150_Cmd = byData & 0x07;
      break;

    case 0x4101:
      Map150_Regs[ Map150_Cmd ] = byData & 0x07;
      Map150_Sync();
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 150 Read from APU Function                                */
/*-------------------------------------------------------------------*/
BYTE Map150_ReadApu( WORD wAddr )
{
  if ( ( wAddr & 0xc101 ) != 0x4101 )
    return Map0_ReadApu( wAddr );

  /* Bits 3-7 are not driven: what was last on the bus, the $41-$5F */
  return ( ( wAddr >> 8 ) & 0xf8 ) | Map150_Regs[ Map150_Cmd ];
}
