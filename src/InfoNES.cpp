/*===================================================================*/
/*                                                                   */
/*  InfoNES.cpp : NES Emulator for Win32, Linux(x86), Linux(PS2)     */
/*                                                                   */
/*  2000/05/18  InfoNES Project ( based on pNesX )                   */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------
 * File List :
 *
 * [NES Hardware]
 *   InfoNES.cpp
 *   InfoNES.h
 *   K6502_rw.h
 *
 * [Mapper function]
 *   InfoNES_Mapper.cpp
 *   InfoNES_Mapper.h
 *
 * [The function which depends on a system]
 *   InfoNES_System_ooo.cpp (ooo is a system name. win, ...)
 *   InfoNES_System.h
 *
 * [CPU]
 *   K6502.cpp
 *   K6502.h
 *
 * [Others]
 *   InfoNES_Types.h
 *
 --------------------------------------------------------------------*/

/*-------------------------------------------------------------------*/
/*  Include files                                                    */
/*-------------------------------------------------------------------*/

#include "InfoNES.h"
#include "InfoNES_System.h"
#include "InfoNES_Mapper.h"
#include "InfoNES_pAPU.h"
#include "K6502.h"
#include "NES_Disk.h"
#include <stdint.h>
#include <stdlib.h>

NES_DATA_AT( 0 )

/*-------------------------------------------------------------------*/
/*  NES resources                                                    */
/*-------------------------------------------------------------------*/

/* RAM */
BYTE RAM[ RAM_SIZE ];

/* SRAM */
BYTE SRAM[ SRAM_SIZE ];

/* ROM */
BYTE *ROM;

/* SRAM BANK ( 8Kb ) */
BYTE *SRAMBANK;

/* ROM BANK ( 8Kb * 4 ): with K6502_ASM in K6502_arm.S, next to the
   CPU's registers */
#ifndef K6502_ASM
BYTE *ROMBANK[ 4 ];
#endif

/*-------------------------------------------------------------------*/
/*  PPU resources                                                    */
/*-------------------------------------------------------------------*/

/* PPU RAM */
BYTE PPURAM[ PPURAM_SIZE ];

/* VROM */
BYTE *VROM;

/* PPU BANK ( 1Kb * 16 ) */
BYTE *PPUBANK[ 16 ];

/* Sprite RAM */
BYTE SPRRAM[ SPRRAM_SIZE ];

/* PPU Register */
BYTE PPU_R0;
BYTE PPU_R1;
BYTE PPU_R2;
BYTE PPU_R3;
BYTE PPU_R7;

/* Vertical scroll value */
BYTE PPU_Scr_V;
BYTE PPU_Scr_V_Next;
BYTE PPU_Scr_V_Byte;
BYTE PPU_Scr_V_Byte_Next;
BYTE PPU_Scr_V_Bit;
BYTE PPU_Scr_V_Bit_Next;

/* Horizontal scroll value */
BYTE PPU_Scr_H;
BYTE PPU_Scr_H_Next;
BYTE PPU_Scr_H_Byte;
BYTE PPU_Scr_H_Byte_Next;
BYTE PPU_Scr_H_Bit;
BYTE PPU_Scr_H_Bit_Next;

/* PPU Address */
WORD PPU_Addr;

/* PPU Address */
WORD PPU_Temp;

/* The increase value of the PPU Address */
WORD PPU_Increment;

/* Current Scanline */
WORD PPU_Scanline;

/* Scanline Table */
BYTE PPU_ScanTable[ 263 ];

/* Name Table Bank */
BYTE PPU_NameTableBank;

/* Name Table Bank from the next scanline on */
BYTE PPU_NameTableBank_Next;

/* PPU_Addr was set by $2006 on a visible scanline while the screen was off */
BYTE PPU_Addr_Set_Blank;

/* Clocks of this scanline before the running K6502_Step() call */
WORD PPU_SliceClock;

/* Where in a scanline's CPU time $2006 moves the picture ( see
   InfoNES_ScrollFromAddr() ): before the middle of the picture this
   scanline is drawn from the new row, from the last clocks on the new row
   is the next scanline's */
#define SCROLL_CLOCK_THIS_LINE   69
#define SCROLL_CLOCK_NEXT_LINE  104

/* BG Base Address */
BYTE *PPU_BG_Base;

/* Sprite Base Address */
BYTE *PPU_SP_Base;

/* Sprite Height */
WORD PPU_SP_Height;

/* Sprite #0 Scanline Hit Position */
int SpriteJustHit;

/* VRAM Write Enable ( 0: Disable, 1: Enable ) */
BYTE byVramWriteEnable;

/* PPU Address and Scroll Latch Flag*/
BYTE PPU_Latch_Flag;

/* Up and Down Clipping Flag ( 0: non-clip, 1: clip ) */ 
BYTE PPU_UpDown_Clip;

/* Frame IRQ ( 0: Disabled, 1: Enabled )*/
BYTE FrameIRQ_Enable;
WORD FrameStep;

/*-------------------------------------------------------------------*/
/*  Display and Others resouces                                      */
/*-------------------------------------------------------------------*/

/* Frame Skip */
WORD FrameSkip;
WORD FrameCnt;

/* Pattern data of the 8 PPU banks as a byte a pixel ( 64 bytes a tile ):
   where ChrBank points. A bank of VROM is in ChrCache ( all of the VROM,
   developed when the cassette is loaded ), a bank of RAM in ChrBuf. */
BYTE ChrBuf[ 256 * 2 * 8 * 8 ] __attribute__((aligned(8)));
BYTE *ChrBank[ 8 ];
BYTE *ChrCache;
DWORD ChrCacheSize;
static BYTE *pbyPrevBank[ 8 ];

/* Whole sets of pattern banks under a key ( InfoNES_UseChrSet ) */
static struct
{
  DWORD adwKey[ 3 ];
  int bValid;
  BYTE *apbyPpu[ 8 ];
  BYTE *apbyChr[ 8 ];
} ChrSets[ 2 ];

/* Update flag for ChrBuf */
BYTE ChrBufUpdate;

/* Pattern RAM, developed: a page ( 1K, 64 tiles ) of the cartridge's or the
   PPU's own pattern RAM keeps its pixels here for as long as no other page
   needs the place ( the place is the page's address / 1K, modulo the number
   of places: the pages of one RAM never share one unless it has more ).
   Switching such a page into a bank is then a change of pointer, and a
   write to it develops the tile written to, not the page. */
struct ChrRamPage_tag ChrRamPage[ CHR_RAM_PAGES ];

/* Counts the writes to name table memory ( and anything else a background
   row is made from that no pointer shows ): see BgRow */
uint32_t BgGen;   /* ( never 0 once the machine is reset ) */
static BYTE ChrRamPix[ CHR_RAM_PAGES ][ 64 * 64 ] __attribute__((aligned(8)));

/* The PPU's palette in the frontend's pixels ( NesPalette's ): what a
   line's pixels index. [ PIX_BLACK ] is black. */
WORD PalTable[ 64 ];

/* The entries of PalTable written since the frontend last cleared it ( a bit each ) */
DWORD PalDirty;

/* Table for Mirroring */
BYTE PPU_MirrorTable[][ 4 ] =
{
  { NAME_TABLE0, NAME_TABLE0, NAME_TABLE1, NAME_TABLE1 },
  { NAME_TABLE0, NAME_TABLE1, NAME_TABLE0, NAME_TABLE1 },
  { NAME_TABLE1, NAME_TABLE1, NAME_TABLE1, NAME_TABLE1 },
  { NAME_TABLE0, NAME_TABLE0, NAME_TABLE0, NAME_TABLE0 },
  { NAME_TABLE0, NAME_TABLE1, NAME_TABLE2, NAME_TABLE3 },
  { NAME_TABLE0, NAME_TABLE0, NAME_TABLE0, NAME_TABLE1 }
};

/*-------------------------------------------------------------------*/
/*  APU and Pad resources                                            */
/*-------------------------------------------------------------------*/

/* APU Register */
BYTE APU_Reg[ 0x18 ];

/* APU Mute ( 0:OFF, 1:ON ) */
int APU_Mute = 0;

/* Pad data */
DWORD PAD1_Latch;
DWORD PAD2_Latch;
DWORD PAD_System;
DWORD PAD1_Bit;
DWORD PAD2_Bit;

/*-------------------------------------------------------------------*/
/*  Mapper Function                                                  */
/*-------------------------------------------------------------------*/

/* Initialize Mapper */
void (*MapperInit)();
/* Write to Mapper */
void (*MapperWrite)( WORD wAddr, BYTE byData );
/* Write to SRAM */
void (*MapperSram)( WORD wAddr, BYTE byData );
/* Write to Apu */
void (*MapperApu)( WORD wAddr, BYTE byData );
/* Read from Apu */
BYTE (*MapperReadApu)( WORD wAddr );
/* Callback at VSync */
void (*MapperVSync)();
/* Callback at HSync */
void (*MapperHSync)();
/* Callback at PPU read/write */
void (*MapperPPU)( WORD wAddr );
/* Callback at Rendering Screen 1:BG, 0:Sprite */
void (*MapperRenderScreen)( BYTE byMode );

