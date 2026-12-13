/*===================================================================*/
/*                                                                   */
/*  InfoNES_Mapper.h : InfoNES Mapper Function                       */
/*                                                                   */
/*  2000/05/16  InfoNES Project ( based on NesterJ and pNesX )       */
/*                                                                   */
/*===================================================================*/

#ifndef InfoNES_MAPPER_H_INCLUDED
#define InfoNES_MAPPER_H_INCLUDED

/*-------------------------------------------------------------------*/
/*  Include files                                                    */
/*-------------------------------------------------------------------*/

#include "InfoNES_Types.h"
#include "InfoNES.h"

/*-------------------------------------------------------------------*/
/*  Constants                                                        */
/*-------------------------------------------------------------------*/

#define DRAM_SIZE    0xA000

/*-------------------------------------------------------------------*/
/*  Mapper resources                                                 */
/*-------------------------------------------------------------------*/

/* Disk System RAM */
extern BYTE DRAM[];

/*-------------------------------------------------------------------*/
/*  Macros                                                           */
/*-------------------------------------------------------------------*/

/* Cartridge sizes in bank units and the masks that wrap a bank number into
   them. Set from the header by InfoNES_SetupBanks() at every reset, before
   the mapper's Init. Never 0: a cartridge without VROM counts as its 8K of
   CHR RAM ( PPURAM 0x0000-0x1fff ), which is where VROMPAGE() then points. */
extern DWORD ROM_8K_Banks;    /* PRG ROM in 8K units */
extern DWORD ROM_8K_Mask;     /* ( ROM_8K_Banks rounded up to a power of two ) - 1 */
extern DWORD VROM_1K_Banks;   /* VROM ( or CHR RAM ) in 1K units */
extern DWORD VROM_1K_Mask;    /* ( VROM_1K_Banks rounded up to a power of two ) - 1 */
extern BYTE *VROM_Base;       /* VROM, or PPURAM when the cartridge has none */
void InfoNES_SetupBanks();

/* Any bank number, from a register a game wrote or from an Init that assumes
   a bigger ROM, lands inside the ROM: no division, one compare. */
static inline BYTE *InfoNES_RomPage( DWORD dwPage )
{
  dwPage &= ROM_8K_Mask;
  if ( dwPage >= ROM_8K_Banks ) dwPage -= ROM_8K_Banks;
  return &ROM[ dwPage << 13 ];
}
static inline BYTE *InfoNES_VromPage( DWORD dwPage )
{
  dwPage &= VROM_1K_Mask;
  if ( dwPage >= VROM_1K_Banks ) dwPage -= VROM_1K_Banks;
  return &VROM_Base[ dwPage << 10 ];
}

/* A bank number % ROM_8K_Banks ( % VROM_1K_Banks ) without the division,
   which the calculator's CPU does in software, when the size is a power of
   two, as nearly every cartridge's is. For the few mappers whose bank
   switch runs many times a frame. */
static inline DWORD InfoNES_RomWrap( DWORD dwPage )
{
  return ( ROM_8K_Mask + 1 == ROM_8K_Banks ) ? ( dwPage & ROM_8K_Mask ) : ( dwPage % ROM_8K_Banks );
}
static inline DWORD InfoNES_VromWrap( DWORD dwPage )
{
  return ( VROM_1K_Mask + 1 == VROM_1K_Banks ) ? ( dwPage & VROM_1K_Mask ) : ( dwPage % VROM_1K_Banks );
}

/* The address of 8Kbytes unit of the ROM */
#define ROMPAGE(a)     InfoNES_RomPage( (DWORD)(a) )
/* From behind the ROM, the address of 8kbytes unit */
#define ROMLASTPAGE(a) InfoNES_RomPage( ROM_8K_Banks - 1 - (DWORD)(a) )
/* The address of 1Kbytes unit of the VROM */
#define VROMPAGE(a)    InfoNES_VromPage( (DWORD)(a) )
/* The address of 1Kbytes unit of the CRAM: 32K of it. The first 8K is the
   pattern table area of PPURAM, the rest ( mappers 13 and 96 switch 16K and
   32K of CHR RAM ) its own array, not the name tables and palette that
   follow in PPURAM, nor past its end. */
#define CRAM_EXT_SIZE  ( 24 * 0x400 )
extern BYTE CRAM_Ext[];
static inline BYTE *InfoNES_CramPage( DWORD dwPage )
{
  dwPage &= 0x1f;
  return ( dwPage < 8 ) ? &PPURAM[ dwPage << 10 ] : &CRAM_Ext[ ( dwPage - 8 ) << 10 ];
}
#define CRAMPAGE(a)    InfoNES_CramPage( (DWORD)(a) )
/* The address of 1Kbytes unit of the VRAM */
#define VRAMPAGE(a)    &PPURAM[ 0x2000 + ( (a) & 3 ) * 0x400 ]
/* Translate the pointer to ChrBuf into the address of Pattern Table */ 
#define PATTBL(a)      ( ( (a) - ChrBuf ) >> 2 )

