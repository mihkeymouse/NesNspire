/*===================================================================*/
/*                                                                   */
/*                     Mapper 11 (Color Dreams)                      */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 11                                             */
/*-------------------------------------------------------------------*/
void Map11_Init()
{
  int nPage;

  /* Initialize Mapper */
  MapperInit = Map11_Init;

  /* Write to Mapper */
  MapperWrite = Map11_Write;

  /* Write to SRAM */
  MapperSram = Map0_Sram;

  /* Write to APU */
  MapperApu = Map0_Apu;

  /* Read from APU */
  MapperReadApu = Map0_ReadApu;

  /* Callback at VSync */
  MapperVSync = Map0_VSync;

  /* Callback at HSync */
  MapperHSync = Map0_HSync;

  /* Callback at PPU */
  MapperPPU = Map0_PPU;

  /* Callback at Rendering Screen ( 1:BG, 0:Sprite ) */
  MapperRenderScreen = Map0_RenderScreen;

  /* Set SRAM Banks */
  SRAMBANK = SRAM;

  /* Set ROM Banks */
  ROMBANK0 = ROMPAGE( 0 );
  ROMBANK1 = ROMPAGE( 1 );
  ROMBANK2 = ROMPAGE( 2 );
  ROMBANK3 = ROMPAGE( 3 );

  /* Set PPU Banks */
  if ( NesHeader.byVRomSize > 0 )
  {
    for ( nPage = 0; nPage < 8; ++nPage )
      PPUBANK[ nPage ] = VROMPAGE( nPage );
    InfoNES_SetupChr();
  }

  /* Name Table Mirroring */
  InfoNES_Mirroring( 1 );

  /* Set up wiring of the interrupt pin */
  K6502_Set_Int_Wiring( 1, 1 ); 
}

/*-------------------------------------------------------------------*/
/*  Mapper 11 Write Function                                         */
/*-------------------------------------------------------------------*/
void Map11_Write( WORD wAddr, BYTE byData )
{
  /* bits 0-1: the 32K program bank, bits 4-7: the 8K pattern bank ( Color Dreams' 128K and 256K games use
     them all ) */
  DWORD byPrgBank = (DWORD)( byData & 0x03 ) << 2;
  DWORD byChrBank = (DWORD)( byData >> 4 ) << 3;

  /* Set ROM Banks */
  ROMBANK0 = ROMPAGE( ( byPrgBank + 0 ) % ROM_8K_Banks );
  ROMBANK1 = ROMPAGE( ( byPrgBank + 1 ) % ROM_8K_Banks );
  ROMBANK2 = ROMPAGE( ( byPrgBank + 2 ) % ROM_8K_Banks );
  ROMBANK3 = ROMPAGE( ( byPrgBank + 3 ) % ROM_8K_Banks );

  /* Set PPU Banks */
  PPUBANK[ 0 ] = VROMPAGE( ( byChrBank + 0 ) % VROM_1K_Banks );
  PPUBANK[ 1 ] = VROMPAGE( ( byChrBank + 1 ) % VROM_1K_Banks );
  PPUBANK[ 2 ] = VROMPAGE( ( byChrBank + 2 ) % VROM_1K_Banks );
  PPUBANK[ 3 ] = VROMPAGE( ( byChrBank + 3 ) % VROM_1K_Banks );
  PPUBANK[ 4 ] = VROMPAGE( ( byChrBank + 4 ) % VROM_1K_Banks );
  PPUBANK[ 5 ] = VROMPAGE( ( byChrBank + 5 ) % VROM_1K_Banks );
  PPUBANK[ 6 ] = VROMPAGE( ( byChrBank + 6 ) % VROM_1K_Banks );
  PPUBANK[ 7 ] = VROMPAGE( ( byChrBank + 7 ) % VROM_1K_Banks );
  InfoNES_SetupChr();
}
