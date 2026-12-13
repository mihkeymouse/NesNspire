/*===================================================================*/
/*                                                                   */
/*      Mapper 215 (Sugar Softec 8237: Earthworm Jim 2, MK3)         */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* An MMC3 ( mapper 4's code and registers ) whose eight register
   addresses, and the register numbers written to $8000, are swapped
   round by a pattern the game picks at $5007. $5001 is an outer bank
   for the multicarts and $5000 can put 16K or 32K of program in place
   of the MMC3's banks.
   NES 2.0 submapper 1 ( the 8237A board ) has the outer bank's bits
   in other places. */

BYTE Map215_Regs[ 3 ];     /* $5000, $5001, $5007 */

/* For each pattern, a digit for each of 8000 8001 A000 A001 C000 C001
   E000 E001 ( the lowest digit is 8000's ): which of them it really is.
   Pattern 4 is as FCEUX, Mesen and puNES have it; the NESdev wiki has
   A001 and C001 the other way round ( C000 and C001 instead of C001
   and C000 ). */
static const DWORD Map215_Addr[ 8 ] =
{
  0x76543210, 0x76514023, 0x76543210, 0x46732105,
  0x76425013, 0x76543210, 0x76543210, 0x76543210
};

/* And the same for the register number in bits 0-2 of $8000 */
static const DWORD Map215_Data[ 8 ] =
{
  0x76543210, 0x54371620, 0x36271450, 0x14257360,
  0x47163520, 0x76543210, 0x76543210, 0x76543210
};

/*-------------------------------------------------------------------*/
/*  Set the banks                                                    */
/*-------------------------------------------------------------------*/
void Map215_Sync()
{
  const BYTE byMode = Map215_Regs[ 0 ];
  const BYTE byOuter = Map215_Regs[ 1 ];
  DWORD dwPrgAnd = 0x1f, dwPrgOr = (DWORD)( byOuter & 0x03 ) << 5;
  DWORD dwChrAnd = 0xff, dwChrOr = (DWORD)( byOuter & 0x0c ) << 6;

  if ( MapperSub == 1 )
  {
    dwPrgOr |= (DWORD)( byOuter & 0x08 ) << 4;
    dwChrOr = (DWORD)( byOuter & 0x0e ) << 7;
  }

  /* Blocks of 128K instead of 256K */
  if ( byMode & 0x40 )
  {
    dwPrgAnd = 0x0f;
    dwPrgOr |= byOuter & 0x10;
    dwChrAnd = 0x7f;
    dwChrOr |= (DWORD)( byOuter & 0x20 ) << 2;
  }

  Map205_Banks( dwPrgAnd, dwPrgOr, dwChrAnd, dwChrOr );

  /* The program not from the MMC3: 16K twice, or 32K */
  if ( byMode & 0x80 )
  {
    DWORD dwBank = ( ( ( (DWORD)( byMode & 0x0f ) << 1 ) & dwPrgAnd ) | dwPrgOr ) >> 1;

    if ( byMode & 0x20 )
      Map203_Prg16( dwBank & ~1u, dwBank | 1 );
    else
      Map203_Prg16( dwBank, dwBank );
  }
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 215                                            */
/*-------------------------------------------------------------------*/
void Map215_Init()
{
  Map4_Init();
  MapperInit = Map215_Init;
  MapperWrite = Map215_Write;
  MapperApu = Map215_Apu;

  Map215_Regs[ 0 ] = 0x00;
  Map215_Regs[ 1 ] = 0x0f;
  Map215_Regs[ 2 ] = 0x00;
  Map215_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 215 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map215_Write( WORD wAddr, BYTE byData )
{
  const int nPattern = Map215_Regs[ 2 ] & 0x07;
  DWORD dwReg = ( ( wAddr >> 12 ) & 0x06 ) | ( wAddr & 0x01 );

  dwReg = ( Map215_Addr[ nPattern ] >> ( dwReg << 2 ) ) & 0x07;
  if ( dwReg == 0 )
    byData = ( byData & 0xc0 ) | ( ( Map215_Data[ nPattern ] >> ( ( byData & 0x07 ) << 2 ) ) & 0x07 );

  Map4_Write( (WORD)( 0x8000 | ( ( dwReg & 0x06 ) << 12 ) | ( dwReg & 0x01 ) ), byData );
  if ( dwReg < 2 )
    Map215_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 215 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map215_Apu( WORD wAddr, BYTE byData )
{
  switch ( wAddr & 0xf007 )
  {
    case 0x5000:
      Map215_Regs[ 0 ] = byData;
      break;

    case 0x5001:
      Map215_Regs[ 1 ] = byData;
      break;

    case 0x5007:
      Map215_Regs[ 2 ] = byData;
      return;

    default:
      return;
  }
  Map215_Sync();
}

#pragma GCC pop_options