/*-------------------------------------------------------------------*/
/*  ROM information                                                  */
/*-------------------------------------------------------------------*/

/* .nes File Header */
struct NesHeader_tag NesHeader;

/* Mapper Number */
BYTE MapperNo;
BYTE MapperSub;

/* Mirroring 0:Horizontal 1:Vertical */
BYTE ROM_Mirroring;
/* It has SRAM */
BYTE ROM_SRAM;

/* $6000-$7FFF writes: 1 when the mapper has nothing there (no handler of its own), so a write is the cartridge
   RAM's alone and the CPU stores it without a call. Set after the mapper's init; nothing to do with the battery
   bit, which says only whether the RAM is kept in a file. */
BYTE SRAM_PLAIN;
/* It has Trainer */
BYTE ROM_Trainer;
/* Four screen VRAM  */
BYTE ROM_FourScr;

/*===================================================================*/
/*                                                                   */
/*                InfoNES_Init() : Initialize InfoNES                */
/*                                                                   */
/*===================================================================*/
void InfoNES_Init()
{
/*
 *  Initialize InfoNES
 *
 *  Remarks
 *    Initialize K6502 and Scanline Table.
 */
  int nIdx;

  // Initialize 6502
  K6502_Init();

  // Initialize Scanline Table
  for ( nIdx = 0; nIdx < 263; ++nIdx )
  {
    if ( nIdx < SCAN_ON_SCREEN_START )
      PPU_ScanTable[ nIdx ] = SCAN_ON_SCREEN;
    else
    if ( nIdx < SCAN_BOTTOM_OFF_SCREEN_START )
      PPU_ScanTable[ nIdx ] = SCAN_ON_SCREEN;
    else
    if ( nIdx < SCAN_UNKNOWN_START )
      PPU_ScanTable[ nIdx ] = SCAN_ON_SCREEN;
    else
    if ( nIdx < SCAN_VBLANK_START )
      PPU_ScanTable[ nIdx ] = SCAN_UNKNOWN;
    else
      PPU_ScanTable[ nIdx ] = SCAN_VBLANK;
  }
}

/*===================================================================*/
/*                                                                   */
/*                InfoNES_Fin() : Completion treatment               */
/*                                                                   */
/*===================================================================*/
void InfoNES_Fin()
{
/*
 *  Completion treatment
 *
 *  Remarks
 *    Release resources
 */
  // Finalize pAPU
  InfoNES_pAPUDone();

  // The developed pattern data
  free( ChrCache );
  ChrCache = NULL;
  ChrCacheSize = 0;

  // Release a memory for ROM
  InfoNES_ReleaseRom();
}

/*===================================================================*/
/*                                                                   */
/*                  InfoNES_Load() : Load a cassette                 */
/*                                                                   */
/*===================================================================*/
int InfoNES_Load( const char *pszFileName )
{
/*
 *  Load a cassette
 *
 *  Parameters
 *    const char *pszFileName            (Read)
 *      File name of ROM image
 *
 *  Return values
 *     0 : It was finished normally.
 *    -1 : An error occurred.
 *
 *  Remarks
 *    Read a ROM image in the memory. 
 *    Reset InfoNES.
 */

  // Release a memory for ROM
  InfoNES_ReleaseRom();

  // Read a ROM image in the memory
  if ( InfoNES_ReadRom( pszFileName ) < 0 )
    return -1;

  // Develop the VROM's pattern data
  InfoNES_SetupChrCache();

  // Reset InfoNES
  if ( InfoNES_Reset() < 0 )
    return -1;

  // Successful
  return 0;
}

/*===================================================================*/
/*                                                                   */
/*      InfoNES_MapperNumber() : Mapper number of a .nes header      */
/*                                                                   */
/*===================================================================*/
int InfoNES_MapperNumber( const struct NesHeader_tag *pHeader )
{
/*
 *  Mapper number of a .nes header
 *
 *  Return values
 *    0-255 : Mapper number
 *    -1    : NES 2.0 header that needs a mapper number above 255 or a
 *            ROM of 4MB or more
 */
  int nMapper = pHeader->byInfo1 >> 4;
  int nIdx;

  if ( ( pHeader->byInfo2 & 0x0c ) == 0x08 )
  {
    // NES 2.0 header: bytes 8-15 are in use (and not zero), the high
    // nibble of the mapper number is valid.
    if ( ( pHeader->byReserve[ 0 ] & 0x0f ) || pHeader->byReserve[ 1 ] )
      return -1;
    nMapper |= ( pHeader->byInfo2 & 0xf0 );
  }
  else
  {
    // iNES header: the high nibble is junk if bytes 12-15 are not zero
    // (old headers with "DiskDude!" and the like in bytes 7-15).
    for ( nIdx = 4; nIdx < 8 && pHeader->byReserve[ nIdx ] == 0; ++nIdx )
      ;

    if ( nIdx == 8 )
      nMapper |= ( pHeader->byInfo2 & 0xf0 );
  }
  return nMapper;
}

/*===================================================================*/
/*                                                                   */
/*                 InfoNES_Reset() : Reset InfoNES                   */
/*                                                                   */
/*===================================================================*/
int InfoNES_Reset()
{
/*
 *  Reset InfoNES
 *
 *  Return values
 *     0 : Normally
 *    -1 : Non support mapper
 *
 *  Remarks
 *    Initialize Resources, PPU and Mapper.
 *    Reset CPU.
 */

  int nIdx;

  /*-------------------------------------------------------------------*/
  /*  Get information on the cassette                                  */
  /*-------------------------------------------------------------------*/

  // Get Mapper Number
  nIdx = InfoNES_MapperNumber( &NesHeader );
  if ( nIdx < 0 )
  {
    InfoNES_MessageBox( "This NES 2.0 ROM is not supported.\n" );
    return -1;
  }
  MapperNo = (BYTE)nIdx;
  MapperSub = ( ( NesHeader.byInfo2 & 0x0c ) == 0x08 ) ? ( NesHeader.byReserve[ 0 ] >> 4 ) : 0;

  // Get information on the ROM
  ROM_Mirroring = NesHeader.byInfo1 & 1;
  ROM_SRAM = NesHeader.byInfo1 & 2;
  ROM_Trainer = NesHeader.byInfo1 & 4;
  ROM_FourScr = NesHeader.byInfo1 & 8;

  /*-------------------------------------------------------------------*/
  /*  Initialize resources                                             */
  /*-------------------------------------------------------------------*/

  // Clear RAM
  InfoNES_MemorySet( RAM, 0, sizeof RAM );

  // Reset frame skip and frame count
  FrameSkip = 0;
  FrameCnt = 0;

#if 0
  // Reset work frame
  WorkFrame = DoubleFrame[ 0 ];
  WorkFrameIdx = 0;
#endif

  // Reset update flag of ChrBuf
  ChrBufUpdate = 0xff;
  InfoNES_MemorySet( ChrRamPage, 0, sizeof ChrRamPage );
  ChrSets[ 0 ].bValid = ChrSets[ 1 ].bValid = 0;
  for ( nIdx = 0; nIdx < 8; ++nIdx )
  {
    pbyPrevBank[ nIdx ] = NULL;
    ChrBank[ nIdx ] = ChrBuf + ( nIdx << 12 );
  }

  // Reset palette table
  InfoNES_MemorySet( PalTable, 0, sizeof PalTable );
  PalDirty = 0xffffffff;

  // Reset APU register
  InfoNES_MemorySet( APU_Reg, 0, sizeof APU_Reg );

  // Reset joypad
  PAD1_Latch = PAD2_Latch = PAD_System = 0;
  PAD1_Bit = PAD2_Bit = 0;

  /*-------------------------------------------------------------------*/
  /*  Initialize PPU                                                   */
  /*-------------------------------------------------------------------*/

  InfoNES_SetupPPU();

  /*-------------------------------------------------------------------*/
  /*  Initialize pAPU                                                  */
  /*-------------------------------------------------------------------*/

  InfoNES_pAPUInit();

  /*-------------------------------------------------------------------*/
  /*  Initialize Mapper                                                */
  /*-------------------------------------------------------------------*/

  // Bank counts and masks for ROMPAGE() and VROMPAGE()
  InfoNES_SetupBanks();

  // Get Mapper Table Index
  for ( nIdx = 0; MapperTable[ nIdx ].nMapperNo != -1; ++nIdx )
  {
    if ( MapperTable[ nIdx ].nMapperNo == MapperNo )
      break;
  }

  // ( 20 is the Disk System: a .fds file's, not a cartridge's )
  if ( MapperTable[ nIdx ].nMapperNo == -1 || ( MapperNo == 20 && NesDisk_Sides() == 0 ) )
  {
    // Non support mapper
    InfoNES_MessageBox( "Mapper #%d is unsupported.\n", MapperNo );
    return -1;
  }

  // Set up a mapper initialization function
  MapperTable[ nIdx ].pMapperInit();
  SRAM_PLAIN = ( MapperSram == Map0_Sram );

  /*-------------------------------------------------------------------*/
  /*  Reset CPU                                                        */
  /*-------------------------------------------------------------------*/

  K6502_Reset();

  // Successful
  return 0;
}

