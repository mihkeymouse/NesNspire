/*===================================================================*/
/*                                                                   */
/*      Mapper 253 (Waixing: Dragon Ball Z - Kyoushuu! Saiyajin)     */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* Mapper 252's board ( a VRC4 clone, the chip's A0 and A1 on the CPU's
   A2 and A3; its code is used for the program banks and the interrupt
   counter ) with 2K of pattern RAM beside the VROM: the pattern bank
   numbers 4 and 5 are the RAM's two pages. The bank numbers have a
   ninth bit here, and the chip's mirroring register is in use.
   As FCEUX and Mesen do, $88 written to the first bank register takes
   the RAM out ( 4 and 5 are VROM banks ) and $C8 puts it back.
   The core has one switch for "pattern memory can be written to": it
   is on while a RAM page is in place, for the VROM pages beside it as
   well. */

BYTE Map253_Chr_High[ 8 ];
BYTE Map253_Lock;

/*-------------------------------------------------------------------*/
/*  Set the pattern banks                                            */
/*-------------------------------------------------------------------*/
void Map253_Sync()
{
  BYTE byRam = 0;

  for ( int nPage = 0; nPage < 8; ++nPage )
  {
    const BYTE byBank = Map252_Reg[ nPage ];

    if ( ( byBank == 4 || byBank == 5 ) && !Map253_Lock )
    {
      PPUBANK[ nPage ] = CRAMPAGE( byBank & 0x01 );
      byRam = 1;
    }
    else
    {
      PPUBANK[ nPage ] = VROMPAGE( byBank | ( (DWORD)Map253_Chr_High[ nPage ] << 8 ) );
    }
  }
  if ( NesHeader.byVRomSize > 0 )
    byVramWriteEnable = byRam;
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 253                                            */
/*-------------------------------------------------------------------*/
void Map253_Init()
{
  Map252_Init();
  MapperInit = Map253_Init;
  MapperWrite = Map253_Write;

  for ( int nPage = 0; nPage < 8; ++nPage )
    Map253_Chr_High[ nPage ] = 0;
  Map253_Lock = 0;
}

/*-------------------------------------------------------------------*/
/*  Mapper 253 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map253_Write( WORD wAddr, BYTE byData )
{
  /* $9000 ( and $9004 ): mirroring. $9008: the VRC4's program bank
     layout switch, which this game leaves alone */
  if ( ( wAddr & 0xf000 ) == 0x9000 )
  {
    if ( !( wAddr & 0x08 ) )
      InfoNES_Mirroring( Map209_Mirror[ byData & 0x03 ] );
    return;
  }

  Map252_Write( wAddr, byData );

  if ( wAddr >= 0xb000 && wAddr < 0xf000 )
  {
    /* The two halves of a bank number: bits 0-3, then bits 4-8 */
    const int nPage = ( ( ( wAddr >> 12 ) - 0x0b ) << 1 ) | ( ( wAddr >> 3 ) & 0x01 );

    if ( wAddr & 0x04 )
      Map253_Chr_High[ nPage ] = byData >> 4;
    if ( nPage == 0 )
    {
      if ( Map252_Reg[ 0 ] == 0xc8 )
        Map253_Lock = 0;
      else if ( Map252_Reg[ 0 ] == 0x88 )
        Map253_Lock = 1;
    }
    Map253_Sync();
  }
}

#pragma GCC pop_options
