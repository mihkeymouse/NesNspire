/*===================================================================*/
/*                                                                   */
/*                     Mapper 184 (Sunsoft-1)                        */
/*                                                                   */
/*===================================================================*/

/* One register at $6000-$7FFF: bits 0-2 the 4K of VROM at $0000, bits 4-6
   the 4K at $1000 ( the top one of the three is always 1 on the board ).
   The program is 32K, not switched. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 184                                            */
/*-------------------------------------------------------------------*/
void Map184_Init()
{
  /* Initialize Mapper */
  MapperInit = Map184_Init;

  /* Write to Mapper */
  MapperWrite = Map0_Write;

  /* Write to SRAM */
  MapperSram = Map184_Sram;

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
  ROMBANK2 = ROMLASTPAGE( 1 );
  ROMBANK3 = ROMLASTPAGE( 0 );

  /* Set PPU Banks */
  Map184_Sram( 0x6000, 0 );

  /* Set up wiring of the interrupt pin */
  K6502_Set_Int_Wiring( 1, 1 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 184 Write to SRAM Function                                */
/*-------------------------------------------------------------------*/
void Map184_Sram( WORD wAddr, BYTE byData )
{
  DWORD dwLow  = (DWORD)( byData & 0x07 ) << 2;
  DWORD dwHigh = (DWORD)( ( ( byData >> 4 ) & 0x07 ) | 0x04 ) << 2;

  (void)wAddr;
  PPUBANK[ 0 ] = VROMPAGE( dwLow + 0 );
  PPUBANK[ 1 ] = VROMPAGE( dwLow + 1 );
  PPUBANK[ 2 ] = VROMPAGE( dwLow + 2 );
  PPUBANK[ 3 ] = VROMPAGE( dwLow + 3 );
  PPUBANK[ 4 ] = VROMPAGE( dwHigh + 0 );
  PPUBANK[ 5 ] = VROMPAGE( dwHigh + 1 );
  PPUBANK[ 6 ] = VROMPAGE( dwHigh + 2 );
  PPUBANK[ 7 ] = VROMPAGE( dwHigh + 3 );
  InfoNES_SetupChr();
}
