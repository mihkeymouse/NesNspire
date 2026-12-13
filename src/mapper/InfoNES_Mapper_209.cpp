/*===================================================================*/
/*                                                                   */
/*        Mapper 209 and 211 (J.Y. Company ASIC, complete)           */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* The chip of mapper 90 on the boards that let it do all it can: VROM
   as name tables, a name table RAM page of its own for each of the four
   name tables, an outer bank, a multiplier. ( Mapper 90's boards have
   the first two disabled by a jumper; 211 was given out for the same
   board as 209 before register $D001 was understood. )
   Not done: the MMC4-like switching of 4K pattern banks ( $D003 bit 7 ),
   which needs every tile fetch reported, and the IRQ counter counting
   CPU writes. The IRQ counter is stepped once a scanline by what a
   scanline is worth in the source it counts. */

BYTE Map209_Prg[ 4 ];      /* $8000-$8003 */
WORD Map209_Chr[ 8 ];      /* $9000-$9007 low, $A000-$A007 high */
WORD Map209_Nam[ 4 ];      /* $B000-$B003 low, $B004-$B007 high */
BYTE Map209_Mode[ 4 ];     /* $D000-$D003 */
BYTE Map209_Mul[ 2 ];      /* $5800, $5801 */
BYTE Map209_Acc;           /* $5802 */
BYTE Map209_Test;          /* $5803 */

BYTE Map209_IRQ_Enable;
BYTE Map209_IRQ_Mode;      /* $C001 */
BYTE Map209_IRQ_Xor;       /* $C006 */
BYTE Map209_IRQ_Prescaler;
BYTE Map209_IRQ_Cnt;

/* InfoNES_Mirroring()'s number for: vertical, horizontal, the first
   page everywhere, the second page everywhere */
static const BYTE Map209_Mirror[ 4 ] = { 1, 0, 3, 2 };

/*-------------------------------------------------------------------*/
/*  Bits 0-6 the other way round ( 8K program banks in mode 3 )       */
/*-------------------------------------------------------------------*/
static DWORD Map209_Reverse( DWORD dwBank )
{
  DWORD dwRev = 0;

  for ( int nBit = 0; nBit < 7; ++nBit )
    if ( dwBank & ( 1 << nBit ) )
      dwRev |= 0x40 >> nBit;
  return dwRev;
}