/*===================================================================*/
/*                                                                   */
/*                InfoNES_SetupPPU() : Initialize PPU                */
/*                                                                   */
/*===================================================================*/
void InfoNES_SetupPPU()
{
/*
 *  Initialize PPU
 *
 */
  int nPage;

  // Clear PPU and Sprite Memory
  InfoNES_MemorySet( PPURAM, 0, sizeof PPURAM );
  InfoNES_MemorySet( SPRRAM, 0, sizeof SPRRAM );
  SprDirty = 1;

  // Reset PPU Register
  PPU_R0 = PPU_R1 = PPU_R2 = PPU_R3 = PPU_R7 = 0;

  // Reset latch flag
  PPU_Latch_Flag = 0;

  // Reset up and down clipping flag
  PPU_UpDown_Clip = 0;

  FrameStep = 0;
  FrameIRQ_Enable = 0;

  // Reset Scroll values
  PPU_Scr_V = PPU_Scr_V_Next = PPU_Scr_V_Byte = PPU_Scr_V_Byte_Next = PPU_Scr_V_Bit = PPU_Scr_V_Bit_Next = 0;
  PPU_Scr_H = PPU_Scr_H_Next = PPU_Scr_H_Byte = PPU_Scr_H_Byte_Next = PPU_Scr_H_Bit = PPU_Scr_H_Bit_Next = 0;

  // Reset PPU address
  PPU_Addr = 0;
  PPU_Temp = 0;

  // Reset scanline
  PPU_Scanline = 0;

  // Reset hit position of sprite #0 
  SpriteJustHit = 0;

  // Reset information on PPU_R0
  PPU_Increment = 1;
  PPU_NameTableBank = PPU_NameTableBank_Next = NAME_TABLE0;
  PPU_Addr_Set_Blank = 0;
  PPU_SliceClock = 0;
  PPU_BG_Base = ChrBuf;
  PPU_SP_Base = ChrBuf + 256 * 64;
  PPU_SP_Height = 8;

  // Reset PPU banks
  for ( nPage = 0; nPage < 16; ++nPage )
    PPUBANK[ nPage ] = &PPURAM[ nPage * 0x400 ];

  /* Mirroring of Name Table */
  InfoNES_Mirroring( ROM_Mirroring );

  /* Reset VRAM Write Enable */
  byVramWriteEnable = ( NesHeader.byVRomSize == 0 ) ? 1 : 0;
}

/*===================================================================*/
/*                                                                   */
/*       InfoNES_Mirroring() : Set up a Mirroring of Name Table      */
/*                                                                   */
/*===================================================================*/
void InfoNES_Mirroring( int nType )
{
/*
 *  Set up a Mirroring of Name Table
 *
 *  Parameters
 *    int nType          (Read)
 *      Mirroring Type
 *        0 : Horizontal
 *        1 : Vertical
 *        2 : One Screen 0x2400
 *        3 : One Screen 0x2000
 *        4 : Four Screen
 *        5 : Special for Mapper #233
 */

  // A cartridge with its own RAM for four name tables has them wired:
  // nothing the mapper's mirroring register says changes that
  if ( ROM_FourScr )
    nType = 4;

  PPUBANK[ NAME_TABLE0 ] = &PPURAM[ PPU_MirrorTable[ nType ][ 0 ] * 0x400 ];
  PPUBANK[ NAME_TABLE1 ] = &PPURAM[ PPU_MirrorTable[ nType ][ 1 ] * 0x400 ];
  PPUBANK[ NAME_TABLE2 ] = &PPURAM[ PPU_MirrorTable[ nType ][ 2 ] * 0x400 ];
  PPUBANK[ NAME_TABLE3 ] = &PPURAM[ PPU_MirrorTable[ nType ][ 3 ] * 0x400 ];
}

/*===================================================================*/
/*                                                                   */
/*              InfoNES_Main() : The main loop of InfoNES            */
/*                                                                   */
/*===================================================================*/
void InfoNES_Main()
{
/*
 *  The main loop of InfoNES
 *
 */

  // Initialize InfoNES
  InfoNES_Init();

  // Main loop
  while ( 1 )
  {
    /*-------------------------------------------------------------------*/
    /*  To the menu screen                                               */
    /*-------------------------------------------------------------------*/
    if ( InfoNES_Menu() == -1 )
      break;  // Quit
    
    /*-------------------------------------------------------------------*/
    /*  Start a NES emulation                                            */
    /*-------------------------------------------------------------------*/
    InfoNES_Cycle();
  }

  // Completion treatment
  InfoNES_Fin();
}

/*===================================================================*/
/*                                                                   */
/*              InfoNES_Cycle() : The loop of emulation              */
/*                                                                   */
/*===================================================================*/
/* Where the pieces lie in the 4K ( InfoNES_Types.h ). Opcode n's slot is at 512 + 64 * ( n & 63 ), and the
   opcodes games run most leave these stretches to others: 576-831, 1600-2559, 2624-2879, 3264-3583
   ( measured over six games; K6502_arm.S with -DK6502_ASM_PROFILE lists the opcodes' shares ). What runs on
   every scanline and is small goes there: H-Sync and the loop ( sync ), the screen copy ( video, turn: in
   NES_Video.cpp ), the frontend's line ( front ), the mapper's calls ( mapper ). The renderer itself ( core )
   is larger than the 4K and lies over all of it. */
NES_HOT_PIECE( core, 0 )
NES_HOT_PIECE( latch, 0 )
NES_HOT_PIECE( sync, 1600 )

NES_HOT_IN( sync ) void InfoNES_Cycle()
{
/*
 *  The loop of emulation
 *
 */

#if 0
  // Set the PPU adress to the buffered value
  if ( ( PPU_R1 & R1_SHOW_SP ) || ( PPU_R1 & R1_SHOW_SCR ) )
		PPU_Addr = PPU_Temp;
#endif

  // Emulation loop
  for (;;)
  {    
    int nStep;

    // Set a flag if a scanning line is a hit in the sprite #0
    if ( SpriteJustHit == PPU_Scanline &&
      PPU_ScanTable[ PPU_Scanline ] == SCAN_ON_SCREEN )
    {
      // # of Steps to execute before sprite #0 hit
      nStep = SPRRAM[ SPR_X ] * STEP_PER_SCANLINE / NES_DISP_WIDTH;

      // Execute instructions
      K6502_Step( nStep );

      // Set a sprite hit flag
      if ( ( PPU_R1 & R1_SHOW_SP ) && ( PPU_R1 & R1_SHOW_SCR ) )
        PPU_R2 |= R2_HIT_SP;

      // ( No NMI here: $2000 bit 6 is the PPU's master/slave pin switch,
      //   not "NMI on sprite #0 hit". The PPU has no such interrupt. )

      // Execute instructions
      PPU_SliceClock = nStep;
      K6502_Step( STEP_PER_SCANLINE - nStep );
      PPU_SliceClock = 0;
    }
    else
    {
      // Execute instructions
      K6502_Step( STEP_PER_SCANLINE );
    }

    // Frame IRQ in H-Sync
    FrameStep += STEP_PER_SCANLINE;
    if ( FrameStep > STEP_PER_FRAME && FrameIRQ_Enable )
    {
      FrameStep %= STEP_PER_FRAME;
      IRQ_REQ;
      APU_Reg[ 0x15 ] |= 0x40;
    }

    // A mapper function in H-Sync
    MapperHSync();
    
    // A function in H-Sync
    if ( InfoNES_HSync() == -1 )
      return;  // To the menu screen

    // HSYNC Wait
    InfoNES_Wait();
  }
}

