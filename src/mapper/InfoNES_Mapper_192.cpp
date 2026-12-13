/*===================================================================*/
/*                                                                   */
/*                 Mapper 192 (Waixing FS308)                        */
/*                                                                   */
/*===================================================================*/

/* An MMC3 whose pattern banks 8-11 are 4K of RAM instead of ROM: the
   Chinese translations draw their text into it. Ying Lie Qun Xia Zhuan.

   The MMC3 itself is Map4's code and variables; what is here puts RAM in
   the places whose bank number says so, after Map4 has set them. The
   other boards of the family differ in which numbers are RAM: this file
   has what they share ( mapper 195; 74 and 194 are the same with banks
   8-9 and 0-1 ).

   The core lets $2007 write to all pattern memory or to none: writing is
   on while one of the eight places has RAM, and then reaches ROM banks
   in the other places too. */

BYTE Map192_Ram_First;   /* the first pattern bank number that is RAM */
BYTE Map192_Ram_Count;   /* how many are */

/*-------------------------------------------------------------------*/
/*  The MMC3's bank number for each 1K place of the pattern tables   */
/*  ( also for mapper 197 )                                          */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map192_Mmc3_Chr( DWORD *pdwBank )
{
  const int nSwap = Map4_Chr_Swap() ? 4 : 0;

  pdwBank[ 0 ^ nSwap ] = Map4_Chr01;
  pdwBank[ 1 ^ nSwap ] = Map4_Chr01 + 1;
  pdwBank[ 2 ^ nSwap ] = Map4_Chr23;
  pdwBank[ 3 ^ nSwap ] = Map4_Chr23 + 1;
  pdwBank[ 4 ^ nSwap ] = Map4_Chr4;
  pdwBank[ 5 ^ nSwap ] = Map4_Chr5;
  pdwBank[ 6 ^ nSwap ] = Map4_Chr6;
  pdwBank[ 7 ^ nSwap ] = Map4_Chr7;
}

/*-------------------------------------------------------------------*/
/*  Mapper 192 Set PPU Banks Function                                */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map192_Set_PPU_Banks()
{
  DWORD adwBank[ 8 ];

  /* A cartridge of RAM only: Map4 has it right */
  if ( NesHeader.byVRomSize == 0 )
    return;

  Map192_Mmc3_Chr( adwBank );
  byVramWriteEnable = 0;
  for ( int nPage = 0; nPage < 8; ++nPage )
  {
    const DWORD dwRam = adwBank[ nPage ] - Map192_Ram_First;

    if ( dwRam < Map192_Ram_Count )
    {
      PPUBANK[ nPage ] = CRAMPAGE( dwRam );
      byVramWriteEnable = 1;
    }
    else
    {
      PPUBANK[ nPage ] = VROMPAGE( adwBank[ nPage ] );
    }
  }
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  An MMC3 with pattern RAM in byCount banks from byFirst           */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map192_Start( BYTE byFirst, BYTE byCount )
{
  Map4_Init();
  MapperWrite = Map192_Write;

  Map192_Ram_First = byFirst;
  Map192_Ram_Count = byCount;
  Map192_Set_PPU_Banks();
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 192                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map192_Init()
{
  Map192_Start( 8, 4 );
  MapperInit = Map192_Init;
}

/*-------------------------------------------------------------------*/
/*  Mapper 192 Write Function                                        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map192_Write( WORD wAddr, BYTE byData )
{
  Map4_Write( wAddr, byData );

  /* $8000 and $8001 are what moves pattern banks */
  if ( wAddr < 0xa000 )
    Map192_Set_PPU_Banks();
}
