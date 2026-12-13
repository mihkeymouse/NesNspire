/*===================================================================*/
/*                                                                   */
/*          Mapper 27 (World Hero: a VRC4 clone, 512K of CHR)        */
/*                                                                   */
/*===================================================================*/

/* The VRC4 of mapper 23 with its two register address lines on A0 and A1
   ( Map23 has them on A2 and A3, where a write is passed on to ) and with
   CHR bank numbers of nine bits, which is all that is kept here. The
   other use of the number ( the "Mi Hun Che" CC-21 board, which FCEUX
   has there now ) is not done. */

WORD Map27_Chr[ 8 ];

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 27                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map27_Init()
{
  Map23_Init();

  MapperInit = Map27_Init;
  MapperWrite = Map27_Write;

  /* The banks Map23_Init() has set */
  for ( int nPage = 0; nPage < 8; ++nPage )
    Map27_Chr[ nPage ] = nPage;
}

/*-------------------------------------------------------------------*/
/*  Mapper 27 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map27_Write( WORD wAddr, BYTE byData )
{
  /* A15-A12 and A3-A0 are decoded; no register has A2 or A3 set */
  if ( wAddr & 0x000c )
    return;

  if ( wAddr >= 0xb000 && wAddr < 0xf000 )
  {
    /* A CHR bank number in two parts: A1 is the second bank of the
       pair, A0 the high five bits */
    int nPage = ( ( ( wAddr - 0xb000 ) >> 11 ) & 6 ) | ( ( wAddr >> 1 ) & 1 );

    if ( wAddr & 1 )
      Map27_Chr[ nPage ] = ( Map27_Chr[ nPage ] & 0x00f ) | ( ( byData & 0x1f ) << 4 );
    else
      Map27_Chr[ nPage ] = ( Map27_Chr[ nPage ] & 0x1f0 ) | ( byData & 0x0f );

    PPUBANK[ nPage ] = VROMPAGE( Map27_Chr[ nPage ] );
    InfoNES_SetupChr();
  }
  else
  {
    /* PRG, mirroring and the interrupt counter */
    Map23_Write( ( wAddr & 0xf000 ) | ( ( wAddr & 3 ) << 2 ), byData );
  }
}