/* InfoNES_Mapper.cpp, and with it every mapper's file, is compiled for
   size ( the Makefiles ): next to nothing in them runs more than a few
   times a frame, and -O3 made a third more code of them ( a clone's write
   function got the whole MMC3 it calls copied in, every loop over the eight
   pattern banks was written out eight times ). MAP_FAST is for the few
   functions that run every scanline or every tile of a common board. */
#define MAP_FAST       __attribute__(( optimize( "O3" ) ))

/*-------------------------------------------------------------------*/
/*  Macros ( Mapper specific )                                       */
/*-------------------------------------------------------------------*/

/* The address of 8Kbytes unit of the Map5 RAM: page 0 is the cartridge RAM ( SRAM, kept in the battery file ),
   the others the mapper's own */
#define Map5_ROMPAGE(a)     ( ( (a) & 0x07 ) ? &Map5_Wram[ ( (a) & 0x07 ) * 0x2000 ] : SRAM )
/* The address of 1Kbytes unit of the Map6 Chr RAM */
#define Map6_VROMPAGE(a)    &Map6_Chr_Ram[ (a) * 0x400 ]
/* The address of 1Kbytes unit of the Map19 Chr RAM */
#define Map19_VROMPAGE(a)   &Map19_Chr_Ram[ (a) * 0x400 ]
/* The address of 1Kbytes unit of the Map85 Chr RAM */
/* The cartridge's CHR ROM if it has one ( Tiny Toon Adventures 2 ), else
   the mapper's own CHR RAM ( Lagrange Point ) */
#define Map85_VROMPAGE(a)   ( NesHeader.byVRomSize ? VROMPAGE( (a) ) : &Map85_Chr_Ram[ ( (a) & 0xff ) * 0x400 ] )

/*-------------------------------------------------------------------*/
/*  Table of Mapper initialize function                              */
/*-------------------------------------------------------------------*/

struct MapperTable_tag
{
  int nMapperNo;
  void (*pMapperInit)();
};

extern struct MapperTable_tag MapperTable[];

/*-------------------------------------------------------------------*/
/*  Function prototypes                                              */
/*-------------------------------------------------------------------*/

void Map0_Init();
void Map0_Write( WORD wAddr, BYTE byData );
void Map0_Sram( WORD wAddr, BYTE byData );
void Map0_Apu( WORD wAddr, BYTE byData );
BYTE Map0_ReadApu( WORD wAddr );
void Map0_VSync();
void Map0_HSync();
void Map0_PPU( WORD wAddr );
void Map0_RenderScreen( BYTE byMode );

void Map1_Init();
void Map1_Write( WORD wAddr, BYTE byData );
void Map1_set_ROM_banks();

void Map2_Init();
void Map2_Write( WORD wAddr, BYTE byData );

void Map3_Init();
void Map3_Write( WORD wAddr, BYTE byData );

void Map4_Init();
void Map4_Write( WORD wAddr, BYTE byData );
void Map4_HSync();
void Map4_Set_CPU_Banks();
void Map4_Set_PPU_Banks();

void Map5_Init();
void Map5_Write( WORD wAddr, BYTE byData );
void Map5_Apu( WORD wAddr, BYTE byData );
void Map5_Sram( WORD wAddr, BYTE byData );
BYTE Map5_ReadApu( WORD wAddr );
void Map5_HSync();
void Map5_RenderScreen( BYTE byMode );
void Map5_Sync_Prg_Banks( void );

void Map6_Init();
void Map6_Write( WORD wAddr, BYTE byData );
void Map6_Apu( WORD wAddr, BYTE byData );
void Map6_HSync();

void Map7_Init();
void Map7_Write( WORD wAddr, BYTE byData );

void Map8_Init();
void Map8_Write( WORD wAddr, BYTE byData );

void Map9_Init();
void Map9_Write( WORD wAddr, BYTE byData );
void Map9_PPU( WORD wAddr );

void Map10_Init();
void Map10_Write( WORD wAddr, BYTE byData );
void Map10_PPU( WORD wAddr );

void Map11_Init();
void Map11_Write( WORD wAddr, BYTE byData );

