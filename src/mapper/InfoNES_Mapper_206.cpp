/*===================================================================*/
/*                                                                   */
/*          Mapper 206 (Namco 108 / 109 / 118, DxROM, Tengen MIMIC-1) */
/*                                                                   */
/*===================================================================*/

/* The chip the MMC3 was made after: the same two registers at $8000 and
   $8001 and the same eight bank registers, but no scanline counter, no
   mirroring register ( the cartridge's wiring, from the header ), no RAM
   at $6000 and no choice of bank layout. */

BYTE Map206_Cmd;        /* the bank register $8001 writes to */
BYTE Map206_Regs[ 8 ];

/*-------------------------------------------------------------------*/
/*  Set the banks from the eight registers                           */
/*-------------------------------------------------------------------*/
void Map206_Sync()
{
  /* Two 2K banks ( bit 0 of the number is not connected ), four 1K banks */
  PPUBANK[ 0 ] = VROMPAGE( ( Map206_Regs[ 0 ] & 0x3e ) + 0 );
  PPUBANK[ 1 ] = VROMPAGE( ( Map206_Regs[ 0 ] & 0x3e ) + 1 );
  PPUBANK[ 2 ] = VROMPAGE( ( Map206_Regs[ 1 ] & 0x3e ) + 0 );
  PPUBANK[ 3 ] = VROMPAGE( ( Map206_Regs[ 1 ] & 0x3e ) + 1 );
  PPUBANK[ 4 ] = VROMPAGE( Map206_Regs[ 2 ] & 0x3f );
  PPUBANK[ 5 ] = VROMPAGE( Map206_Regs[ 3 ] & 0x3f );
  PPUBANK[ 6 ] = VROMPAGE( Map206_Regs[ 4 ] & 0x3f );
  PPUBANK[ 7 ] = VROMPAGE( Map206_Regs[ 5 ] & 0x3f );
  InfoNES_SetupChr();

  /* $8000 and $A000 switched, the last two banks fixed */
  ROMBANK0 = ROMPAGE( Map206_Regs[ 6 ] & 0x0f );
  ROMBANK1 = ROMPAGE( Map206_Regs[ 7 ] & 0x0f );
  ROMBANK2 = ROMLASTPAGE( 1 );
  ROMBANK3 = ROMLASTPAGE( 0 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 206                                            */
/*-------------------------------------------------------------------*/
void Map206_Init()
{
  /* Initialize Mapper */
  MapperInit = Map206_Init;

  /* Write to Mapper */
  MapperWrite = Map206_Write;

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

  /* The registers as an MMC3 game expects to find them */
  Map206_Cmd = 0;
  Map206_Regs[ 0 ] = 0;
  Map206_Regs[ 1 ] = 2;
  Map206_Regs[ 2 ] = 4;
  Map206_Regs[ 3 ] = 5;
  Map206_Regs[ 4 ] = 6;
  Map206_Regs[ 5 ] = 7;
  Map206_Regs[ 6 ] = 0;
  Map206_Regs[ 7 ] = 1;
  Map206_Sync();

  /* Set up wiring of the interrupt pin */
  K6502_Set_Int_Wiring( 1, 1 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 206 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map206_Write( WORD wAddr, BYTE byData )
{
  /* Only $8000-$9FFF is decoded: even addresses pick, odd ones set */
  if ( wAddr >= 0xa000 )
    return;

  if ( wAddr & 1 )
  {
    Map206_Regs[ Map206_Cmd ] = byData;
    Map206_Sync();
  }
  else
  {
    Map206_Cmd = byData & 0x07;
  }
}
