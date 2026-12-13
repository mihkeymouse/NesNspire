/*===================================================================*/
/*                                                                   */
/*   Mappers 136 and 147 (Sachen 3011 and 3018, the JV001 chip)      */
/*                                                                   */
/*===================================================================*/

/* Joy Van / Sachen's early games: Joy Van Kid, Incantation, Mahjong
   Trap ( 136 ), Chinese Kungfu / Challenge of the Dragon ( 147 ).
   The JV001 at $4100-$4103 keeps a six bit number, counts its low four
   bits up and inverts them, and the game reads it back to see that it
   is on its own cartridge; any write to $8000-$FFFF then makes the
   number the banks.
   On the 3018 the chip's six data pins are on the bus's bits 2-7
   instead of 0-5, and the number means other banks. */

BYTE Map136_Input;    /* $4102 */
BYTE Map136_Reg;      /* the number that becomes the banks */
BYTE Map136_Invert;   /* $4101 */
BYTE Map136_Count;    /* $4103 */
BYTE Map136_Shift;    /* the bus bit the chip's bit 0 is on: 0, or 2 ( 147 ) */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 136 ( and 147 )                                */
/*-------------------------------------------------------------------*/
void Map136_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map136_Init;
  MapperWrite = Map136_Write;
  MapperApu = Map136_Apu;
  MapperReadApu = Map136_ReadApu;

  Map136_Input = Map136_Reg = Map136_Invert = Map136_Count = 0;
  Map136_Shift = ( MapperNo == 147 ) ? 2 : 0;
}

/*-------------------------------------------------------------------*/
/*  Mapper 136 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map136_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xe100 ) != 0x4100 )
    return;

  byData >>= Map136_Shift;
  switch ( wAddr & 0x03 )
  {
    case 0:
      if ( Map136_Count )
        Map136_Reg = ( Map136_Reg & 0x30 ) | ( ( Map136_Reg + 1 ) & 0x0f );
      else
        Map136_Reg = Map136_Input ^ ( Map136_Invert ? 0x0f : 0x00 );
      break;
    case 1:
      Map136_Invert = byData & 0x01;
      break;
    case 2:
      Map136_Input = byData & 0x3f;
      break;
    case 3:
      Map136_Count = byData & 0x01;
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 136 Read from APU Function                                */
/*-------------------------------------------------------------------*/
BYTE Map136_ReadApu( WORD wAddr )
{
  if ( ( wAddr & 0xe100 ) != 0x4100 )
    return Map0_ReadApu( wAddr );

  /* The number, its bits 4-5 inverted in the invert mode; the two bus
     bits the chip is not on stay what was last on the bus, the $41 */
  return ( ( Map136_Reg ^ ( Map136_Invert ? 0x30 : 0x00 ) ) << Map136_Shift ) |
         ( 0x41 & ~( 0x3f << Map136_Shift ) );
}

/*-------------------------------------------------------------------*/
/*  Mapper 136 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map136_Write( WORD wAddr, BYTE byData )
{
  if ( Map136_Shift )
  {
    /* 3018: bits 5 and 0 the 32K of PRG, bits 1-4 the 8K of VROM */
    Map120_Prg32K( ( ( Map136_Reg >> 4 ) & 0x02 ) | ( Map136_Reg & 0x01 ) );
    Map120_Chr8K( ( Map136_Reg >> 1 ) & 0x0f );
  }
  else
  {
    /* 3011: bit 4 the 32K of PRG, bits 0-2 the 8K of VROM */
    Map120_Prg32K( ( Map136_Reg >> 4 ) & 0x01 );
    Map120_Chr8K( Map136_Reg & 0x07 );
  }
}