/*===================================================================*/
/*                                                                   */
/*              InfoNES_HSync() : A function in H-Sync               */
/*                                                                   */
/*===================================================================*/
NES_HOT_IN( sync ) int InfoNES_HSync()
{
/*
 *  A function in H-Sync
 *
 *  Return values
 *    0 : Normally
 *   -1 : Exit an emulation
 */

  /*-------------------------------------------------------------------*/
  /*  The frame starts where the PPU's address latch says              */
  /*-------------------------------------------------------------------*/
  if ( PPU_Scanline == 0 )
    InfoNES_ScrollFromTemp();

  /*-------------------------------------------------------------------*/
  /*  Render a scanline                                                */
  /*-------------------------------------------------------------------*/
  if ( FrameCnt == 0 &&
       PPU_ScanTable[ PPU_Scanline ] == SCAN_ON_SCREEN )
  {
    InfoNES_DrawLine();
  }

  /*-------------------------------------------------------------------*/
  /*  Set new scroll values                                            */
  /*-------------------------------------------------------------------*/
  PPU_Scr_V      = PPU_Scr_V_Next;
  PPU_Scr_V_Byte = PPU_Scr_V_Byte_Next;
  PPU_Scr_V_Bit  = PPU_Scr_V_Bit_Next;

  PPU_Scr_H      = PPU_Scr_H_Next;
  PPU_Scr_H_Byte = PPU_Scr_H_Byte_Next;
  PPU_Scr_H_Bit  = PPU_Scr_H_Bit_Next;

  PPU_NameTableBank = PPU_NameTableBank_Next;

  /*-------------------------------------------------------------------*/
  /*  Next Scanline                                                    */
  /*-------------------------------------------------------------------*/
  PPU_Scanline = ( PPU_Scanline == SCAN_VBLANK_END ) ? 0 : PPU_Scanline + 1;

  /*-------------------------------------------------------------------*/
  /*  Operation in the specific scanning line                          */
  /*-------------------------------------------------------------------*/
  switch ( PPU_Scanline )
  {
    case SCAN_TOP_OFF_SCREEN:
      // Reset a PPU status
      PPU_R2 = 0;

      // Set up a character data
      if ( NesHeader.byVRomSize == 0 && FrameCnt == 0 )
        InfoNES_SetupChr();

      // Get position of sprite #0
      InfoNES_GetSprHitY();
      break;

    case SCAN_UNKNOWN_START:
      if ( FrameCnt == 0 )
      {
        // Transfer the contents of work frame on the screen
        InfoNES_LoadFrame();
        
#if 0
        // Switching of the double buffer
        WorkFrameIdx = 1 - WorkFrameIdx;
        WorkFrame = DoubleFrame[ WorkFrameIdx ];
#endif
      }
      break;

    case SCAN_VBLANK_START:
      // FrameCnt + 1
      FrameCnt = ( FrameCnt >= FrameSkip ) ? 0 : FrameCnt + 1;

      // Set a V-Blank flag
      PPU_R2 = R2_IN_VBLANK;

      // ( The first/second write switch of $2005/$2006 is not touched
      //   here: only a read of $2002 resets it. A program caught by the
      //   V-Blank between its two $2006 writes goes on with the second. )

      // pAPU Sound function in V-Sync
      if ( !APU_Mute )
        InfoNES_pAPUVsync();

      // A mapper function in V-Sync
      MapperVSync();

      // Get the condition of the joypad
      InfoNES_PadState( &PAD1_Latch, &PAD2_Latch, &PAD_System );
      
      // NMI on V-Blank
      if ( PPU_R0 & R0_NMI_VB )
        NMI_REQ;

      // Exit an emulation if a QUIT button is pushed
      if ( PAD_PUSH( PAD_System, PAD_SYS_QUIT ) )
        return -1;  // Exit an emulation      
      
      break;
  }

  // Successful
  return 0;
}

/*===================================================================*/
/*                                                                   */
/*   InfoNES_ScrollFromTemp(), InfoNES_ScrollFromAddr() :            */
/*           The scroll position from the PPU's address registers    */
/*                                                                   */
/*===================================================================*/

/*
 *  The PPU has no scroll registers. It has an address latch ( PPU_Temp,
 *  "t" ) that $2000, $2005 and $2006 write parts of, and the address it
 *  fetches tiles from ( "v", the PPU_Addr of $2007 ): coarse X in bits 0-4,
 *  coarse Y in 5-9, name table in 10-11, fine Y in 12-14. At the start of
 *  a frame v is loaded from t, and at the start of every scanline its
 *  horizontal bits are again; the second write to $2006 loads all of v at
 *  once, which is how games restart the picture from another row in the
 *  middle of a frame ( a status bar below the playfield ).
 *
 *  InfoNES_DrawLine() wants the scroll as an offset from the top of the
 *  frame ( PPU_Scr_V + PPU_Scanline is the row it draws, with the name
 *  table switching at row 240 ), so these two turn "this row on that
 *  scanline" into such an offset.
 */
static void InfoNES_SetScrollRow( int nRow, int nNameTable, int nLine )
{
/*
 *  Scanline nLine and the ones after it show pixel row nRow ( 0-255 ) of
 *  name table nNameTable and what follows
 */
  int nScrV;

  if ( nRow > 239 )
  {
    // Rows 30 and 31 are the attribute table read as tiles, then the same
    // name table again from row 0: garbage for 16 - ( nRow - 240 ) lines
    // on the real thing, here the last rows of the other name table
    nRow -= 16;
    nNameTable ^= NAME_TABLE_V_MASK;
  }

  nScrV = nRow - nLine;
  if ( nScrV < 0 )
  {
    // InfoNES_DrawLine() is past row 240 on that line and will have
    // switched name tables
    nScrV += 240;
    nNameTable ^= NAME_TABLE_V_MASK;
  }

  PPU_Scr_V_Next      = (BYTE)nScrV;
  PPU_Scr_V_Byte_Next = (BYTE)( nScrV >> 3 );
  PPU_Scr_V_Bit_Next  = (BYTE)( nScrV & 7 );
  PPU_NameTableBank_Next = (BYTE)nNameTable;
}

void InfoNES_ScrollFromTemp()
{
/*
 *  Start of a frame: called at the H-Sync of scanline 0, before it is drawn
 */
  InfoNES_SetScrollRow( ( ( PPU_Temp >> 5 ) & 0x1f ) * 8 + ( ( PPU_Temp >> 12 ) & 7 ),
                        NAME_TABLE0 + ( ( PPU_Temp >> 10 ) & 3 ), 0 );

  // Coarse X; the fine X of $2005 is not part of the latch
  PPU_Scr_H_Byte_Next = (BYTE)( PPU_Temp & 0x1f );
  PPU_Scr_H_Next      = (BYTE)( ( PPU_Scr_H_Byte_Next << 3 ) | PPU_Scr_H_Bit_Next );

  // From this scanline on
  PPU_Scr_V      = PPU_Scr_V_Next;
  PPU_Scr_V_Byte = PPU_Scr_V_Byte_Next;
  PPU_Scr_V_Bit  = PPU_Scr_V_Bit_Next;
  PPU_Scr_H      = PPU_Scr_H_Next;
  PPU_Scr_H_Byte = PPU_Scr_H_Byte_Next;
  PPU_Scr_H_Bit  = PPU_Scr_H_Bit_Next;
  PPU_NameTableBank = PPU_NameTableBank_Next;

  PPU_Addr_Set_Blank = 0;
}

void InfoNES_ScrollFromAddr()
{
/*
 *  $2006 was written for the second time on a visible scanline, or the
 *  screen was turned on again after that: the picture goes on from
 *  PPU_Addr's row.
 *
 *  From which scanline depends on when in the scanline. The CPU time of
 *  scanline n ( the K6502_Step() calls before n is drawn ) starts where
 *  the mapper's H-Sync is, at the end of the picture of scanline n - 1:
 *  first the 26 clocks of the horizontal blank before scanline n, then
 *  the 86 of its picture, at the end of which the PPU goes one row down.
 *    - in that blank: scanline n already starts at the new row;
 *    - during the picture: the rest of scanline n does ( drawn whole
 *      here if that is most of it ), n + 1 is one row further;
 *    - after it ( the blank a game aims for, the last clocks here ):
 *      n + 1 starts at the new row.
 *  With the screen off the PPU does not go down a row, which is why
 *  turning it on again comes here too.
 */
  int nRow       = ( ( PPU_Addr >> 5 ) & 0x1f ) * 8 + ( ( PPU_Addr >> 12 ) & 7 );
  int nNameTable = NAME_TABLE0 + ( ( PPU_Addr >> 10 ) & 3 );
  int nClock     = PPU_SliceClock + g_wPassedClocks;

  PPU_Scr_H_Byte_Next = (BYTE)( PPU_Addr & 0x1f );
  PPU_Scr_H_Next      = (BYTE)( ( PPU_Scr_H_Byte_Next << 3 ) | PPU_Scr_H_Bit_Next );

  if ( nClock >= SCROLL_CLOCK_NEXT_LINE )
  {
    InfoNES_SetScrollRow( nRow, nNameTable, PPU_Scanline + 1 );
  }
  else
  {
    InfoNES_SetScrollRow( nRow, nNameTable, PPU_Scanline );

    if ( nClock < SCROLL_CLOCK_THIS_LINE )
    {
      // This scanline too
      PPU_Scr_V      = PPU_Scr_V_Next;
      PPU_Scr_V_Byte = PPU_Scr_V_Byte_Next;
      PPU_Scr_V_Bit  = PPU_Scr_V_Bit_Next;
      PPU_Scr_H      = PPU_Scr_H_Next;
      PPU_Scr_H_Byte = PPU_Scr_H_Byte_Next;
      PPU_Scr_H_Bit  = PPU_Scr_H_Bit_Next;
      PPU_NameTableBank = PPU_NameTableBank_Next;
    }
  }
}

/*===================================================================*/
/*                                                                   */
/*              InfoNES_DrawLine() : Render a scanline               */
/*                                                                   */
/*===================================================================*/

/* A word of pixels read or written through any pointer */
typedef uint32_t __attribute__((may_alias)) PIXWORD;

