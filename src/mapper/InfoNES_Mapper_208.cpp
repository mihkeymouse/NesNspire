/*===================================================================*/
/*                                                                   */
/*           Mapper 208 (Gouder: Street Fighter IV)                  */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* An MMC3 ( mapper 4's code ) for the pattern banks and the scanline
   counter only. The program is one 32K bank, picked with the mirroring
   by a register at $4800-$4FFF and $6800-$6FFF, and there is a copy
   protection at $5000-$5FFF: four bytes the game writes scrambled and
   then runs as code.
   NES 2.0 submapper 1 ( the version without the Gouder notice ) has
   none of that: the 32K bank is MMC3 register 6 shifted right by 2. */

BYTE Map208_Bank;         /* $4800: ..MP ...P */
BYTE Map208_Index;        /* $5000: which byte of the table the next $5800 is XORed with */
BYTE Map208_Prot[ 4 ];    /* $5800-$5803 */

/*-------------------------------------------------------------------*/
/*  The protection's table of 256 bytes, as the rule it follows       */
/*-------------------------------------------------------------------*/
static BYTE Map208_Table( BYTE byIndex )
{
  BYTE byBits = ( ( byIndex & 0x02 ) << 5 ) | ( ( byIndex & 0x01 ) << 4 ) |
                ( ( byIndex & 0x10 ) >> 1 ) | ( byIndex >> 7 );

  if ( byIndex & 0x40 )
    return ( byIndex & 0x08 ) ? 0x00 : byBits;
  return ( byIndex & 0x08 ) ? ( 0x59 ^ byBits ) : 0x59;
}

/*-------------------------------------------------------------------*/
/*  Set the program bank and the mirroring                            */
/*-------------------------------------------------------------------*/
void Map208_Sync()
{
  DWORD dwBank;

  if ( MapperSub == 1 )
  {
    dwBank = Map4_Prg0 >> 2;
  }
  else
  {
    dwBank = ( Map208_Bank & 0x01 ) | ( ( Map208_Bank >> 3 ) & 0x02 );
    InfoNES_Mirroring( ( Map208_Bank & 0x20 ) ? 0 : 1 );
  }
  Map203_Prg16( dwBank << 1, ( dwBank << 1 ) + 1 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 208                                            */
/*-------------------------------------------------------------------*/
void Map208_Init()
{
  Map4_Init();
  MapperInit = Map208_Init;
  MapperWrite = Map208_Write;
  MapperSram = Map208_Apu;
  MapperApu = Map208_Apu;
  MapperReadApu = Map208_ReadApu;

  /* The last 32K of the 128K, vertical mirroring */
  Map208_Bank = 0x11;
  Map208_Index = 0;
  Map208_Prot[ 0 ] = Map208_Prot[ 1 ] = Map208_Prot[ 2 ] = Map208_Prot[ 3 ] = 0;
  Map208_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 208 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map208_Write( WORD wAddr, BYTE byData )
{
  /* The MMC3's mirroring output is not connected */
  if ( MapperSub != 1 && ( wAddr & 0xe001 ) == 0xa000 )
    return;

  Map4_Write( wAddr, byData );
  if ( wAddr < 0xa000 )
    Map208_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 208 Write to APU and to SRAM Function                     */
/*-------------------------------------------------------------------*/
void Map208_Apu( WORD wAddr, BYTE byData )
{
  switch ( wAddr & 0xf800 )
  {
    case 0x4800:
    case 0x6800:
      Map208_Bank = byData;
      Map208_Sync();
      break;

    case 0x5000:
      Map208_Index = byData;
      break;

    case 0x5800:
      Map208_Prot[ wAddr & 0x03 ] = byData ^ Map208_Table( Map208_Index );
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 208 Read from APU Function                                */
/*-------------------------------------------------------------------*/
BYTE Map208_ReadApu( WORD wAddr )
{
  if ( wAddr >= 0x5800 )
    return Map208_Prot[ wAddr & 0x03 ];
  return (BYTE)( wAddr >> 8 );
}

#pragma GCC pop_options
