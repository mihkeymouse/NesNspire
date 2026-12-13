/*===================================================================*/
/*                                                                   */
/*      Mapper 14 (Gouder SL-1632: a chip that is MMC3 or VRC2)      */
/*                                                                   */
/*===================================================================*/

/* Rex Soft's Samurai Spirits. The board's chip behaves as an MMC3 or as
   a VRC2 ( its registers at A0 and A1, no interrupts ), each with its own
   registers; a latch at $A131 says which and gives three parts of the
   pattern tables a ninth bank bit. The MMC3 is Map4_*, the VRC2 is here. */

BYTE Map14_Mode;        /* $A131 */
BYTE Map14_Prg[ 2 ];    /* the VRC2's registers */
BYTE Map14_Chr[ 8 ];
BYTE Map14_Mirror;

/*-------------------------------------------------------------------*/
/*  Set the banks of the chip that is switched on                    */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map14_Sync()
{
  /* Bank bit 8 for the PPU's $0000-$0FFF, $1000-$17FF and $1800-$1FFF */
  DWORD dwOr0 = ( Map14_Mode & 0x08 ) << 5;
  DWORD dwOr4 = ( Map14_Mode & 0x20 ) << 3;
  DWORD dwOr6 = ( Map14_Mode & 0x80 ) << 1;

  if ( Map14_Mode & 0x02 )
  {
    /* MMC3 */
    Map4_Set_CPU_Banks();
    Map12_Mmc3_Chr( 0xff, dwOr0, dwOr4, dwOr6 );
    InfoNES_Mirroring( ( Map4_Regs[ 2 ] & 0x01 ) ? 0 : 1 );
  }
  else
  {
    /* VRC2 */
    ROMBANK0 = ROMPAGE( Map14_Prg[ 0 ] & 0x1f );
    ROMBANK1 = ROMPAGE( Map14_Prg[ 1 ] & 0x1f );
    ROMBANK2 = ROMLASTPAGE( 1 );
    ROMBANK3 = ROMLASTPAGE( 0 );

    for ( int nPage = 0; nPage < 8; ++nPage )
      PPUBANK[ nPage ] = VROMPAGE( Map14_Chr[ nPage ] | ( nPage < 4 ? dwOr0 : nPage < 6 ? dwOr4 : dwOr6 ) );
    InfoNES_SetupChr();

    InfoNES_Mirroring( ( Map14_Mirror & 0x01 ) ? 0 : 1 );
  }
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 14                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map14_Init()
{
  /* The MMC3 as it starts, then the VRC2 in front of it */
  Map4_Init();

  MapperInit = Map14_Init;
  MapperWrite = Map14_Write;

  Map14_Mode = 0;
  Map14_Mirror = 0;
  Map14_Prg[ 0 ] = Map14_Prg[ 1 ] = 0;
  for ( int nPage = 0; nPage < 8; ++nPage )
    Map14_Chr[ nPage ] = 0;
  Map14_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 14 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map14_Write( WORD wAddr, BYTE byData )
{
  /* The latch lies on top of a register of either chip */
  if ( wAddr == 0xa131 )
    Map14_Mode = byData;

  if ( Map14_Mode & 0x02 )
  {
    Map4_Write( wAddr, byData );

    /* ( the scanline counter's registers move no bank ) */
    if ( wAddr >= 0xc000 )
      return;
  }
  else if ( wAddr >= 0xb000 && wAddr < 0xf000 )
  {
    /* A CHR bank number in two halves: A1 is the second bank of the
       pair, A0 the high half */
    BYTE *pbyReg = &Map14_Chr[ ( ( ( wAddr - 0xb000 ) >> 11 ) & 6 ) | ( ( wAddr >> 1 ) & 1 ) ];

    if ( wAddr & 1 )
      *pbyReg = ( *pbyReg & 0x0f ) | ( byData << 4 );
    else
      *pbyReg = ( *pbyReg & 0xf0 ) | ( byData & 0x0f );
  }
  else
  {
    switch ( wAddr & 0xf003 )
    {
      case 0x8000: Map14_Prg[ 0 ] = byData; break;
      case 0x9000: Map14_Mirror = byData;   break;
      case 0xa000: Map14_Prg[ 1 ] = byData; break;
    }
  }
  Map14_Sync();
}