/* The attribute's two bits in each of a word's four pixels */
static const uint32_t AttrWord[ 4 ] = { 0x00000000, 0x04040404, 0x08080808, 0x0c0c0c0c };

/* The scanline being drawn, a byte a pixel: 33 background tiles from
   LINE_PAD ( each on a word boundary, or a byte past it ), of which the
   256 pixels from the fine scroll on are shown. A pixel is an index into PalTable:
     0-15   background ( bits 2-3 the attribute; bits 0-1 == 0: the backdrop )
     16-31  sprite
     PIX_BLACK  black ( a clipped column or line, the screen switched off ) */
#define LINE_PAD 8
static BYTE LineBufs[ 2 ][ LINE_PAD + 33 * 8 + 8 + 16 ] __attribute__((aligned(8)));

/* A line is drawn into the one the line before was not: the frontend may
   keep a line's pixels until the one after the next is drawn */
#define LineBuf  LineBufs[ PPU_Scanline & 1 ]

/* The line's sprites before they go over the background: 0 where there
   is none, else colour (bits 0-3) and 0x80 for one in front of the
   background. Kept all zero between lines. */
/* The line's sprite pixels before they go over the background: all 0
   between lines. Used from the offset the line has in a word, so that a
   pixel of the line and its sprite pixel are at the same place in a word;
   in blocks of 8 from there ( SPR_BLOCKS of them hold any sprite ). */
#define SPR_BLOCKS 34
static BYTE SprBuf[ SPR_BLOCKS * 8 ] __attribute__((aligned(8)));

/* The sprites on each scanline, a bit a sprite ( sprite 0: bit 0 of
   [ 0 ] ). Made again from SPRRAM when it or the sprites' height has
   changed ( SprDirty ). */
static uint32_t SprLine[ NES_DISP_HEIGHT ][ 2 ];
BYTE SprDirty;

NES_HOT_IN( core ) static void InfoNES_SetupSprLines()
{
  int nHeight = PPU_SP_Height;

  InfoNES_MemorySet( SprLine, 0, sizeof SprLine );
  for ( int nIdx = 0; nIdx < 64; ++nIdx )
  {
    int nY = SPRRAM[ ( nIdx << 2 ) + SPR_Y ] + 1;
    int nEnd = nY + nHeight;
    if ( nEnd > NES_DISP_HEIGHT ) nEnd = NES_DISP_HEIGHT;
    uint32_t dwBit = (uint32_t)1 << ( nIdx & 31 );
    for ( ; nY < nEnd; ++nY )
      SprLine[ nY ][ nIdx >> 5 ] |= dwBit;
  }
  SprDirty = 0;
}

/* A row of background tiles as it was last looked up: for each of the 33
   tiles of a scanline where its pixels are ( the row 0 of the tile in its
   pattern bank ) and its attribute word. The seven other scanlines of the
   row are drawn from this, without reading the name and attribute tables
   again, as long as nothing it was made from has changed: the scroll's
   tile, the name tables and pattern banks in place, and the name tables'
   contents ( BgGen ). The pixels themselves are read every time. */
struct BgCell_tag
{
  const BYTE *pbyTile;
  uint32_t dwAttr;
};

/* 0: every scanline is looked up afresh ( tests/rowcache.sh compares the
   pictures of the two ) */
#ifndef NES_BG_ROW_CACHE
#define NES_BG_ROW_CACHE 1
#endif

/* A row of an MMC2 or MMC4 game is kept too. The mapper switches the
   pattern banks when it sees tile $FD or $FE fetched; the tiles behind one
   are then from the other bank, which the kept pointers say ( a bank of
   VROM has its pixels at one place for good: ChrCache ). What the mapper
   was told is kept as well and told again after a scanline drawn from the
   row, so that it ends the line as it would have. All of this holds while
   the line starts with the same banks in place and the mapper's registers
   are the same: its register writes count BgGen up. */
#define BG_ROW_EVENTS 8

static struct
{
  uint32_t dwGen;             /* BgGen when it was made; 0: never */
  uint32_t dwPlace;           /* nX | nY << 8 */
  const BYTE *apbyName[ 2 ];  /* the left and the right name table */
  const BYTE *apbyBank[ 4 ];  /* the background's pattern banks */
  uint32_t nEvents;           /* the MMC2 and MMC4 latches: what the mapper was told on the way */
  WORD awEvent[ BG_ROW_EVENTS ];
  struct BgCell_tag aCell[ 33 ];
} BgRow NES_DATA_IN( row );
NES_DATA_PIECE( row, 1312 )

/* One background tile's row to pOut. bBuild: its place goes into BgRow
   as well.
   bLatch: the mapper watches the fetches of tiles $FD and $FE ( the MMC2
   and MMC4 latches ) and may switch the pattern banks after one; it is
   told when the tile is not the one it was told last on this line. */
#define BG_TILE( dwAttr ) \
  { \
    unsigned nTile = *pbyNameTable++; \
    const BYTE *pbyTile = ppBank[ nTile >> 6 ] + ( ( nTile & 63 ) << 6 ); \
    const PIXWORD *pRow = (const PIXWORD *)( pbyTile + nYBit ); \
    if ( bBuild ) \
    { \
      pCell->pbyTile = pbyTile; \
      pCell->dwAttr = ( dwAttr ); \
      ++pCell; \
    } \
    pOut[ 0 ] = pRow[ 0 ] | ( dwAttr ); \
    pOut[ 1 ] = pRow[ 1 ] | ( dwAttr ); \
    pOut += 2; \
    if ( bLatch && __builtin_expect( nTile - 0xfd < 2, 0 ) && nTile != nLatch ) \
    { \
      /* Callback at PPU read/write: the pattern table address of the row */ \
      nLatch = nTile; \
      if ( bBuild ) \
      { \
        if ( nEvents < BG_ROW_EVENTS ) \
          BgRow.awEvent[ nEvents ] = (WORD)( ( nTable << 10 ) + ( nTile << 4 ) ); \
        ++nEvents; \
      } \
      MapperPPU( (WORD)( ( nTable << 10 ) + ( nTile << 4 ) + ( nYBit >> 2 ) ) ); \
    } \
  }

/* The attribute of the two tiles nX and nX ^ 1 */
#define BG_ATTR( nX )  AttrWord[ ( pAttrBase[ ( nX ) >> 2 ] >> ( ( ( nX ) & 2 ) + nY4 ) ) & 3 ]

/* Background tiles nX0..nX1-1 of one name table row into pOut, 8 pixels
   each */
#define BG_RUN( pbyTiles, pbyAttrs, nX0, nX1 ) \
  { \
    const BYTE *pbyNameTable = ( pbyTiles ); \
    const BYTE *pAttrBase = ( pbyAttrs ); \
    int nRunX = ( nX0 ), nRunEnd = ( nX1 ); \
    if ( ( nRunX & 1 ) && nRunX < nRunEnd ) \
    { \
      uint32_t dwAttr = BG_ATTR( nRunX ); \
      BG_TILE( dwAttr ); \
      ++nRunX; \
    } \
    for ( ; nRunX + 1 < nRunEnd; nRunX += 2 ) \
    { \
      uint32_t dwAttr = BG_ATTR( nRunX ); \
      BG_TILE( dwAttr ); \
      BG_TILE( dwAttr ); \
    } \
    if ( nRunX < nRunEnd ) \
    { \
      uint32_t dwAttr = BG_ATTR( nRunX ); \
      BG_TILE( dwAttr ); \
    } \
  }

NES_HOT_IN( core ) static void InfoNES_DrawBgBuild();
NES_HOT_IN( latch ) static void InfoNES_DrawBgBuildLatch();

