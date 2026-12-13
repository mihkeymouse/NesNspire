/*===================================================================*/
/*                                                                   */
/*                        Mapper 160 (Pirates)                       */
/*                                                                   */
/*===================================================================*/

BYTE Map160_IRQ_Enable;
BYTE Map160_IRQ_Cnt;
BYTE Map160_IRQ_Latch;
BYTE Map160_Refresh_Type;

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 160                                            */
/*-------------------------------------------------------------------*/
void Map160_Init()
{
  /* Initialize Mapper */
  MapperInit = Map160_Init;

  /* Write to Mapper */
  MapperWrite = Map160_Write;

  /* Write to SRAM */
  MapperSram = Map0_Sram;

  /* Write to APU */
  MapperApu = Map0_Apu;

  /* Read from APU */
  MapperReadApu = Map0_ReadApu;

  /* Callback at VSync */
  MapperVSync = Map0_VSync;

  /* Callback at HSync */
  MapperHSync = Map160_HSync;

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

  /* Initialize IRQ Registers */
  Map160_IRQ_Enable = 0;
  Map160_IRQ_Cnt = 0;
  Map160_IRQ_Latch = 0;
  Map160_Refresh_Type = 0;

  /* Set up wiring of the interrupt pin */
  K6502_Set_Int_Wiring( 1, 1 ); 
}

