/*===================================================================*/
/*                                                                   */
/*        Mapper 12 (Gouder SL-5020B: MMC3 with 512K of CHR)         */
/*                                                                   */
/*===================================================================*/

/* An MMC3 ( Map4_* does all of it ) and a latch beside it at $4100-$5FFF
   that gives each half of the pattern tables a ninth bank bit: Dragon
   Ball Z 5. The game also reads the latch's address for its language:
   bit 0 set, which is what an address with A8 set reads here anyway
   ( Map0_ReadApu ), is the Chinese text every known cartridge shows.
   Submapper 1 ( disk images of the Front Fareast Magic Card ) is not this
   board and is not done. */

BYTE Map12_Chr_High;

/* The mappers that came with this one ( 12 to 111 ) are made small, not
   fast: the file is compiled -O3, which unrolls every loop of eight banks
   and copies the functions they share, the MMC3's among them, into each
   of them. */
#ifndef NES_MAPPER_SMALL
#define NES_MAPPER_SMALL  __attribute__(( optimize( "Os" ) ))
#endif

/*-------------------------------------------------------------------*/
/*  The MMC3's banks through a board's outer bank bits               */
/*-------------------------------------------------------------------*/

/* For the boards that are an MMC3 with a latch that limits and moves the
   bank numbers it puts out ( 12, 14, 37, 52 ): they call Map4_Write() and
   then these, as they do when their latch changes. The bits the board
   adds to a CHR bank number are given for the PPU's $0000, $1000 and
   $1800: such a latch sits behind the MMC3 and sees the address only. */
NES_MAPPER_SMALL void Map12_Mmc3_Prg( DWORD dwAnd, DWORD dwOr )
{
  int nSwap = Map4_Prg_Swap() ? 2 : 0;

  ROMBANK[ 0 ^ nSwap ] = ROMPAGE( ( Map4_Prg0 & dwAnd ) | dwOr );
  ROMBANK[ 1 ]         = ROMPAGE( ( Map4_Prg1 & dwAnd ) | dwOr );
  ROMBANK[ 2 ^ nSwap ] = ROMPAGE( ( 0xfe & dwAnd ) | dwOr );
  ROMBANK[ 3 ]         = ROMPAGE( ( 0xff & dwAnd ) | dwOr );
}

NES_MAPPER_SMALL void Map12_Mmc3_Chr( DWORD dwAnd, DWORD dwOr0, DWORD dwOr4, DWORD dwOr6 )
{
  DWORD dwBank[ 8 ];
  int nSwap = Map4_Chr_Swap() ? 4 : 0;

  /* Pattern RAM: as Map4 left it */
  if ( NesHeader.byVRomSize == 0 )
    return;

  dwBank[ 0 ^ nSwap ] = Map4_Chr01;
  dwBank[ 1 ^ nSwap ] = Map4_Chr01 + 1;
  dwBank[ 2 ^ nSwap ] = Map4_Chr23;
  dwBank[ 3 ^ nSwap ] = Map4_Chr23 + 1;
  dwBank[ 4 ^ nSwap ] = Map4_Chr4;
  dwBank[ 5 ^ nSwap ] = Map4_Chr5;
  dwBank[ 6 ^ nSwap ] = Map4_Chr6;
  dwBank[ 7 ^ nSwap ] = Map4_Chr7;

  for ( int nPage = 0; nPage < 8; ++nPage )
    PPUBANK[ nPage ] = VROMPAGE( ( dwBank[ nPage ] & dwAnd ) | ( nPage < 4 ? dwOr0 : nPage < 6 ? dwOr4 : dwOr6 ) );
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 12                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map12_Init()
{
  Map4_Init();

  MapperInit = Map12_Init;
  MapperWrite = Map12_Write;
  MapperApu = Map12_Apu;

  Map12_Chr_High = 0;
}

/*-------------------------------------------------------------------*/
/*  Mapper 12 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map12_Sync()
{
  DWORD dwHigh = ( Map12_Chr_High & 0x10 ) << 4;

  Map12_Mmc3_Chr( 0xff, ( Map12_Chr_High & 0x01 ) << 8, dwHigh, dwHigh );
}

NES_MAPPER_SMALL void Map12_Write( WORD wAddr, BYTE byData )
{
  Map4_Write( wAddr, byData );

  /* $8000 and $8001 are the ones that set banks */
  if ( wAddr < 0xa000 )
    Map12_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 12 Write to APU Function                                  */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map12_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xe100 ) == 0x4100 )
  {
    Map12_Chr_High = byData;
    Map12_Sync();
  }
}
