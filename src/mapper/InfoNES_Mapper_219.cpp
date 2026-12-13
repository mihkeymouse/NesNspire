/*===================================================================*/
/*                                                                   */
/*        Mapper 219 (Kasheng A9461: Toy Story, 4-in-1)              */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* An MMC3 clone ( mapper 4's code and registers, 128K blocks of a
   bigger ROM picked at $5002 and $5003 ) with a second set of bank
   registers. $8002 is $8000 with one more bit, bit 5: when it is set,
   a write to $8001 goes by the number last written to $8000 or $8002
   ( $08-$26 ) to four 8K program banks and eight 1K pattern banks. */

BYTE Map219_Mode;          /* $8002 bit 5 */
BYTE Map219_Index;         /* $8000 or $8002, bits 0-5 */
BYTE Map219_Latch;         /* bits 4-6 of the next pattern bank */
BYTE Map219_Outer;         /* the 128K block */
BYTE Map219_Prg[ 4 ];
BYTE Map219_Chr[ 8 ];

/*-------------------------------------------------------------------*/
/*  Set the banks                                                    */
/*-------------------------------------------------------------------*/
void Map219_Sync()
{
  const DWORD dwPrgOr = (DWORD)Map219_Outer << 4;
  const DWORD dwChrOr = (DWORD)Map219_Outer << 7;
  int nPage;

  if ( !Map219_Mode )
  {
    Map205_Banks( 0x0f, dwPrgOr, 0x7f, dwChrOr );
    return;
  }

  for ( nPage = 0; nPage < 4; ++nPage )
    ROMBANK[ nPage ] = ROMPAGE( Map219_Prg[ nPage ] | dwPrgOr );
  for ( nPage = 0; nPage < 8; ++nPage )
    PPUBANK[ nPage ] = VROMPAGE( Map219_Chr[ nPage ] | dwChrOr );
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 219                                            */
/*-------------------------------------------------------------------*/
void Map219_Init()
{
  Map4_Init();
  MapperInit = Map219_Init;
  MapperWrite = Map219_Write;
  MapperApu = Map219_Apu;

  Map219_Mode = Map219_Index = Map219_Latch = 0;
  for ( int nPage = 0; nPage < 8; ++nPage )
  {
    Map219_Prg[ nPage & 3 ] = 0x0c | ( nPage & 3 );
    Map219_Chr[ nPage ] = nPage;
  }

  /* The last block: where the menu of the 4-in-1 is */
  Map219_Outer = 3;
  Map219_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 219 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map219_Write( WORD wAddr, BYTE byData )
{
  const BYTE byIndex = Map219_Index;

  if ( wAddr >= 0xa000 )
  {
    Map4_Write( wAddr, byData );
    return;
  }

  if ( !( wAddr & 0x01 ) )
  {
    /* The register number; at $8002 the mode as well */
    if ( wAddr & 0x02 )
      Map219_Mode = byData & 0x20;
    Map219_Index = byData & 0x3f;
    Map4_Write( 0x8000, byData & 0xc7 );
  }
  else if ( !Map219_Mode )
  {
    Map4_Write( 0x8001, byData );
  }
  else if ( byIndex >= 0x23 && byIndex <= 0x26 )
  {
    /* Program: $26 is $8000 ... $23 is $E000; the number is in bits 2-5,
       the other way round */
    Map219_Prg[ 0x26 - byIndex ] = ( ( byData >> 5 ) & 0x01 ) | ( ( byData >> 3 ) & 0x02 ) |
                                   ( ( byData >> 1 ) & 0x04 ) | ( ( byData << 1 ) & 0x08 );
  }
  else if ( byIndex >= 0x08 && byIndex <= 0x1f )
  {
    if ( !( byIndex & 0x01 ) )
      Map219_Latch = ( byData & 0x07 ) << 4;
    else if ( byIndex < 0x10 )
      /* $0000-$0FFF: the second 1K of each 2K gets an odd bank */
      Map219_Chr[ ( byIndex >> 1 ) & 0x03 ] = Map219_Latch | ( byData >> 1 ) | ( ( byIndex >> 1 ) & 0x01 );
    else
      Map219_Chr[ 4 | ( ( byIndex >> 2 ) & 0x03 ) ] = Map219_Latch | ( byData >> 1 );
  }
  Map219_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 219 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map219_Apu( WORD wAddr, BYTE byData )
{
  switch ( wAddr & 0x5003 )
  {
    case 0x5002:
      Map219_Outer = ( Map219_Outer & 0x02 ) | ( byData & 0x01 );
      break;

    case 0x5003:
      Map219_Outer = ( Map219_Outer & 0x01 ) | ( ( byData >> 4 ) & 0x02 );
      break;

    default:
      return;
  }
  Map219_Sync();
}

#pragma GCC pop_options