void Map12_Init();
void Map12_Write( WORD wAddr, BYTE byData );
void Map12_Apu( WORD wAddr, BYTE byData );
void Map12_Sync();
void Map12_Mmc3_Prg( DWORD dwAnd, DWORD dwOr );
void Map12_Mmc3_Chr( DWORD dwAnd, DWORD dwOr0, DWORD dwOr4, DWORD dwOr6 );

void Map13_Init();
void Map13_Write( WORD wAddr, BYTE byData );

void Map14_Init();
void Map14_Write( WORD wAddr, BYTE byData );
void Map14_Sync();

void Map15_Init();
void Map15_Write( WORD wAddr, BYTE byData );

void Map16_Init();
void Map16_Write( WORD wAddr, BYTE byData );
void Map16_HSync();

void Map17_Init();
void Map17_Apu( WORD wAddr, BYTE byData );
void Map17_HSync();

void Map18_Init();
void Map18_Write( WORD wAddr, BYTE byData );
void Map18_HSync();

void Map19_Init();
void Map19_Write( WORD wAddr, BYTE byData );
void Map19_Apu( WORD wAddr, BYTE byData );
BYTE Map19_ReadApu( WORD wAddr );
void Map19_HSync();

void Map20_Init();
void Map20_Write( WORD wAddr, BYTE byData );
void Map20_Apu( WORD wAddr, BYTE byData );
BYTE Map20_ReadApu( WORD wAddr );
void Map20_HSync();
void Map20_VSync();

void Map21_Init();
void Map21_Write( WORD wAddr, BYTE byData );
void Map21_HSync();

void Map22_Init();
void Map22_Write( WORD wAddr, BYTE byData );

void Map23_Init();
void Map23_Write( WORD wAddr, BYTE byData );
void Map23_HSync();

void Map24_Init();
void Map24_Write( WORD wAddr, BYTE byData );
void Map24_HSync();

void Map25_Init();
void Map25_Write( WORD wAddr, BYTE byData );
void Map25_Sync_Vrom( int nBank );
void Map25_HSync();

void Map26_Init();
void Map26_Write( WORD wAddr, BYTE byData );
void Map26_HSync();

void Map27_Init();
void Map27_Write( WORD wAddr, BYTE byData );

void Map28_Init();
void Map28_Write( WORD wAddr, BYTE byData );
void Map28_Apu( WORD wAddr, BYTE byData );
void Map28_Sync();
void Map28_Prg16K( int nSlot, DWORD dwBank );
void Map28_Cram8K( DWORD dwBank );

void Map29_Init();
void Map29_Write( WORD wAddr, BYTE byData );

void Map30_Init();
void Map30_Write( WORD wAddr, BYTE byData );

void Map31_Init();
void Map31_Apu( WORD wAddr, BYTE byData );
void Map31_Set_Bank( int nSlot, BYTE byBank );

void Map32_Init();
void Map32_Write( WORD wAddr, BYTE byData );

void Map33_Init();
void Map33_Write( WORD wAddr, BYTE byData );
void Map33_HSync();

void Map34_Init();
void Map34_Write( WORD wAddr, BYTE byData );
void Map34_Sram( WORD wAddr, BYTE byData );

void Map36_Init();
void Map36_Write( WORD wAddr, BYTE byData );
void Map36_Apu( WORD wAddr, BYTE byData );
BYTE Map36_ReadApu( WORD wAddr );
void Map36_Chr8K( DWORD dwBank );

void Map37_Init();
void Map37_Write( WORD wAddr, BYTE byData );
void Map37_Sram( WORD wAddr, BYTE byData );
void Map37_Sync();

void Map38_Init();
void Map38_Sram( WORD wAddr, BYTE byData );

void Map39_Init();
void Map39_Write( WORD wAddr, BYTE byData );

void Map40_Init();
void Map40_Write( WORD wAddr, BYTE byData );
void Map40_HSync();

void Map41_Init();
void Map41_Write( WORD wAddr, BYTE byData );
void Map41_Sram( WORD wAddr, BYTE byData );

void Map42_Init();
void Map42_Write( WORD wAddr, BYTE byData );
void Map42_HSync();

void Map43_Init();
void Map43_Write( WORD wAddr, BYTE byData );
void Map43_Apu( WORD wAddr, BYTE byData );
BYTE Map43_ReadApu( WORD wAddr );
void Map43_HSync();

void Map44_Init();
void Map44_Write( WORD wAddr, BYTE byData );
void Map44_HSync();
void Map44_Set_CPU_Banks();
void Map44_Set_PPU_Banks();

void Map45_Init();
void Map45_Sram( WORD wAddr, BYTE byData );
void Map45_Write( WORD wAddr, BYTE byData );
void Map45_HSync();
void Map45_Set_CPU_Bank4( BYTE byData );
void Map45_Set_CPU_Bank5( BYTE byData );
void Map45_Set_CPU_Bank6( BYTE byData );
void Map45_Set_CPU_Bank7( BYTE byData );
void Map45_Set_PPU_Banks();