/*-------------------------------------------------------------------*/
/*  Mapper 160 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map160_Write( WORD wAddr, BYTE byData )
{
  switch ( wAddr )
  {
    /* Set ROM Banks */
    case 0x8000:
      ROMBANK0 = ROMPAGE( byData % ROM_8K_Banks );
      break;

    case 0x8001:
      ROMBANK1 = ROMPAGE( byData % ROM_8K_Banks );
      break;

    case 0x8002:
      ROMBANK2 = ROMPAGE( byData % ROM_8K_Banks );
      break;

    case 0x9000:
      if ( byData == 0x2b )
      {
        Map160_Refresh_Type = 1;      /* Title */
      }
      else if ( byData == 0xa8 )
      {
        Map160_Refresh_Type = 2;      /* Passwd */
      }
      else if ( byData == 0x1f )
      {
        Map160_Refresh_Type = 3;      /* Game Over */
      }
      else if ( byData == 0x7c )
      {
        Map160_Refresh_Type = 4;      /* Continue */
      }
      else if ( byData == 0x18 )
      {
        Map160_Refresh_Type = 5;      /* Roulette */
      }
      else if ( byData == 0x60 )
      {
        Map160_Refresh_Type = 6;      /* Congratulation */
      }     
      else
      {
        Map160_Refresh_Type = 0;   
      }

      PPUBANK[ 0 ] = VROMPAGE( byData % VROM_1K_Banks );
      InfoNES_SetupChr();
      break;

    case 0x9001:
      PPUBANK[ 1 ] = VROMPAGE( byData % VROM_1K_Banks );
      InfoNES_SetupChr();
      break;

    case 0x9002:
      if ( Map160_Refresh_Type == 2 && byData != 0xe8 )
      {
        Map160_Refresh_Type = 0;     /* Not Passwd */
      }
      PPUBANK[ 2 ] = VROMPAGE( byData % VROM_1K_Banks );
      InfoNES_SetupChr();
      break;

    case 0x9003:
      PPUBANK[ 3 ] = VROMPAGE( byData % VROM_1K_Banks );
      InfoNES_SetupChr();
      break;

    case 0x9004:
      PPUBANK[ 4 ] = VROMPAGE( byData % VROM_1K_Banks );
      InfoNES_SetupChr();
      break;
  
    case 0x9005:
      PPUBANK[ 5 ] = VROMPAGE( byData % VROM_1K_Banks );
      InfoNES_SetupChr();
      break;

    case 0x9006:
      PPUBANK[ 6 ] = VROMPAGE( byData % VROM_1K_Banks );
      InfoNES_SetupChr();
      break;

    case 0x9007:
      PPUBANK[ 7 ] = VROMPAGE( byData % VROM_1K_Banks );
      InfoNES_SetupChr();
      break;      

    case 0xc000:
      Map160_IRQ_Cnt = Map160_IRQ_Latch;
      Map160_IRQ_Enable = Map160_IRQ_Latch;
      break;

    case 0xc001:
      Map160_IRQ_Latch = byData;
      break;

    case 0xc002:
      Map160_IRQ_Enable = 0;
      break;

    case 0xc003:
      Map160_IRQ_Cnt = byData;
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 160 H-Sync Function                                       */
/*-------------------------------------------------------------------*/
void Map160_HSync()
{
/*
 *  Callback at HSync
 *
 */
  if ( PPU_Scanline == 0 || PPU_Scanline == 239 )
  {
    if ( Map160_Refresh_Type == 1 )
    {
      PPUBANK[ 0 ] = VROMPAGE( 0x58 % VROM_1K_Banks );
      PPUBANK[ 1 ] = VROMPAGE( 0x59 % VROM_1K_Banks );
      PPUBANK[ 2 ] = VROMPAGE( 0x5a % VROM_1K_Banks );
      PPUBANK[ 3 ] = VROMPAGE( 0x5b % VROM_1K_Banks );
      PPUBANK[ 4 ] = VROMPAGE( 0x58 % VROM_1K_Banks );
      PPUBANK[ 5 ] = VROMPAGE( 0x59 % VROM_1K_Banks );
      PPUBANK[ 6 ] = VROMPAGE( 0x5a % VROM_1K_Banks );
      PPUBANK[ 7 ] = VROMPAGE( 0x5b % VROM_1K_Banks );
      InfoNES_SetupChr();
    }
    else if ( Map160_Refresh_Type == 2 )
    {
      PPUBANK[ 0 ] = VROMPAGE( 0x78 % VROM_1K_Banks );
      PPUBANK[ 1 ] = VROMPAGE( 0x79 % VROM_1K_Banks );
      PPUBANK[ 2 ] = VROMPAGE( 0x7a % VROM_1K_Banks );
      PPUBANK[ 3 ] = VROMPAGE( 0x7b % VROM_1K_Banks );
      PPUBANK[ 4 ] = VROMPAGE( 0x78 % VROM_1K_Banks );
      PPUBANK[ 5 ] = VROMPAGE( 0x79 % VROM_1K_Banks );
      PPUBANK[ 6 ] = VROMPAGE( 0x7a % VROM_1K_Banks );
      PPUBANK[ 7 ] = VROMPAGE( 0x7b % VROM_1K_Banks );
      InfoNES_SetupChr();
    }
    else if ( Map160_Refresh_Type == 3 )
    {
      PPUBANK[ 0 ] = VROMPAGE( 0x7c % VROM_1K_Banks );
      PPUBANK[ 1 ] = VROMPAGE( 0x7d % VROM_1K_Banks );
      PPUBANK[ 2 ] = VROMPAGE( 0x7e % VROM_1K_Banks );
      PPUBANK[ 3 ] = VROMPAGE( 0x7f % VROM_1K_Banks );
      PPUBANK[ 4 ] = VROMPAGE( 0x7c % VROM_1K_Banks );
      PPUBANK[ 5 ] = VROMPAGE( 0x7d % VROM_1K_Banks );
      PPUBANK[ 6 ] = VROMPAGE( 0x7e % VROM_1K_Banks );
      PPUBANK[ 7 ] = VROMPAGE( 0x7f % VROM_1K_Banks );
      InfoNES_SetupChr();
    }
    else if ( Map160_Refresh_Type == 5 )
    {
      PPUBANK[ 0 ] = VROMPAGE( 0x70 % VROM_1K_Banks );
      PPUBANK[ 1 ] = VROMPAGE( 0x71 % VROM_1K_Banks );
      PPUBANK[ 2 ] = VROMPAGE( 0x72 % VROM_1K_Banks );
      PPUBANK[ 3 ] = VROMPAGE( 0x73 % VROM_1K_Banks );
      PPUBANK[ 4 ] = VROMPAGE( 0x74 % VROM_1K_Banks );
      PPUBANK[ 5 ] = VROMPAGE( 0x75 % VROM_1K_Banks );
      PPUBANK[ 6 ] = VROMPAGE( 0x76 % VROM_1K_Banks );
      PPUBANK[ 7 ] = VROMPAGE( 0x77 % VROM_1K_Banks );
      InfoNES_SetupChr();
    }
    else if ( Map160_Refresh_Type == 6 )
    {
      PPUBANK[ 0 ] = VROMPAGE( 0x5c % VROM_1K_Banks );
      PPUBANK[ 1 ] = VROMPAGE( 0x5d % VROM_1K_Banks );
      PPUBANK[ 2 ] = VROMPAGE( 0x5e % VROM_1K_Banks );
      PPUBANK[ 3 ] = VROMPAGE( 0x5f % VROM_1K_Banks );
      PPUBANK[ 4 ] = VROMPAGE( 0x7c % VROM_1K_Banks );
      PPUBANK[ 5 ] = VROMPAGE( 0x7d % VROM_1K_Banks );
      PPUBANK[ 6 ] = VROMPAGE( 0x7e % VROM_1K_Banks );
      PPUBANK[ 7 ] = VROMPAGE( 0x7f % VROM_1K_Banks );
      InfoNES_SetupChr();
    }
  }

  if ( PPU_Scanline == 64 )
  {
    if ( Map160_Refresh_Type == 4 )
    {
      PPUBANK[ 0 ] = VROMPAGE( 0x6c % VROM_1K_Banks );
      PPUBANK[ 1 ] = VROMPAGE( 0x6d % VROM_1K_Banks );
      PPUBANK[ 2 ] = VROMPAGE( 0x6e % VROM_1K_Banks );
      PPUBANK[ 3 ] = VROMPAGE( 0x6f % VROM_1K_Banks );
      InfoNES_SetupChr();
    }
  }

  if ( PPU_Scanline == 128 )
  {
    if ( Map160_Refresh_Type == 4 )
    {
      PPUBANK[ 0 ] = VROMPAGE( 0x68 % VROM_1K_Banks );
      PPUBANK[ 1 ] = VROMPAGE( 0x69 % VROM_1K_Banks );
      PPUBANK[ 2 ] = VROMPAGE( 0x6a % VROM_1K_Banks );
      PPUBANK[ 3 ] = VROMPAGE( 0x6b % VROM_1K_Banks );
      InfoNES_SetupChr();
    }
    else if ( Map160_Refresh_Type == 5 )
    {
      PPUBANK[ 0 ] = VROMPAGE( 0x74 % VROM_1K_Banks );
      PPUBANK[ 1 ] = VROMPAGE( 0x75 % VROM_1K_Banks );
      PPUBANK[ 2 ] = VROMPAGE( 0x76 % VROM_1K_Banks );
      PPUBANK[ 3 ] = VROMPAGE( 0x77 % VROM_1K_Banks );
      PPUBANK[ 4 ] = VROMPAGE( 0x74 % VROM_1K_Banks );
      PPUBANK[ 5 ] = VROMPAGE( 0x75 % VROM_1K_Banks );
      PPUBANK[ 6 ] = VROMPAGE( 0x76 % VROM_1K_Banks );
      PPUBANK[ 7 ] = VROMPAGE( 0x77 % VROM_1K_Banks );
      InfoNES_SetupChr();
    }
  }

  if ( PPU_Scanline == 160 )
  {
    if ( Map160_Refresh_Type == 6 )
    {
      PPUBANK[ 0 ] = VROMPAGE( 0x60 % VROM_1K_Banks );
      PPUBANK[ 1 ] = VROMPAGE( 0x61 % VROM_1K_Banks );
      PPUBANK[ 2 ] = VROMPAGE( 0x5e % VROM_1K_Banks );
      PPUBANK[ 3 ] = VROMPAGE( 0x5f % VROM_1K_Banks );
      PPUBANK[ 4 ] = VROMPAGE( 0x7c % VROM_1K_Banks );
      PPUBANK[ 5 ] = VROMPAGE( 0x7d % VROM_1K_Banks );
      PPUBANK[ 6 ] = VROMPAGE( 0x7e % VROM_1K_Banks );
      PPUBANK[ 7 ] = VROMPAGE( 0x7f % VROM_1K_Banks );
      InfoNES_SetupChr();
    }
  }

  if ( Map160_IRQ_Enable )
  {
    if ( Map160_IRQ_Cnt == 0xff )
    {
      IRQ_REQ;
      Map160_IRQ_Cnt = 0;
      Map160_IRQ_Enable = 0;
    } else {
      Map160_IRQ_Cnt++;
    }
  }
}
