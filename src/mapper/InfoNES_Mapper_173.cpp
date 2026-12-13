/*===================================================================*/
/*                                                                   */
/*        Mapper 173 (Idea-Tek ET-xx, the TXC 05-00002-010 chip)     */
/*                                                                   */
/*===================================================================*/

/* 32K of program that is never switched and 8K pattern banks picked
   through the smaller brother of mapper 172's chip: a 3-bit register a
   game loads, counts up, inverts and reads back ( its copy protection ).
   A write to $8000-$FFFF takes its lowest bit as the low bit of the
   pattern bank ( and the next one as the bank's bit 2, for a ROM no
   game has ); bit 1 of the bank is the invert bit, inverted.
   Puzzle, F-15 City War, Poker Jingling, Zhanguo Sichuan Sheng. */

BYTE Map173_P;        /* $4102 bits 0-2: what $4100 loads */
BYTE Map173_R;        /* the register */
BYTE Map173_S;        /* $4102 bit 3: read back at once */
BYTE Map173_Invert;   /* $4101 */
BYTE Map173_Count;    /* $4103: 1 = a write to $4100 counts up */
BYTE Map173_Out;      /* the register as last latched by $8000-$FFFF */

/*-------------------------------------------------------------------*/
/*  The pattern bank from the output latch and the invert bit        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map173_Sync()
{
  Map172_Set_Chr( ( Map173_Out & 1 ) | ( Map173_Invert ? 0 : 2 ) | ( ( Map173_Out & 2 ) << 1 ) );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 173                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map173_Init()
{
  /* A cartridge without a mapper, then what this board adds */
  Map0_Init();
  MapperInit = Map173_Init;
  MapperWrite = Map173_Write;
  MapperApu = Map173_Apu;
  MapperReadApu = Map173_ReadApu;

  Map173_P = Map173_R = Map173_S = 0;
  Map173_Invert = Map173_Count = Map173_Out = 0;
  Map173_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 173 Write to APU Function ( $4100-$4103, mask $E103 )     */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map173_Apu( WORD wAddr, BYTE byData )
{
  switch ( wAddr & 0xe103 )
  {
    case 0x4100:
      if ( Map173_Count )
        Map173_R = ( Map173_R + 1 ) & 7;
      else
        Map173_R = ( Map173_Invert ? ~Map173_P : Map173_P ) & 7;
      break;

    case 0x4101:
      Map173_Invert = byData & 1;
      Map173_Sync();
      break;

    case 0x4102:
      Map173_P = byData & 7;
      Map173_S = ( byData >> 3 ) & 1;
      break;

    case 0x4103:
      Map173_Count = byData & 1;
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 173 Read from APU Function ( $4100, mask $E100 )          */
/*-------------------------------------------------------------------*/
MAP_SMALL BYTE Map173_ReadApu( WORD wAddr )
{
  /* The register and S xor invert; bits 4-7 are not driven */
  if ( ( wAddr & 0xe100 ) == 0x4100 )
    return ( ( wAddr >> 8 ) & 0xf0 ) | ( ( Map173_S ^ Map173_Invert ) << 3 ) | Map173_R;
  return ( wAddr >> 8 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 173 Write Function                                        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map173_Write( WORD wAddr, BYTE byData )
{
  /* The register goes to the output pins, whatever is written */
  Map173_Out = Map173_R;
  Map173_Sync();
}