void Map46_Init();
void Map46_Sram( WORD wAddr, BYTE byData );
void Map46_Write( WORD wAddr, BYTE byData );
void Map46_Set_ROM_Banks();

void Map47_Init();
void Map47_Sram( WORD wAddr, BYTE byData );
void Map47_Write( WORD wAddr, BYTE byData );
void Map47_HSync();
void Map47_Set_CPU_Banks();
void Map47_Set_PPU_Banks();

void Map48_Init();
void Map48_Write( WORD wAddr, BYTE byData );
void Map48_HSync();

void Map49_Init();
void Map49_Sram( WORD wAddr, BYTE byData );
void Map49_Write( WORD wAddr, BYTE byData );
void Map49_HSync();
void Map49_Set_CPU_Banks();
void Map49_Set_PPU_Banks();

void Map50_Init();
void Map50_Apu( WORD wAddr, BYTE byData );
void Map50_HSync();

void Map51_Init();
void Map51_Sram( WORD wAddr, BYTE byData );
void Map51_Write( WORD wAddr, BYTE byData );
void Map51_Set_CPU_Banks();

void Map52_Init();
void Map52_Write( WORD wAddr, BYTE byData );
void Map52_Sram( WORD wAddr, BYTE byData );
void Map52_Sync();

void Map55_Init();
void Map55_Sram( WORD wAddr, BYTE byData );

void Map56_Init();
void Map56_Write( WORD wAddr, BYTE byData );
void Map56_HSync();
void Map56_Sync();

void Map57_Init();
void Map57_Write( WORD wAddr, BYTE byData );

void Map58_Init();
void Map58_Write( WORD wAddr, BYTE byData );

void Map59_Init();
void Map59_Write( WORD wAddr, BYTE byData );

void Map60_Init();
void Map60_Write( WORD wAddr, BYTE byData );

void Map61_Init();
void Map61_Write( WORD wAddr, BYTE byData );

void Map62_Init();
void Map62_Write( WORD wAddr, BYTE byData );

void Map63_Init();
void Map63_Write( WORD wAddr, BYTE byData );
void Map63_Prg16K( int nSlot, DWORD dwBank );

void Map64_Init();
void Map64_Write( WORD wAddr, BYTE byData );

void Map65_Init();
void Map65_Write( WORD wAddr, BYTE byData );
void Map65_HSync();

void Map66_Init();
void Map66_Write( WORD wAddr, BYTE byData );

void Map67_Init();
void Map67_Write( WORD wAddr, BYTE byData );
void Map67_HSync();

void Map68_Init();
void Map68_Write( WORD wAddr, BYTE byData );
void Map68_SyncMirror();

void Map69_Init();
void Map69_Write( WORD wAddr, BYTE byData );
void Map69_HSync();

void Map70_Init();
void Map70_Write( WORD wAddr, BYTE byData );

void Map71_Init();
void Map71_Write( WORD wAddr, BYTE byData );

void Map72_Init();
void Map72_Write( WORD wAddr, BYTE byData );

void Map73_Init();
void Map73_Write( WORD wAddr, BYTE byData );
void Map73_HSync();

void Map74_Init();
void Map74_Write( WORD wAddr, BYTE byData );
void Map74_HSync();
void Map74_Set_CPU_Banks();
void Map74_Set_PPU_Banks();

void Map75_Init();
void Map75_Write( WORD wAddr, BYTE byData );

void Map76_Init();
void Map76_Write( WORD wAddr, BYTE byData );

void Map77_Init();
void Map77_Write( WORD wAddr, BYTE byData );

void Map78_Init();
void Map78_Write( WORD wAddr, BYTE byData );

void Map79_Init();
void Map79_Apu( WORD wAddr, BYTE byData );

void Map80_Init();
void Map80_Sram( WORD wAddr, BYTE byData );

void Map81_Init();
void Map81_Write( WORD wAddr, BYTE byData );

void Map82_Init();
void Map82_Sram( WORD wAddr, BYTE byData );

void Map83_Init();
void Map83_Write( WORD wAddr, BYTE byData );
void Map83_Apu( WORD wAddr, BYTE byData );
BYTE Map83_ReadApu( WORD wAddr );
void Map83_HSync();

void Map85_Init();
void Map85_Write( WORD wAddr, BYTE byData );
void Map85_HSync();

void Map86_Init();
void Map86_Sram( WORD wAddr, BYTE byData );

void Map87_Init();
void Map87_Sram( WORD wAddr, BYTE byData );

