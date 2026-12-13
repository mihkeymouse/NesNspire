/*===================================================================*/
/*                                                                   */
/*          Mapper 172 (Super Mega P-4070, the JV001 chip)           */
/*                                                                   */
/*===================================================================*/

/* 32K of program that is never switched and 8K pattern banks picked
   through a Joy Van JV001: a chip with a 6-bit register that a game loads,
   counts up, inverts and reads back ( its copy protection ) and whose
   value a write to $8000-$FFFF takes as the pattern bank. On this board
   the chip is mounted upside down: data bits 0-5 reach it in reverse
   order. 1991 Du Ma Racing, Mahjong Block, Venice Beach Volley. */

BYTE Map172_Input;    /* $4102, in the chip's bit order */
BYTE Map172_Reg;      /* the register, in the chip's bit order */
BYTE Map172_Invert;   /* $4101 */
BYTE Map172_Mode;     /* $4103: 1 = a write to $4100 counts up */

/*-------------------------------------------------------------------*/
/*  One 8K pattern bank ( also for mappers 173 and 174 )             */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map172_Set_Chr( DWORD dwBank )
{
  for ( int nPage = 0; nPage < 8; ++nPage )
    PPUBANK[ nPage ] = VROMPAGE( ( dwBank << 3 ) + nPage );
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  Bits 0-5 in reverse order                                        */
/*-------------------------------------------------------------------*/
MAP_SMALL static BYTE Map172_Reverse( BYTE byData )
{
  BYTE byRet = 0;

  for ( int nBit = 0; nBit < 6; ++nBit )
    if ( byData & ( 1 << nBit ) )
      byRet |= 0x20 >> nBit;
  return byRet;
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 172                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map172_Init()
{
  /* A cartridge without a mapper ( the program, pattern bank 0 ), then
     what this board adds */
  Map0_Init();
  MapperInit = Map172_Init;
  MapperWrite = Map172_Write;
  MapperApu = Map172_Apu;
  MapperReadApu = Map172_ReadApu;

  /* ( The invert bit of this chip is taken to be set at power-on, as
       other emulators have it: the description at hand does not say ) */
  Map172_Input = Map172_Reg = Map172_Mode = 0;
  Map172_Invert = 1;
}

/*-------------------------------------------------------------------*/
/*  Mapper 172 Write to APU Function ( $4100-$4103, mask $E103 )     */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map172_Apu( WORD wAddr, BYTE byData )
{
  byData = Map172_Reverse( byData );

  switch ( wAddr & 0xe103 )
  {
    case 0x4100:
      if ( Map172_Mode )
        Map172_Reg = ( Map172_Reg & 0x30 ) | ( ( Map172_Reg + 1 ) & 0x0f );
      else
        Map172_Reg = Map172_Input ^ ( Map172_Invert ? 0x0f : 0x00 );
      break;

    case 0x4101:
      Map172_Invert = byData & 1;
      break;

    case 0x4102:
      Map172_Input = byData;
      break;

    case 0x4103:
      Map172_Mode = byData & 1;
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 172 Read from APU Function                                */
/*-------------------------------------------------------------------*/
MAP_SMALL BYTE Map172_ReadApu( WORD wAddr )
{
  /* The register, its two high bits inverted on request; bits 6 and 7
     are not driven */
  if ( ( wAddr & 0xe100 ) == 0x4100 )
    return ( ( wAddr >> 8 ) & 0xc0 ) |
           Map172_Reverse( Map172_Reg ^ ( Map172_Invert ? 0x30 : 0x00 ) );
  return ( wAddr >> 8 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 172 Write Function                                        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map172_Write( WORD wAddr, BYTE byData )
{
  /* The register goes to the output pins, whatever is written; this
     board also switches the mirroring with the invert bit */
  Map172_Set_Chr( Map172_Reg & 3 );
  InfoNES_Mirroring( Map172_Invert ? 1 : 0 );
}