/*-------------------------------------------------------------------*/
/*  Set the banks from the registers                                 */
/*-------------------------------------------------------------------*/
void Map209_Sync()
{
  const BYTE byMode = Map209_Mode[ 0 ];
  const BYTE byOuter = Map209_Mode[ 3 ];
  const DWORD dwPrgOuter = (DWORD)( byOuter & 0x06 ) << 5;
  DWORD dwChrOuter = (DWORD)( byOuter & 0x18 ) << 6;
  DWORD dwChrMask = 0x1ff;
  DWORD dwShift, dwLow, dwBank;
  int nPage;

  /* Program: 32K, 16K or 8K banks, each from the register of its last
     8K. The last bank is the last of the ROM unless $D000 bit 2 is set */
  dwShift = ( ( byMode & 0x03 ) == 0 ) ? 2 : ( ( byMode & 0x03 ) == 1 ) ? 1 : 0;
  dwLow = ( 1 << dwShift ) - 1;
  for ( nPage = 0; nPage < 4; ++nPage )
  {
    dwBank = Map209_Prg[ nPage | dwLow ];
    if ( ( byMode & 0x03 ) == 3 )
      dwBank = Map209_Reverse( dwBank );
    if ( ( nPage | dwLow ) == 3 && !( byMode & 0x04 ) )
      dwBank = 0x3f;
    dwBank = ( dwBank << dwShift ) | ( nPage & dwLow );
    ROMBANK[ nPage ] = ROMPAGE( ( dwBank & 0x3f ) | dwPrgOuter );
  }

  /* $6000: RAM, or the 8K that $8003 says */
  if ( byMode & 0x80 )
  {
    dwBank = Map209_Prg[ 3 ];
    if ( ( byMode & 0x03 ) == 3 )
      dwBank = Map209_Reverse( dwBank );
    dwBank = ( dwBank << dwShift ) | dwLow;
    SRAMBANK = ROMPAGE( ( dwBank & 0x3f ) | dwPrgOuter );
  }
  else
  {
    SRAMBANK = SRAM;
  }

  /* Patterns: 8K, 4K, 2K or 1K banks, each from the register of its
     first 1K, inside a block of 256K or of 512K */
  if ( !( byOuter & 0x20 ) )
  {
    dwChrMask = 0x0ff;
    dwChrOuter |= (DWORD)( byOuter & 0x01 ) << 8;
  }
  dwShift = 3 - ( ( byMode >> 3 ) & 0x03 );
  dwLow = ( 1 << dwShift ) - 1;
  for ( nPage = 0; nPage < 8; ++nPage )
  {
    dwBank = ( (DWORD)Map209_Chr[ nPage & ~dwLow ] << dwShift ) | ( nPage & dwLow );
    PPUBANK[ nPage ] = VROMPAGE( ( dwBank & dwChrMask ) | dwChrOuter );
  }
  InfoNES_SetupChr();

  /* Name tables: the usual mirroring, or for each one a page of the
     name table RAM or 1K of VROM */
  if ( !( byMode & 0x20 ) && !( Map209_Mode[ 1 ] & 0x08 ) )
  {
    InfoNES_Mirroring( Map209_Mirror[ Map209_Mode[ 1 ] & 0x03 ] );
    return;
  }
  for ( nPage = 0; nPage < 4; ++nPage )
  {
    const DWORD dwNam = Map209_Nam[ nPage ];

    if ( ( byMode & 0x20 ) && ( ( byMode & 0x40 ) || ( ( dwNam ^ Map209_Mode[ 2 ] ) & 0x80 ) ) )
      PPUBANK[ NAME_TABLE0 + nPage ] = VROMPAGE( ( dwNam & dwChrMask ) | dwChrOuter );
    else
      PPUBANK[ NAME_TABLE0 + nPage ] = VRAMPAGE( dwNam & 0x01 );
  }
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 209                                            */
/*-------------------------------------------------------------------*/
void Map209_Init()
{
  int nIdx;

  Map0_Init();
  MapperInit = Map209_Init;
  MapperWrite = Map209_Write;
  MapperApu = Map209_Apu;
  MapperReadApu = Map209_ReadApu;
  MapperHSync = Map209_HSync;

  /* All registers 0: the last 32K of program, the first 8K of VROM */
  for ( nIdx = 0; nIdx < 4; ++nIdx )
  {
    Map209_Prg[ nIdx ] = 0;
    Map209_Nam[ nIdx ] = 0;
    Map209_Mode[ nIdx ] = 0;
    Map209_Chr[ nIdx ] = Map209_Chr[ nIdx + 4 ] = 0;
  }
  Map209_Mul[ 0 ] = Map209_Mul[ 1 ] = Map209_Acc = Map209_Test = 0;
  Map209_IRQ_Enable = Map209_IRQ_Mode = Map209_IRQ_Xor = 0;
  Map209_IRQ_Prescaler = Map209_IRQ_Cnt = 0;
  Map209_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 209 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map209_Write( WORD wAddr, BYTE byData )
{
  const int nReg = wAddr & 0x07;

  switch ( wAddr & 0xf800 )
  {
    case 0x8000:
      Map209_Prg[ nReg & 0x03 ] = byData;
      break;

    case 0x9000:
      Map209_Chr[ nReg ] = ( Map209_Chr[ nReg ] & 0xff00 ) | byData;
      break;

    case 0xa000:
      Map209_Chr[ nReg ] = ( Map209_Chr[ nReg ] & 0x00ff ) | ( (WORD)byData << 8 );
      break;

    case 0xb000:
      if ( nReg & 0x04 )
        Map209_Nam[ nReg & 0x03 ] = ( Map209_Nam[ nReg & 0x03 ] & 0x00ff ) | ( (WORD)byData << 8 );
      else
        Map209_Nam[ nReg ] = ( Map209_Nam[ nReg ] & 0xff00 ) | byData;
      break;

    case 0xc000:
    case 0xc800:
      switch ( nReg )
      {
        case 0:
        case 2:
        case 3:
          /* $C000 bit 0, $C002: off, $C003: on. Turned off, the
             prescaler starts from 0 again */
          Map209_IRQ_Enable = ( nReg == 3 ) || ( nReg == 0 && ( byData & 0x01 ) );
          if ( !Map209_IRQ_Enable )
            Map209_IRQ_Prescaler = 0;
          break;
        case 1:
          Map209_IRQ_Mode = byData;
          break;
        case 4:
          Map209_IRQ_Prescaler = byData ^ Map209_IRQ_Xor;
          break;
        case 5:
          Map209_IRQ_Cnt = byData ^ Map209_IRQ_Xor;
          break;
        case 6:
          Map209_IRQ_Xor = byData;
          break;
      }
      return;

    case 0xd000:
      Map209_Mode[ nReg & 0x03 ] = byData;
      break;

    default:
      return;
  }
  Map209_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 209 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map209_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xf800 ) != 0x5800 )
    return;

  switch ( wAddr & 0x03 )
  {
    case 0:
    case 1:
      Map209_Mul[ wAddr & 0x01 ] = byData;
      break;
    case 2:
      Map209_Acc += byData;
      break;
    case 3:
      Map209_Acc = 0;
      Map209_Test = byData;
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 209 Read from APU Function                                */
/*-------------------------------------------------------------------*/
BYTE Map209_ReadApu( WORD wAddr )
{
  if ( ( wAddr & 0xf800 ) == 0x5800 )
  {
    const DWORD dwProduct = (DWORD)Map209_Mul[ 0 ] * Map209_Mul[ 1 ];

    switch ( wAddr & 0x03 )
    {
      case 0:  return (BYTE)dwProduct;
      case 1:  return (BYTE)( dwProduct >> 8 );
      case 2:  return Map209_Acc;
      default: return Map209_Test;
    }
  }

  /* $5000, $5400, $5C00: the board's two solder pads in bits 6 and 7,
     both open here */
  if ( ( wAddr & 0xf3ff ) == 0x5000 )
    return (BYTE)( ( wAddr >> 8 ) & 0x3f );
  return (BYTE)( wAddr >> 8 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 209 H-Sync Function                                       */
/*-------------------------------------------------------------------*/
void Map209_HSync()
{
  const BYTE byMode = Map209_IRQ_Mode;
  const DWORD dwBits = ( byMode & 0x04 ) ? 3 : 8;   /* of the prescaler */
  const DWORD dwMask = ( 1 << dwBits ) - 1;
  DWORD dwClocks, dwValue;

  if ( !Map209_IRQ_Enable )
    return;

  /* What the counter counts, and how many of them a scanline has */
  switch ( byMode & 0x03 )
  {
    case 0:   /* CPU cycles */
      dwClocks = STEP_PER_SCANLINE;
      break;

    case 1:   /* rises of PPU A12 */
    case 2:   /* PPU reads */
      if ( PPU_Scanline > 239 || !( PPU_R1 & ( R1_SHOW_SCR | R1_SHOW_SP ) ) )
        return;
      dwClocks = ( ( byMode & 0x03 ) == 1 ) ? 8 : 170;
      break;

    default:  /* CPU writes: not counted */
      return;
  }

  /* The prescaler and the counter behind it as one number */
  dwValue = ( (DWORD)Map209_IRQ_Cnt << dwBits ) | ( Map209_IRQ_Prescaler & dwMask );
  switch ( byMode & 0xc0 )
  {
    case 0x40:  /* up: the interrupt when the counter passes $FF */
      dwValue += dwClocks;
      if ( dwValue >> ( dwBits + 8 ) )
        IRQ_REQ;
      break;

    case 0x80:  /* down: when it passes 0 */
      if ( dwValue < dwClocks )
        IRQ_REQ;
      dwValue -= dwClocks;
      break;

    default:
      return;
  }
  Map209_IRQ_Cnt = (BYTE)( dwValue >> dwBits );
  Map209_IRQ_Prescaler = (BYTE)( ( Map209_IRQ_Prescaler & ~dwMask ) | ( dwValue & dwMask ) );
}

#pragma GCC pop_options