void Map88_Init();
void Map88_Write( WORD wAddr, BYTE byData );

void Map89_Init();
void Map89_Write( WORD wAddr, BYTE byData );

void Map90_Init();
void Map90_Write( WORD wAddr, BYTE byData );
void Map90_Apu( WORD wAddr, BYTE byData );
BYTE Map90_ReadApu( WORD wAddr );
void Map90_HSync();
void Map90_Sync_Mirror( void );
void Map90_Sync_Prg_Banks( void );
void Map90_Sync_Chr_Banks( void );

void Map91_Init();
void Map91_Sram( WORD wAddr, BYTE byData );

void Map92_Init();
void Map92_Write( WORD wAddr, BYTE byData );

void Map93_Init();
void Map93_Sram( WORD wAddr, BYTE byData );

void Map94_Init();
void Map94_Write( WORD wAddr, BYTE byData );

void Map95_Init();
void Map95_Write( WORD wAddr, BYTE byData );
void Map95_Set_CPU_Banks();
void Map95_Set_PPU_Banks();

void Map96_Init();
void Map96_Write( WORD wAddr, BYTE byData );
void Map96_PPU( WORD wAddr );
void Map96_Set_Banks();

void Map97_Init();
void Map97_Write( WORD wAddr, BYTE byData );

void Map99_Init();
void Map99_Apu( WORD wAddr, BYTE byData );
BYTE Map99_ReadApu( WORD wAddr );

void Map100_Init();
void Map100_Write( WORD wAddr, BYTE byData );
void Map100_HSync();
void Map100_Set_CPU_Banks();
void Map100_Set_PPU_Banks();

void Map101_Init();
void Map101_Write( WORD wAddr, BYTE byData );

void Map103_Init();
void Map103_Write( WORD wAddr, BYTE byData );
void Map103_Sync();

void Map104_Init();
void Map104_Write( WORD wAddr, BYTE byData );
void Map104_VSync();
void Map104_Sync();

void Map105_Init();
void Map105_Write( WORD wAddr, BYTE byData );
void Map105_HSync();

void Map106_Init();
void Map106_Write( WORD wAddr, BYTE byData );
void Map106_HSync();

void Map107_Init();
void Map107_Write( WORD wAddr, BYTE byData );

void Map108_Init();
void Map108_Write( WORD wAddr, BYTE byData );

void Map109_Init();
void Map109_Apu( WORD wAddr, BYTE byData );
void Map109_Set_PPU_Banks();

void Map110_Init();
void Map110_Apu( WORD wAddr, BYTE byData );

void Map111_Init();
void Map111_Apu( WORD wAddr, BYTE byData );

void Map112_Init();
void Map112_Write( WORD wAddr, BYTE byData );
void Map112_HSync();
void Map112_Set_CPU_Banks();
void Map112_Set_PPU_Banks();

void Map113_Init();
void Map113_Apu( WORD wAddr, BYTE byData );
void Map113_Write( WORD wAddr, BYTE byData );

void Map114_Init();
void Map114_Sram( WORD wAddr, BYTE byData );
void Map114_Write( WORD wAddr, BYTE byData );
void Map114_HSync();
void Map114_Set_CPU_Banks();
void Map114_Set_PPU_Banks();

void Map115_Init();
void Map115_Sram( WORD wAddr, BYTE byData );
void Map115_Write( WORD wAddr, BYTE byData );
void Map115_HSync();
void Map115_Set_CPU_Banks();
void Map115_Set_PPU_Banks();

void Map116_Init();
void Map116_Write( WORD wAddr, BYTE byData );
void Map116_HSync();
void Map116_Set_CPU_Banks();
void Map116_Set_PPU_Banks();

void Map117_Init();
void Map117_Write( WORD wAddr, BYTE byData );
void Map117_HSync();

void Map118_Init();
void Map118_Write( WORD wAddr, BYTE byData );
void Map118_HSync();
void Map118_Set_CPU_Banks();
void Map118_Set_PPU_Banks();

void Map119_Init();
void Map119_Write( WORD wAddr, BYTE byData );
void Map119_HSync();
void Map119_Set_CPU_Banks();
void Map119_Set_PPU_Banks();

void Map120_Init();
void Map120_Apu( WORD wAddr, BYTE byData );

void Map121_Init();
void Map121_Write( WORD wAddr, BYTE byData );
void Map121_Apu( WORD wAddr, BYTE byData );
BYTE Map121_ReadApu( WORD wAddr );
void Map121_Sync();

void Map122_Init();
void Map122_Sram( WORD wAddr, BYTE byData );

