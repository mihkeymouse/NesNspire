/*===================================================================*/
/*                                                                   */
/*                          Mapper 140                               */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 140                                            */
/*-------------------------------------------------------------------*/
void Map140_Init()
{
  /* Initialize Mapper */
  MapperInit = Map0_Init;

  /* Write to Mapper */
  MapperWrite = Map0_Write;

  /* Write to SRAM */
  MapperSram = Map140_Sram;

  /* Write to APU */
  MapperApu = Map140_Apu;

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
  if ( NesHeader.byVRomSize > 0 ) {
    for ( int nPage = 0; nPage < 8; ++nPage )
      PPUBANK[ nPage ] = VROMPAGE( nPage );
    InfoNES_SetupChr();
  }

  /* Set up wiring of the interrupt pin */
  K6502_Set_Int_Wiring( 1, 1 ); 
}

/*-------------------------------------------------------------------*/
/*  Mapper 140 Write to SRAM Function                                */
/*-------------------------------------------------------------------*/
void Map140_Sram( WORD wAddr, BYTE byData )
{
  Map140_Apu( wAddr, byData );
}

/*-------------------------------------------------------------------*/
/*  Mapper 140 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map140_Apu( WORD wAddr, BYTE byData )
{
  /* Set ROM Banks */
  ROMBANK0 = ROMPAGE( (((byData&0xF0)>>2) + 0 ) % ROM_8K_Banks );
  ROMBANK1 = ROMPAGE( (((byData%0xF0)>>2) + 1 ) % ROM_8K_Banks );
  ROMBANK2 = ROMPAGE( (((byData%0xF0)>>2) + 2 ) % ROM_8K_Banks );
  ROMBANK3 = ROMPAGE( (((byData%0xF0)>>2) + 3 ) % ROM_8K_Banks );

  /* Set PPU Banks */
  PPUBANK[ 0 ] = VROMPAGE( (((byData&0x0F)<<3) + 0) % VROM_1K_Banks );
  PPUBANK[ 1 ] = VROMPAGE( (((byData&0x0F)<<3) + 1) % VROM_1K_Banks );
  PPUBANK[ 2 ] = VROMPAGE( (((byData&0x0F)<<3) + 2) % VROM_1K_Banks );
  PPUBANK[ 3 ] = VROMPAGE( (((byData&0x0F)<<3) + 3) % VROM_1K_Banks );
  PPUBANK[ 4 ] = VROMPAGE( (((byData&0x0F)<<3) + 4) % VROM_1K_Banks );
  PPUBANK[ 5 ] = VROMPAGE( (((byData&0x0F)<<3) + 5) % VROM_1K_Banks );
  PPUBANK[ 6 ] = VROMPAGE( (((byData&0x0F)<<3) + 6) % VROM_1K_Banks );
  PPUBANK[ 7 ] = VROMPAGE( (((byData&0x0F)<<3) + 7) % VROM_1K_Banks );
  InfoNES_SetupChr();
}
