/*===================================================================*/
/*                                                                   */
/*   Mappers 137, 138, 139, 141 (Sachen 8259 D, B, C, A)             */
/*                                                                   */
/*===================================================================*/

/* One chip on four boards. $4100 picks one of eight three bit registers,
   $4101 writes it: 0-3 the VROM banks of the four quarters of the
   pattern tables, 4 their upper bits, 5 the 32K of PRG, 7 the mirroring
   and a "simple" mode in which register 0 is used for all four.
   The boards differ in how the VROM is wired: on the B ( 138 ) a bank
   is 2K, on the A ( 141 ) and C ( 139 ) the chip's lines are moved up one
   and two places for a ROM twice and four times the size, the picture
   address filling the low bits. The D ( 137, The Great Wall ) has 1K
   banks in the left pattern table only, the right one fixed.
   A 141 with no VROM ( Q-Boy ) has 8K of RAM that is not switched. */

BYTE Map137_Cmd;
BYTE Map137_Regs[ 8 ];

/*-------------------------------------------------------------------*/
/*  The VROM of quarter n of the pattern tables                      */
/*-------------------------------------------------------------------*/
MAP120_ONCE void Map137_Chr( int n )
{
  const DWORD dwHigh = Map137_Regs[ 4 ];
  DWORD dwBank = Map137_Regs[ ( Map137_Regs[ 7 ] & 0x01 ) ? 0 : n ];

  if ( MapperNo == 137 )
  {
    /* 1K banks: register 4 has one more bit each for the second, third
       and fourth, register 6 another for the fourth */
    if ( n )
      dwBank |= ( ( dwHigh >> ( n - 1 ) ) & 0x01 ) << 4;
    if ( n == 3 )
      dwBank |= ( Map137_Regs[ 6 ] & 0x01 ) << 3;
    Map120_Chr1K( n, dwBank );
    Map120_Chr1K( n + 4, VROM_1K_Banks - 4 + n );
  }
  else
  {
    /* 2K banks of six bits, moved up by the board */
    const int nShift = ( MapperNo == 138 ) ? 0 : ( MapperNo == 141 ) ? 1 : 2;

    dwBank = ( ( dwBank | ( dwHigh << 3 ) ) << nShift ) | ( n & ( ( 1 << nShift ) - 1 ) );
    Map120_Chr1K( n * 2 + 0, dwBank * 2 + 0 );
    Map120_Chr1K( n * 2 + 1, dwBank * 2 + 1 );
  }
}

/*-------------------------------------------------------------------*/
/*  Set the banks and the mirroring                                  */
/*-------------------------------------------------------------------*/
void Map137_Sync()
{
  /* Which of the two name table pages is at $2000, $2400, $2800 and
     $2C00, bits 0-3: vertical, horizontal, three alike, one screen */
  static const BYTE abyPages[ 4 ] = { 0x0a, 0x0c, 0x0e, 0x00 };
  int n;

  Map120_Prg32K( Map137_Regs[ 5 ] );

  if ( NesHeader.byVRomSize > 0 )
  {
    for ( n = 0; n < 4; ++n )
      Map137_Chr( n );
    InfoNES_SetupChr();
  }

  /* Vertical in the simple mode; the D board has the two the other
     way round. ( Set here and not by InfoNES_Mirroring(): the dump of
     The Great Wall that goes around says four screens in its header. ) */
  n = ( Map137_Regs[ 7 ] & 0x01 ) ? 0 : ( Map137_Regs[ 7 ] >> 1 );
  if ( MapperNo == 137 && n < 2 )
    n ^= 1;
  for ( int nTable = 0; nTable < 4; ++nTable )
    PPUBANK[ NAME_TABLE0 + nTable ] = VRAMPAGE( ( abyPages[ n ] >> nTable ) & 1 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 137 ( and 138, 139, 141 )                      */
/*-------------------------------------------------------------------*/
void Map137_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map137_Init;
  MapperApu = Map137_Apu;
  MapperSram = Map137_Apu;    /* the chip does not look at A13 */

  Map137_Cmd = 0;
  InfoNES_MemorySet( Map137_Regs, 0, sizeof Map137_Regs );
  Map137_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 137 Write to APU ( and SRAM ) Function                    */
/*-------------------------------------------------------------------*/
void Map137_Apu( WORD wAddr, BYTE byData )
{
  switch ( wAddr & 0xc101 )
  {
    case 0x4100:
      Map137_Cmd = byData & 0x07;
      break;

    case 0x4101:
      Map137_Regs[ Map137_Cmd ] = byData & 0x07;
      Map137_Sync();
      break;
  }
}