void Map123_Init();
void Map123_Write( WORD wAddr, BYTE byData );
void Map123_Apu( WORD wAddr, BYTE byData );
void Map123_Sync();

void Map125_Init();
void Map125_Write( WORD wAddr, BYTE byData );
void Map125_Sram( WORD wAddr, BYTE byData );

void Map126_Init();
void Map126_Write( WORD wAddr, BYTE byData );
void Map126_Sram( WORD wAddr, BYTE byData );
void Map126_Sync();

void Map128_Init();
void Map128_Write( WORD wAddr, BYTE byData );
void Map128_Sync();

void Map130_Init();
void Map130_Write( WORD wAddr, BYTE byData );
void Map130_Sync();

void Map132_Init();
void Map132_Write( WORD wAddr, BYTE byData );
void Map132_Apu( WORD wAddr, BYTE byData );
BYTE Map132_ReadApu( WORD wAddr );

void Map133_Init();
void Map133_Apu( WORD wAddr, BYTE byData );

void Map134_Init();
void Map134_Apu( WORD wAddr, BYTE byData );

void Map135_Init();
void Map135_Apu( WORD wAddr, BYTE byData );
void Map135_Set_PPU_Banks();

void Map136_Init();
void Map136_Write( WORD wAddr, BYTE byData );
void Map136_Apu( WORD wAddr, BYTE byData );
BYTE Map136_ReadApu( WORD wAddr );

void Map137_Init();
void Map137_Apu( WORD wAddr, BYTE byData );
void Map137_Sync();

void Map140_Init();
void Map140_Sram( WORD wAddr, BYTE byData );
void Map140_Apu( WORD wAddr, BYTE byData );

void Map142_Init();
void Map142_Write( WORD wAddr, BYTE byData );
void Map142_HSync();

void Map143_Init();
BYTE Map143_ReadApu( WORD wAddr );

void Map144_Init();
void Map144_Write( WORD wAddr, BYTE byData );

void Map145_Init();
void Map145_Apu( WORD wAddr, BYTE byData );

void Map148_Init();
void Map148_Write( WORD wAddr, BYTE byData );

void Map149_Init();
void Map149_Write( WORD wAddr, BYTE byData );

void Map150_Init();
void Map150_Apu( WORD wAddr, BYTE byData );
BYTE Map150_ReadApu( WORD wAddr );
void Map150_Sync();

void Map151_Init();
void Map151_Write( WORD wAddr, BYTE byData );

void Map153_Init();
void Map153_Write( WORD wAddr, BYTE byData );
void Map153_Sync();

void Map154_Init();
void Map154_Write( WORD wAddr, BYTE byData );

void Map156_Init();
void Map156_Write( WORD wAddr, BYTE byData );

void Map157_Init();
void Map157_Write( WORD wAddr, BYTE byData );

void Map158_Init();
void Map158_Write( WORD wAddr, BYTE byData );
void Map158_HSync();
void Map158_Sync();

void Map160_Init();
void Map160_Write( WORD wAddr, BYTE byData );
void Map160_HSync();

void Map162_Init();
void Map162_Apu( WORD wAddr, BYTE byData );
void Map162_HSync();
void Map162_Sync();
void Map162_AutoChr( BYTE byOn );
void Map162_Prg32( DWORD dwBank );

void Map163_Init();
void Map163_Apu( WORD wAddr, BYTE byData );
BYTE Map163_ReadApu( WORD wAddr );
void Map163_HSync();
void Map163_Sync();

void Map164_Init();
void Map164_Apu( WORD wAddr, BYTE byData );
BYTE Map164_ReadApu( WORD wAddr );
void Map164_HSync();
void Map164_Sync();

void Map165_Init();
void Map165_Write( WORD wAddr, BYTE byData );
void Map165_HSync();
void Map165_PPU( WORD wAddr );
void Map165_Sync();

void Map166_Init();
void Map166_Write( WORD wAddr, BYTE byData );
void Map166_Sync();

void Map167_Init();

void Map172_Init();
void Map172_Write( WORD wAddr, BYTE byData );
void Map172_Apu( WORD wAddr, BYTE byData );
BYTE Map172_ReadApu( WORD wAddr );
void Map172_Set_Chr( DWORD dwBank );

void Map173_Init();
void Map173_Write( WORD wAddr, BYTE byData );
void Map173_Apu( WORD wAddr, BYTE byData );
BYTE Map173_ReadApu( WORD wAddr );
void Map173_Sync();

void Map174_Init();
void Map174_Write( WORD wAddr, BYTE byData );