static inline __attribute__((always_inline)) void InfoNES_DrawBg( const int bLatch, const int bBuild )
{
  int nNameTable = PPU_NameTableBank;
  int nY = PPU_Scr_V_Byte + ( PPU_Scanline >> 3 );
  int nYBit = PPU_Scr_V_Bit + ( PPU_Scanline & 7 );
  int nTable = ( PPU_R0 & R0_BG_ADDR ) ? 4 : 0;

  if ( nYBit > 7 )
  {
    ++nY;
    nYBit &= 7;
  }
  nYBit <<= 3;

  if ( nY > 29 )
  {
    // Next NameTable (An up-down direction)
    nNameTable ^= NAME_TABLE_V_MASK;
    nY -= 30;
  }

  int nX = PPU_Scr_H_Byte;
  int nY4 = ( ( nY & 2 ) << 1 );
  PIXWORD *pOut = (PIXWORD *)( LineBuf + LINE_PAD );
  BYTE **ppBank = &ChrBank[ nTable ];
  unsigned nLatch = 0;
  struct BgCell_tag *pCell = BgRow.aCell;

  unsigned nEvents = 0;

  if ( NES_BG_ROW_CACHE &&
       ( !bLatch || ( ChrCache != NULL && ( MapperPPU == Map9_PPU || MapperPPU == Map10_PPU ) ) ) )
  {
    const BYTE *pbyLeft = PPUBANK[ nNameTable ];
    const BYTE *pbyRight = PPUBANK[ nNameTable ^ NAME_TABLE_H_MASK ];
    const uint32_t dwPlace = (uint32_t)nX | ( (uint32_t)nY << 8 );

    if ( !bBuild )
    {
      // The row as it was looked up for the scanline before?
      if ( BgRow.dwGen != BgGen || BgRow.dwPlace != dwPlace ||
           BgRow.apbyName[ 0 ] != pbyLeft || BgRow.apbyName[ 1 ] != pbyRight ||
           BgRow.apbyBank[ 0 ] != ppBank[ 0 ] || BgRow.apbyBank[ 1 ] != ppBank[ 1 ] ||
           BgRow.apbyBank[ 2 ] != ppBank[ 2 ] || BgRow.apbyBank[ 3 ] != ppBank[ 3 ] )
      {
        // No: look it up, drawing
        if ( bLatch )
          InfoNES_DrawBgBuildLatch();
        else
          InfoNES_DrawBgBuild();
        return;
      }

      const struct BgCell_tag *pFrom = BgRow.aCell;
      const struct BgCell_tag *const pEnd = pFrom + 33;
      do
      {
        const PIXWORD *pRow = (const PIXWORD *)( pFrom->pbyTile + nYBit );
        const uint32_t dwAttr = pFrom->dwAttr;
        pOut[ 0 ] = pRow[ 0 ] | dwAttr;
        pOut[ 1 ] = pRow[ 1 ] | dwAttr;
        pOut += 2;
      } while ( ++pFrom != pEnd );

      // The mapper hears what it heard when the row was looked up
      if ( bLatch )
        for ( unsigned nEvent = 0; nEvent < BgRow.nEvents; ++nEvent )
          MapperPPU( (WORD)( BgRow.awEvent[ nEvent ] + ( nYBit >> 2 ) ) );
      return;
    }

    BgRow.dwGen = BgGen;
    BgRow.dwPlace = dwPlace;
    BgRow.apbyName[ 0 ] = pbyLeft;
    BgRow.apbyName[ 1 ] = pbyRight;
    BgRow.apbyBank[ 0 ] = ppBank[ 0 ];
    BgRow.apbyBank[ 1 ] = ppBank[ 1 ];
    BgRow.apbyBank[ 2 ] = ppBank[ 2 ];
    BgRow.apbyBank[ 3 ] = ppBank[ 3 ];
  }

  // The left table: from the scroll's tile to its right edge
  BG_RUN( PPUBANK[ nNameTable ] + nY * 32 + nX, PPUBANK[ nNameTable ] + 0x3c0 + ( nY / 4 ) * 8, nX, 32 );

  // Holizontal Mirror
  nNameTable ^= NAME_TABLE_H_MASK;

  // The right table: its first tiles, the last one shown in part
  BG_RUN( PPUBANK[ nNameTable ] + nY * 32, PPUBANK[ nNameTable ] + 0x3c0 + ( nY / 4 ) * 8, 0, nX + 1 );

  (void)nLatch;
  (void)pCell;

  if ( bBuild )
  {
    // ( more told than there is room to keep: the row is looked up every time )
    BgRow.nEvents = nEvents;
    if ( nEvents > BG_ROW_EVENTS )
      BgRow.dwGen = 0;
  }
}

NES_HOT_IN( core ) static __attribute__((noinline)) void InfoNES_DrawBgBuild()
{
  InfoNES_DrawBg( 0, 1 );
}

NES_HOT_IN( latch ) static __attribute__((noinline)) void InfoNES_DrawBgBuildLatch()
{
  InfoNES_DrawBg( 1, 1 );
}

NES_HOT_IN( latch ) static __attribute__((noinline)) void InfoNES_DrawBgLatch()
{
  InfoNES_DrawBg( 1, 0 );
}

NES_HOT_IN( core ) void InfoNES_DrawLine()
{
/*
 *  Render a scanline
 *
 */

  BYTE *pLine = LineBuf + LINE_PAD;

  /*-------------------------------------------------------------------*/
  /*  Render Background                                                */
  /*-------------------------------------------------------------------*/

  /* MMC5 VROM switch */
  MapperRenderScreen( 1 );

  // Clear a scanline if screen is off
  if ( !( PPU_R1 & R1_SHOW_SCR ) )
  {
    InfoNES_MemorySet( pLine, PIX_BLACK, NES_DISP_WIDTH );
  }
  else
  {
    if ( MapperPPU != Map0_PPU )
      InfoNES_DrawBgLatch();
    else
      InfoNES_DrawBg( 0, 0 );

    // The 256 pixels shown start at the fine scroll ( at an odd address for
    // an odd one: InfoNES_LineOut() takes either )
    pLine += PPU_Scr_H_Bit;

    /*-------------------------------------------------------------------*/
    /*  Backgroud Clipping                                               */
    /*-------------------------------------------------------------------*/
    if ( !( PPU_R1 & R1_CLIP_BG ) )
    {
      pLine[ 0 ] = pLine[ 1 ] = pLine[ 2 ] = pLine[ 3 ] = pLine[ 4 ] = pLine[ 5 ] = pLine[ 6 ] = pLine[ 7 ] = PIX_BLACK;
    }

    /*-------------------------------------------------------------------*/
    /*  Clear a scanline if up and down clipping flag is set             */
    /*-------------------------------------------------------------------*/
    if ( PPU_UpDown_Clip && 
       ( SCAN_ON_SCREEN_START > PPU_Scanline || PPU_Scanline > SCAN_BOTTOM_OFF_SCREEN_START ) )
    {
      InfoNES_MemorySet( pLine, PIX_BLACK, NES_DISP_WIDTH );
    }  
  }

  /*-------------------------------------------------------------------*/
  /*  Render a sprite                                                  */
  /*-------------------------------------------------------------------*/

  /* MMC5 VROM switch */
  MapperRenderScreen( 0 );

  if ( PPU_R1 & R1_SHOW_SP )
  {
    int nSprCnt = 0;
    int nHeight = PPU_SP_Height;

    // The line from a word boundary, the sprite buffer to match, and the
    // blocks of 8 pixels from there that a sprite is in
    const unsigned nLineOff = (unsigned)( (uintptr_t)pLine & 7 );
    BYTE *const pSprBase = SprBuf + nLineOff;
    uint32_t dwBlocksLo = 0, dwBlocksHi = 0;
    int nScanline = PPU_Scanline;

    // Reset Scanline Sprite Count
    PPU_R2 &= ~R2_MAX_SP;

    // The sprites on this line
    if ( SprDirty )
      InfoNES_SetupSprLines();
    uint32_t dwSprs = SprLine[ nScanline ][ 1 ];
    int nHalf = 32;
    if ( !dwSprs )
    {
      dwSprs = SprLine[ nScanline ][ 0 ];
      nHalf = 0;
    }

    // Render a sprite to the sprite buffer: the last one first
    while ( dwSprs )
    {
      int nBit = 31 - __builtin_clz( dwSprs );
      const BYTE *pSPRRAM = SPRRAM + ( ( nHalf + nBit ) << 2 );
      int nY = pSPRRAM[ SPR_Y ] + 1;

      dwSprs &= ~( (uint32_t)1 << nBit );
      if ( !dwSprs && nHalf )
      {
        dwSprs = SprLine[ nScanline ][ 0 ];
        nHalf = 0;
      }

     /*-------------------------------------------------------------------*/
     /*  A sprite in scanning line                                        */
     /*-------------------------------------------------------------------*/

      // Holizontal Sprite Count +1
      ++nSprCnt;
      
      int nAttr = pSPRRAM[ SPR_ATTR ];
      int nRow = nScanline - nY;
      if ( nAttr & SPR_ATTR_V_FLIP )
        nRow = nHeight - nRow - 1;

      const BYTE *pbyChrData;
      if ( PPU_R0 & R0_SP_SIZE )
      {
        // Sprite size 8x16: the tile's bit 0 picks the table, the lower half is the next tile
        unsigned nTile = ( pSPRRAM[ SPR_CHR ] & 0xfe ) + ( nRow >> 3 );
        pbyChrData = ChrBank[ ( ( pSPRRAM[ SPR_CHR ] & 1 ) << 2 ) + ( nTile >> 6 ) ] + ( ( nTile & 63 ) << 6 ) + ( ( nRow & 7 ) << 3 );
      }
      else
      {
        // Sprite size 8x8
        unsigned nTile = pSPRRAM[ SPR_CHR ];
        pbyChrData = ChrBank[ ( ( PPU_R0 & R0_SP_ADDR ) ? 4 : 0 ) + ( nTile >> 6 ) ] + ( ( nTile & 63 ) << 6 ) + ( nRow << 3 );
      }

      nAttr ^= SPR_ATTR_PRI;
      BYTE bySprCol = ( nAttr & ( SPR_ATTR_COLOR | SPR_ATTR_PRI ) ) << 2;
      int nX = pSPRRAM[ SPR_X ];
      BYTE *pSpr = pSprBase + nX;

      // Its block, and the next unless it starts on one
      {
        const unsigned nAt = nX + nLineOff;
        const unsigned nBlock = nAt >> 3;
        const uint32_t dwTwo = ( nAt & 7 ) ? 3 : 1;
        if ( nBlock < 32 )
        {
          dwBlocksLo |= dwTwo << nBlock;
          if ( nBlock == 31 ) dwBlocksHi |= dwTwo >> 1;
        }
        else
          dwBlocksHi |= dwTwo << ( nBlock - 32 );
      }

      if ( nAttr & SPR_ATTR_H_FLIP )
      {
        // Horizontal flip
        if ( pbyChrData[ 7 ] ) pSpr[ 0 ] = bySprCol | pbyChrData[ 7 ];
        if ( pbyChrData[ 6 ] ) pSpr[ 1 ] = bySprCol | pbyChrData[ 6 ];
        if ( pbyChrData[ 5 ] ) pSpr[ 2 ] = bySprCol | pbyChrData[ 5 ];
        if ( pbyChrData[ 4 ] ) pSpr[ 3 ] = bySprCol | pbyChrData[ 4 ];
        if ( pbyChrData[ 3 ] ) pSpr[ 4 ] = bySprCol | pbyChrData[ 3 ];
        if ( pbyChrData[ 2 ] ) pSpr[ 5 ] = bySprCol | pbyChrData[ 2 ];
        if ( pbyChrData[ 1 ] ) pSpr[ 6 ] = bySprCol | pbyChrData[ 1 ];
        if ( pbyChrData[ 0 ] ) pSpr[ 7 ] = bySprCol | pbyChrData[ 0 ];
      }
      else
      {
        // Non flip
        if ( pbyChrData[ 0 ] ) pSpr[ 0 ] = bySprCol | pbyChrData[ 0 ];
        if ( pbyChrData[ 1 ] ) pSpr[ 1 ] = bySprCol | pbyChrData[ 1 ];
        if ( pbyChrData[ 2 ] ) pSpr[ 2 ] = bySprCol | pbyChrData[ 2 ];
        if ( pbyChrData[ 3 ] ) pSpr[ 3 ] = bySprCol | pbyChrData[ 3 ];
        if ( pbyChrData[ 4 ] ) pSpr[ 4 ] = bySprCol | pbyChrData[ 4 ];
        if ( pbyChrData[ 5 ] ) pSpr[ 5 ] = bySprCol | pbyChrData[ 5 ];
        if ( pbyChrData[ 6 ] ) pSpr[ 6 ] = bySprCol | pbyChrData[ 6 ];
        if ( pbyChrData[ 7 ] ) pSpr[ 7 ] = bySprCol | pbyChrData[ 7 ];
      }
    }

    // Rendering sprite: the blocks with sprites in them over the line, four
    // pixels at a time. A sprite pixel ( never 0 in its low two bits ) goes
    // over the background if it is in front ( bit 7 ) or the background's
    // pixel is colour 0; it becomes palette entry 16 + its low four bits.
    // The sprite buffer is cleared on the way.
    if ( nSprCnt )
    {
      PIXWORD *const pLineWords = (PIXWORD *)( pLine - nLineOff );
      PIXWORD *const pSprWords = (PIXWORD *)SprBuf;
      uint32_t dwBlocks = dwBlocksLo;
      int nBase = 0;

      for ( ;; )
      {
        while ( dwBlocks )
        {
          const int nWord = ( nBase + __builtin_ctz( dwBlocks ) ) << 1;
          dwBlocks &= dwBlocks - 1;
          for ( int nIdx = nWord; nIdx < nWord + 2; ++nIdx )
          {
            const uint32_t dwSpr = pSprWords[ nIdx ];
            if ( dwSpr )
            {
              const uint32_t dwBg = pLineWords[ nIdx ];
              const uint32_t dwTake = ( ( dwSpr | ( dwSpr >> 1 ) ) & 0x01010101 ) &
                                      ( ( dwSpr >> 7 ) | ~( dwBg | ( dwBg >> 1 ) ) );
              const uint32_t dwMask = ( dwTake << 8 ) - dwTake;   // 0xff in the bytes taken
              pLineWords[ nIdx ] = ( dwBg & ~dwMask ) | ( ( ( dwSpr & 0x0f0f0f0f ) | 0x10101010 ) & dwMask );
              pSprWords[ nIdx ] = 0;
            }
          }
        }
        if ( nBase || !dwBlocksHi )
          break;
        dwBlocks = dwBlocksHi & 3;
        nBase = 32;
      }
    }

    /*-------------------------------------------------------------------*/
    /*  Sprite Clipping                                                  */
    /*-------------------------------------------------------------------*/
    if ( !( PPU_R1 & R1_CLIP_SP ) )
    {
      pLine[ 0 ] = pLine[ 1 ] = pLine[ 2 ] = pLine[ 3 ] = pLine[ 4 ] = pLine[ 5 ] = pLine[ 6 ] = pLine[ 7 ] = PIX_BLACK;
    }

    if ( nSprCnt >= 8 )
      PPU_R2 |= R2_MAX_SP;  // Set a flag of maximum sprites on scanline
  }

  // The line to the screen
  InfoNES_LineOut( PPU_Scanline, pLine );
}

