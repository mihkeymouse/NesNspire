/*===================================================================*/
/*                                                                   */
/*             Mapper 205 (JC-016-2: 15-in-1, 3-in-1)                */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* An MMC3 ( mapper 4's code and registers ) that sees one block of a
   bigger ROM: a write to $6000-$7FFF picks the block. Blocks 0 and 1
   are 256K of program and of VROM, blocks 2 and 3 are 128K. */

BYTE Map205_Block;

/*-------------------------------------------------------------------*/
/*  The banks of mapper 4's registers inside a block of the ROM:      */
/*  each bank number is ANDed with the block's size and ORed with     */
/*  its first bank. For the MMC3 multicarts, from here on: they call  */
/*  Map4_Write() and then this.                                       */
/*-------------------------------------------------------------------*/
void Map205_Banks( DWORD dwPrgAnd, DWORD dwPrgOr, DWORD dwChrAnd, DWORD dwChrOr )
{
  DWORD adwChr[ 8 ];
  int nSwap = Map4_Prg_Swap() ? 2 : 0;

  ROMBANK[ nSwap ]     = ROMPAGE( ( Map4_Prg0 & dwPrgAnd ) | dwPrgOr );
  ROMBANK1             = ROMPAGE( ( Map4_Prg1 & dwPrgAnd ) | dwPrgOr );
  ROMBANK[ 2 - nSwap ] = ROMPAGE( ( 0xfe & dwPrgAnd ) | dwPrgOr );
  ROMBANK3             = ROMPAGE( ( 0xff & dwPrgAnd ) | dwPrgOr );

  /* Pattern RAM is not banked: as mapper 4 left it */
  if ( NesHeader.byVRomSize == 0 )
    return;

  adwChr[ 0 ] = Map4_Chr01;
  adwChr[ 1 ] = Map4_Chr01 + 1;
  adwChr[ 2 ] = Map4_Chr23;
  adwChr[ 3 ] = Map4_Chr23 + 1;
  adwChr[ 4 ] = Map4_Chr4;
  adwChr[ 5 ] = Map4_Chr5;
  adwChr[ 6 ] = Map4_Chr6;
  adwChr[ 7 ] = Map4_Chr7;
  nSwap = Map4_Chr_Swap() ? 4 : 0;
  for ( int nPage = 0; nPage < 8; ++nPage )
    PPUBANK[ nPage ^ nSwap ] = VROMPAGE( ( adwChr[ nPage ] & dwChrAnd ) | dwChrOr );
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  Set the banks                                                    */
/*-------------------------------------------------------------------*/
void Map205_Sync()
{
  if ( Map205_Block & 0x02 )
    Map205_Banks( 0x0f, (DWORD)Map205_Block << 4, 0x7f, (DWORD)Map205_Block << 7 );
  else
    Map205_Banks( 0x1f, (DWORD)Map205_Block << 4, 0xff, (DWORD)Map205_Block << 7 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 205                                            */
/*-------------------------------------------------------------------*/
void Map205_Init()
{
  Map4_Init();
  MapperInit = Map205_Init;
  MapperWrite = Map205_Write;
  MapperSram = Map205_Sram;

  Map205_Block = 0;
  Map205_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 205 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map205_Write( WORD wAddr, BYTE byData )
{
  Map4_Write( wAddr, byData );
  if ( wAddr < 0xa000 )
    Map205_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 205 Write to SRAM Function                                */
/*-------------------------------------------------------------------*/
void Map205_Sram( WORD wAddr, BYTE byData )
{
  (void)wAddr;
  Map205_Block = byData & 0x03;
  Map205_Sync();
}

#pragma GCC pop_options