void Map176_Init();
void Map176_Write( WORD wAddr, BYTE byData );
void Map176_Apu( WORD wAddr, BYTE byData );
BYTE Map176_ReadApu( WORD wAddr );
void Map176_Sram( WORD wAddr, BYTE byData );
void Map176_Set_CPU_Banks();
void Map176_Set_PPU_Banks();
void Map176_Set_Mirror_Ram();
BYTE *Map176_Ram_Page( DWORD dwBank );
void Map176_Ram_Init();

void Map177_Init();
void Map177_Write( WORD wAddr, BYTE byData );

void Map178_Init();
void Map178_Apu( WORD wAddr, BYTE byData );
void Map178_Sync();

void Map180_Init();
void Map180_Write( WORD wAddr, BYTE byData );

void Map181_Init();
void Map181_Apu( WORD wAddr, BYTE byData );

void Map182_Init();
void Map182_Write( WORD wAddr, BYTE byData );
void Map182_HSync();

void Map183_Init();
void Map183_Write( WORD wAddr, BYTE byData );
void Map183_HSync();

void Map184_Init();
void Map184_Sram( WORD wAddr, BYTE byData );

void Map185_Init();
void Map185_Write( WORD wAddr, BYTE byData );

void Map187_Init();
void Map187_Write( WORD wAddr, BYTE byData );
void Map187_Apu( WORD wAddr, BYTE byData );
BYTE Map187_ReadApu( WORD wAddr );
void Map187_HSync();
void Map187_Set_CPU_Banks();
void Map187_Set_PPU_Banks();

void Map188_Init();
void Map188_Write( WORD wAddr, BYTE byData );

void Map189_Init();
void Map189_Apu( WORD wAddr, BYTE byData );
void Map189_Write( WORD wAddr, BYTE byData );
void Map189_HSync();

void Map190_Init();
void Map190_Write( WORD wAddr, BYTE byData );

void Map191_Init();
void Map191_Apu( WORD wAddr, BYTE byData );
void Map191_Set_CPU_Banks();
void Map191_Set_PPU_Banks();

void Map192_Init();
void Map192_Write( WORD wAddr, BYTE byData );
void Map192_Start( BYTE byFirst, BYTE byCount );
void Map192_Set_PPU_Banks();
void Map192_Mmc3_Chr( DWORD *pdwBank );

void Map193_Init();
void Map193_Sram( WORD wAddr, BYTE byData );

void Map194_Init();
void Map194_Write( WORD wAddr, BYTE byData );

void Map195_Init();
void Map195_Apu( WORD wAddr, BYTE byData );
BYTE Map195_ReadApu( WORD wAddr );
void Map195_Ram_Init();

void Map196_Init();
void Map196_Write( WORD wAddr, BYTE byData );
void Map196_Bank( WORD wAddr, BYTE byData );
void Map196_Set_CPU_Banks();

void Map197_Init();
void Map197_Write( WORD wAddr, BYTE byData );
void Map197_Sram( WORD wAddr, BYTE byData );
void Map197_Sync();

void Map198_Init();
void Map198_Write( WORD wAddr, BYTE byData );

void Map199_Init();

void Map200_Init();
void Map200_Write( WORD wAddr, BYTE byData );

void Map201_Init();
void Map201_Write( WORD wAddr, BYTE byData );

void Map202_Init();
void Map202_Apu( WORD wAddr, BYTE byData );
void Map202_Write( WORD wAddr, BYTE byData );
void Map202_WriteSub( WORD wAddr, BYTE byData );

void Map203_Init();
void Map203_Write( WORD wAddr, BYTE byData );
void Map203_Prg16( DWORD dwLow, DWORD dwHigh );
void Map203_Chr8( DWORD dwBank );

void Map204_Init();
void Map204_Write( WORD wAddr, BYTE byData );

void Map205_Init();
void Map205_Write( WORD wAddr, BYTE byData );
void Map205_Sram( WORD wAddr, BYTE byData );
void Map205_Sync();
void Map205_Banks( DWORD dwPrgAnd, DWORD dwPrgOr, DWORD dwChrAnd, DWORD dwChrOr );

void Map206_Init();
void Map206_Write( WORD wAddr, BYTE byData );
void Map206_Sync();

void Map207_Init();
void Map207_Sram( WORD wAddr, BYTE byData );

void Map208_Init();
void Map208_Write( WORD wAddr, BYTE byData );
void Map208_Apu( WORD wAddr, BYTE byData );
BYTE Map208_ReadApu( WORD wAddr );
void Map208_Sync();

void Map209_Init();
void Map209_Write( WORD wAddr, BYTE byData );
void Map209_Apu( WORD wAddr, BYTE byData );
BYTE Map209_ReadApu( WORD wAddr );
void Map209_HSync();
void Map209_Sync();