/*===================================================================*/
/*                                                                   */
/* InfoNES_GetSprHitY() : Get a position of scanline hits sprite #0  */
/*                                                                   */
/*===================================================================*/
void InfoNES_GetSprHitY()
{
/*
 * Get a position of scanline hits sprite #0
 *
 */

  // No hit, unless a row of the sprite has a pixel ( a sprite #0 with
  // an empty tile kept the scanline of the frame before )
  SpriteJustHit = SCAN_UNKNOWN_START + 1;

  if ( ( SPRRAM[ SPR_Y ] + 1 <= SCAN_UNKNOWN_START ) && ( SPRRAM[SPR_Y] > 0 ) )
  {
    int nHeight = PPU_SP_Height;
    int nFlip = SPRRAM[ SPR_ATTR ] & SPR_ATTR_V_FLIP;

    for ( int nLine = 0; nLine < nHeight; nLine++ )
    {
      // The sprite's row on this line
      int nRow = nFlip ? nHeight - 1 - nLine : nLine;
      const PIXWORD *pRow;

      if ( PPU_R0 & R0_SP_SIZE )
      {
        // Sprite size 8x16
        unsigned nTile = ( SPRRAM[ SPR_CHR ] & 0xfe ) + ( nRow >> 3 );
        pRow = (const PIXWORD *)( ChrBank[ ( ( SPRRAM[ SPR_CHR ] & 1 ) << 2 ) + ( nTile >> 6 ) ] + ( ( nTile & 63 ) << 6 ) + ( ( nRow & 7 ) << 3 ) );
      }
      else
      {
        // Sprite size 8x8
        unsigned nTile = SPRRAM[ SPR_CHR ];
        pRow = (const PIXWORD *)( ChrBank[ ( ( PPU_R0 & R0_SP_ADDR ) ? 4 : 0 ) + ( nTile >> 6 ) ] + ( ( nTile & 63 ) << 6 ) + ( nRow << 3 ) );
      }

      if ( pRow[ 0 ] | pRow[ 1 ] )
      {
        // Scanline hits sprite #0
        SpriteJustHit = SPRRAM[SPR_Y] + 1 + nLine;
        break;
      }
    }
  } else {
    // Scanline didn't hit sprite #0
    SpriteJustHit = SCAN_UNKNOWN_START + 1;
  }
}

/*===================================================================*/
/*                                                                   */
/*            InfoNES_SetupChr() : Develop character data            */
/*                                                                   */
/*===================================================================*/

/* One 1 KB bank of pattern data ( 64 tiles ) as a byte a pixel */
/* One tile: 16 bytes of pattern data into 64 pixels */
static inline void InfoNES_DecodeTile( const BYTE *pbySrc, BYTE *pbyDst )
{
  for ( int nY = 0; nY < 8; ++nY )
  {
    const BYTE *pbyBGData = pbySrc + nY;
    BYTE byData1 = ( ( pbyBGData[ 0 ] >> 1 ) & 0x55 ) | ( pbyBGData[ 8 ] & 0xAA );
    BYTE byData2 = ( pbyBGData[ 0 ] & 0x55 ) | ( ( pbyBGData[ 8 ] << 1 ) & 0xAA );

    pbyDst[ 0 ] = ( byData1 >> 6 ) & 3;
    pbyDst[ 1 ] = ( byData2 >> 6 ) & 3;
    pbyDst[ 2 ] = ( byData1 >> 4 ) & 3;
    pbyDst[ 3 ] = ( byData2 >> 4 ) & 3;
    pbyDst[ 4 ] = ( byData1 >> 2 ) & 3;
    pbyDst[ 5 ] = ( byData2 >> 2 ) & 3;
    pbyDst[ 6 ] = byData1 & 3;
    pbyDst[ 7 ] = byData2 & 3;
    pbyDst += 8;
  }
}

/* A 1K bank: its 64 tiles */
static void InfoNES_DecodeChr( const BYTE *pbySrc, BYTE *pbyDst )
{
  for ( int nIdx = 0; nIdx < 64; ++nIdx )
    InfoNES_DecodeTile( pbySrc + ( nIdx << 4 ), pbyDst + ( nIdx << 6 ) );
}

/* A page of pattern RAM in its place: all of it if the place held another
   page, else the tiles that were written to. Returns its pixels. */
static BYTE *InfoNES_ChrRamPage( BYTE *pbySrc )
{
  const unsigned uPlace = CHR_RAM_PLACE( pbySrc );
  struct ChrRamPage_tag *pPage = &ChrRamPage[ uPlace ];
  BYTE *pbyDst = ChrRamPix[ uPlace ];

  if ( pPage->pbySrc != pbySrc )
  {
    pPage->pbySrc = pbySrc;
    pPage->dwDirty[ 0 ] = pPage->dwDirty[ 1 ] = 0;
    InfoNES_DecodeChr( pbySrc, pbyDst );
    return pbyDst;
  }
  for ( int nHalf = 0; nHalf < 2; ++nHalf )
  {
    DWORD dwBits = pPage->dwDirty[ nHalf ];
    pPage->dwDirty[ nHalf ] = 0;
    while ( dwBits )
    {
      int nIdx = ( nHalf << 5 ) + __builtin_ctz( dwBits );
      dwBits &= dwBits - 1;
      InfoNES_DecodeTile( pbySrc + ( nIdx << 4 ), pbyDst + ( nIdx << 6 ) );
    }
  }
  return pbyDst;
}

/* The whole VROM developed once, when the cassette is loaded: a bank
   switch is then a change of pointers ( ChrBank ). Without VROM, or
   without the memory for it, the banks are developed into ChrBuf as
   they are switched in, as they always are for pattern RAM. */
void InfoNES_SetupChrCache()
{
  free( ChrCache );
  ChrCache = NULL;
  ChrCacheSize = 0;
  ++BgGen;
  for ( int nBank = 0; nBank < 8; ++nBank )
  {
    pbyPrevBank[ nBank ] = NULL;
    ChrBank[ nBank ] = ChrBuf + ( nBank << 12 );
  }
  ChrBufUpdate = 0xff;
  InfoNES_MemorySet( ChrRamPage, 0, sizeof ChrRamPage );
  ChrSets[ 0 ].bValid = ChrSets[ 1 ].bValid = 0;

  if ( VROM == NULL || NesHeader.byVRomSize == 0 )
    return;

  DWORD dwSize = (DWORD)NesHeader.byVRomSize * 0x2000;
  ChrCache = (BYTE *)malloc( dwSize * 4 );
  if ( ChrCache == NULL )
    return;
  ChrCacheSize = dwSize;
  for ( DWORD dwOff = 0; dwOff < dwSize; dwOff += 0x400 )
    InfoNES_DecodeChr( VROM + dwOff, ChrCache + dwOff * 4 );
}

void InfoNES_SetupChr()
{
/*
 *  Develop character data
 *
 */

  // ( In locals: a mapper that switches banks in mid-screen, MMC5 twice a
  //   scanline, comes here hundreds of times a frame )
  BYTE *const pbyVrom = VROM;
  BYTE *const pbyCache = ChrCache;
  const DWORD dwCacheSize = pbyCache != NULL ? ChrCacheSize : 0;
  const unsigned uUpdate = ChrBufUpdate;

  for ( int nBank = 0; nBank < 8; ++nBank )
  {
    BYTE *pbyBank = PPUBANK[ nBank ];
    int bDirty = ( uUpdate >> nBank ) & 1;

    // Nothing to do for a bank that is the one it was, unless pattern
    // memory was written to ( a written page may be in other banks too )
    if ( pbyPrevBank[ nBank ] == pbyBank && !uUpdate )
      continue;  // Next bank

    // Keep this address
    pbyPrevBank[ nBank ] = pbyBank;

    DWORD dwOff = (DWORD)( pbyBank - pbyVrom );
    if ( dwOff < dwCacheSize && dwOff + 0x400 <= dwCacheSize && !( dwOff & 0xf ) )
    {
      // VROM: already developed ( again if it was written to )
      ChrBank[ nBank ] = pbyCache + dwOff * 4;
      if ( bDirty )
        InfoNES_DecodeChr( pbyBank, pbyCache + dwOff * 4 );
    }
    else
    {
      // Pattern RAM ( or VROM without the memory to develop it all )
      ChrBank[ nBank ] = InfoNES_ChrRamPage( pbyBank );
    }
  }

  // Reset update flag
  ChrBufUpdate = 0;
}

/*===================================================================*/
/*                                                                   */
/*  InfoNES_UseChrSet(), InfoNES_KeepChrSet() : whole sets of        */
/*                                    pattern banks under a key      */
/*                                                                   */
/*===================================================================*/

/* For a mapper that switches all eight pattern banks in mid-screen ( MMC5:
   one set for the background, one for the sprites, on every scanline ).
   A set is kept only when all of it is developed VROM, whose pixels stay
   where they are for as long as the cassette is in. */

NES_HOT_IN( core ) int InfoNES_UseChrSet( int nSet, const DWORD *pdwKey )
{
/*
 *  The banks from set nSet, if it was kept under this key
 *
 *  Return values
 *    1 : PPUBANK[ 0-7 ] and their pixels are the set's
 *    0 : Not kept ( or pattern memory was written to ): the caller sets
 *        the banks, calls InfoNES_SetupChr() and then InfoNES_KeepChrSet()
 */
  if ( !ChrSets[ nSet ].bValid || ChrBufUpdate ||
       ChrSets[ nSet ].adwKey[ 0 ] != pdwKey[ 0 ] || ChrSets[ nSet ].adwKey[ 1 ] != pdwKey[ 1 ] ||
       ChrSets[ nSet ].adwKey[ 2 ] != pdwKey[ 2 ] )
    return 0;

  for ( int nBank = 0; nBank < 8; ++nBank )
  {
    PPUBANK[ nBank ] = pbyPrevBank[ nBank ] = ChrSets[ nSet ].apbyPpu[ nBank ];
    ChrBank[ nBank ] = ChrSets[ nSet ].apbyChr[ nBank ];
  }
  return 1;
}

void InfoNES_KeepChrSet( int nSet, const DWORD *pdwKey )
{
  ChrSets[ nSet ].bValid = 0;
  if ( ChrCache == NULL )
    return;
  for ( int nBank = 0; nBank < 8; ++nBank )
  {
    if ( ChrBank[ nBank ] < ChrCache || ChrBank[ nBank ] >= ChrCache + ChrCacheSize * 4 )
      return;
    ChrSets[ nSet ].apbyPpu[ nBank ] = PPUBANK[ nBank ];
    ChrSets[ nSet ].apbyChr[ nBank ] = ChrBank[ nBank ];
  }
  ChrSets[ nSet ].adwKey[ 0 ] = pdwKey[ 0 ];
  ChrSets[ nSet ].adwKey[ 1 ] = pdwKey[ 1 ];
  ChrSets[ nSet ].adwKey[ 2 ] = pdwKey[ 2 ];
  ChrSets[ nSet ].bValid = 1;
}

/*===================================================================*/
/*                                                                   */
/*  InfoNES_StateLoaded() : after the machine's state was replaced   */
/*                                                                   */
/*===================================================================*/
void InfoNES_StateLoaded()
{
  // The sound chip, from what was last written to it
  InfoNES_pAPURestore( APU_Reg );

/*
 *  What the core keeps beside the machine's state, made again: the
 *  developed pattern data, the palette, the sprites of each scanline
 */

  ++BgGen;
  for ( int nBank = 0; nBank < 8; ++nBank )
  {
    pbyPrevBank[ nBank ] = NULL;
    ChrBank[ nBank ] = ChrBuf + ( nBank << 12 );
  }
  ChrBufUpdate = 0xff;
  InfoNES_MemorySet( ChrRamPage, 0, sizeof ChrRamPage );
  ChrSets[ 0 ].bValid = ChrSets[ 1 ].bValid = 0;
  InfoNES_SetupChr();
  InfoNES_SetupPalette();
  SprDirty = 1;
  PPU_BG_Base = ( PPU_R0 & R0_BG_ADDR ) ? ChrBuf + 256 * 64 : ChrBuf;
  PPU_SP_Base = ( PPU_R0 & R0_SP_ADDR ) ? ChrBuf + 256 * 64 : ChrBuf;
}

/*===================================================================*/
/*                                                                   */
/*      InfoNES_SetupPalette() : PalTable from the PPU's palette     */
/*                                                                   */
/*===================================================================*/
void InfoNES_SetupPalette()
{
  for ( int nIdx = 0; nIdx < 32; ++nIdx )
    PalTable[ nIdx ] = NesPalette[ PPURAM[ 0x3f00 + ( ( nIdx & 3 ) ? nIdx : 0 ) ] & 0x3f ];
  PalTable[ PIX_BLACK ] = 0;
  PalDirty = 0xffffffff;
}