void Map210_Init();
void Map210_Write( WORD wAddr, BYTE byData );

void Map212_Init();
void Map212_Write( WORD wAddr, BYTE byData );
void Map212_Sram( WORD wAddr, BYTE byData );

void Map214_Init();
void Map214_Write( WORD wAddr, BYTE byData );

void Map215_Init();
void Map215_Write( WORD wAddr, BYTE byData );
void Map215_Apu( WORD wAddr, BYTE byData );
void Map215_Sync();

void Map216_Init();
void Map216_Write( WORD wAddr, BYTE byData );
BYTE Map216_ReadApu( WORD wAddr );

void Map217_Init();
void Map217_Write( WORD wAddr, BYTE byData );

void Map218_Init();
void Map218_VSync();

void Map219_Init();
void Map219_Write( WORD wAddr, BYTE byData );
void Map219_Apu( WORD wAddr, BYTE byData );
void Map219_Sync();

void Map221_Init();
void Map221_Write( WORD wAddr, BYTE byData );
void Map221_Sync();

void Map222_Init();
void Map222_Write( WORD wAddr, BYTE byData );

void Map224_Init();
void Map224_Write( WORD wAddr, BYTE byData );
void Map224_Apu( WORD wAddr, BYTE byData );
void Map224_Sync();

void Map225_Init();
void Map225_Write( WORD wAddr, BYTE byData );

void Map226_Init();
void Map226_Write( WORD wAddr, BYTE byData );

void Map227_Init();
void Map227_Write( WORD wAddr, BYTE byData );

void Map228_Init();
void Map228_Write( WORD wAddr, BYTE byData );

void Map229_Init();
void Map229_Write( WORD wAddr, BYTE byData );

void Map230_Init();
void Map230_Write( WORD wAddr, BYTE byData );

void Map231_Init();
void Map231_Write( WORD wAddr, BYTE byData );

void Map232_Init();
void Map232_Write( WORD wAddr, BYTE byData );

void Map233_Init();
void Map233_Write( WORD wAddr, BYTE byData );

void Map234_Init();
void Map234_Write( WORD wAddr, BYTE byData );
void Map234_Set_Banks();

void Map235_Init();
void Map235_Write( WORD wAddr, BYTE byData );

void Map236_Init();
void Map236_Write( WORD wAddr, BYTE byData );

void Map237_Init();
void Map237_Write( WORD wAddr, BYTE byData );
void Map237_Sync();

void Map238_Init();
void Map238_Apu( WORD wAddr, BYTE byData );
BYTE Map238_ReadApu( WORD wAddr );

void Map240_Init();
void Map240_Apu( WORD wAddr, BYTE byData );

void Map241_Init();
void Map241_Write( WORD wAddr, BYTE byData );

void Map242_Init();
void Map242_Write( WORD wAddr, BYTE byData );

void Map243_Init();
void Map243_Apu( WORD wAddr, BYTE byData );

void Map244_Init();
void Map244_Write( WORD wAddr, BYTE byData );

void Map245_Init();
void Map245_Write( WORD wAddr, BYTE byData );
void Map245_HSync();
#if 0
void Map245_Set_CPU_Banks();
void Map245_Set_PPU_Banks();
#endif 

void Map246_Init();
void Map246_Sram( WORD wAddr, BYTE byData );

void Map248_Init();
void Map248_Write( WORD wAddr, BYTE byData );
void Map248_Apu( WORD wAddr, BYTE byData );
void Map248_Sram( WORD wAddr, BYTE byData );
void Map248_HSync();
void Map248_Set_CPU_Banks();
void Map248_Set_PPU_Banks();

void Map249_Init();
void Map249_Write( WORD wAddr, BYTE byData );
void Map249_Apu( WORD wAddr, BYTE byData );
void Map249_HSync();

void Map250_Init();
void Map250_Write( WORD wAddr, BYTE byData );

void Map251_Init();
void Map251_Write( WORD wAddr, BYTE byData );
void Map251_Sram( WORD wAddr, BYTE byData );
void Map251_Set_Banks();

void Map252_Init();
void Map252_Write( WORD wAddr, BYTE byData );
void Map252_HSync();

void Map253_Init();
void Map253_Write( WORD wAddr, BYTE byData );
void Map253_Sync();

void Map254_Init();
void Map254_Write( WORD wAddr, BYTE byData );
void Map254_Sram( WORD wAddr, BYTE byData );

void Map255_Init();
void Map255_Write( WORD wAddr, BYTE byData );
void Map255_Apu( WORD wAddr, BYTE byData );
BYTE Map255_ReadApu( WORD wAddr );

#endif /* !InfoNES_MAPPER_H_INCLUDED */
