/*===================================================================*/
/*                                                                   */
/*  InfoNES_Mapper.cpp : InfoNES Mapper Function                     */
/*                                                                   */
/*  2000/05/16  InfoNES Project ( based on NesterJ and pNesX )       */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/*  Include files                                                    */
/*-------------------------------------------------------------------*/

#include "InfoNES.h"
#include "InfoNES_System.h"
#include "InfoNES_Mapper.h"
#include "K6502.h"

NES_DATA_AT( 0 )

/*-------------------------------------------------------------------*/
/*  Mapper resources                                                 */
/*-------------------------------------------------------------------*/

/* Every variable of this file lies between MapperStateBegin and
   MapperStateEnd ( its last line ): what a state file keeps of the mapper
   ( NES_State.cpp ). The file is compiled with -fno-toplevel-reorder,
   which keeps them in the order written; all but the table of mappers
   are zero at the start. tools/check_mapper_state.sh checks it. */
BYTE MapperStateBegin[ 8 ];

/* Disk System RAM */
BYTE DRAM[ DRAM_SIZE ];

/* CHR RAM pages 8-31 ( see CRAMPAGE ) */
BYTE CRAM_Ext[ CRAM_EXT_SIZE ];

/* Cartridge sizes in bank units ( see InfoNES_Mapper.h ) */
DWORD ROM_8K_Banks = 1;
DWORD ROM_8K_Mask = 0;
DWORD VROM_1K_Banks = 8;
DWORD VROM_1K_Mask = 7;
BYTE *VROM_Base = PPURAM;

/*-------------------------------------------------------------------*/
/*  InfoNES_SetupBanks() : bank counts and masks from the header     */
/*-------------------------------------------------------------------*/
void InfoNES_SetupBanks()
{
  DWORD dwPow2;

  /* PRG ROM: the loaders refuse a header without any */
  ROM_8K_Banks = NesHeader.byRomSize ? ( (DWORD)NesHeader.byRomSize << 1 ) : 2;
  for ( dwPow2 = 1; dwPow2 < ROM_8K_Banks; dwPow2 <<= 1 )
    ;
  ROM_8K_Mask = dwPow2 - 1;

  /* VROM, or the 8K of CHR RAM when there is none */
  if ( NesHeader.byVRomSize && VROM )
  {
    VROM_1K_Banks = (DWORD)NesHeader.byVRomSize << 3;
    VROM_Base = VROM;
  }
  else
  {
    VROM_1K_Banks = 8;
    VROM_Base = PPURAM;
  }
  for ( dwPow2 = 1; dwPow2 < VROM_1K_Banks; dwPow2 <<= 1 )
    ;
  VROM_1K_Mask = dwPow2 - 1;
}

/*-------------------------------------------------------------------*/
/*  Table of Mapper initialize function                              */
/*-------------------------------------------------------------------*/

struct MapperTable_tag MapperTable[] =
{
  {   0, Map0_Init   },
  {   1, Map1_Init   },
  {   2, Map2_Init   },
  {   3, Map3_Init   },
  {   4, Map4_Init   },
  {   5, Map5_Init   },
  {   6, Map6_Init   },
  {   7, Map7_Init   },
  {   8, Map8_Init   },
  {   9, Map9_Init   },
  {  10, Map10_Init  },
  {  11, Map11_Init  },
  {  12, Map12_Init  },
  {  13, Map13_Init  },
  {  14, Map14_Init  },
  {  15, Map15_Init  },
  {  16, Map16_Init  },
  {  17, Map17_Init  },
  {  18, Map18_Init  },
  {  19, Map19_Init  },
  {  20, Map20_Init  },
  {  21, Map21_Init  },
  {  22, Map22_Init  },
  {  23, Map23_Init  },
  {  24, Map24_Init  },
  {  25, Map25_Init  },
  {  26, Map26_Init  },
  {  27, Map27_Init  },
  {  28, Map28_Init  },
  {  29, Map29_Init  },
  {  30, Map30_Init  },
  {  31, Map31_Init  },
  {  32, Map32_Init  },
  {  33, Map33_Init  },
  {  34, Map34_Init  },
  {  35, Map209_Init },   /* the J.Y. Company chip of mapper 209, on a board with 8K of RAM at $6000 */
  {  36, Map36_Init  },
  {  37, Map37_Init  },
  {  38, Map38_Init  },
  {  39, Map39_Init  },
  {  40, Map40_Init  },
  {  41, Map41_Init  },
  {  42, Map42_Init  },
  {  43, Map43_Init  },
  {  44, Map44_Init  },
  {  45, Map45_Init  },
  {  46, Map46_Init  },
  {  47, Map47_Init  },
  {  48, Map48_Init  },
  {  49, Map49_Init  },
  {  50, Map50_Init  },
  {  51, Map51_Init  },
  {  52, Map52_Init  },
  {  55, Map55_Init  },
  {  56, Map56_Init  },
  {  57, Map57_Init  },
  {  58, Map58_Init  },
  {  59, Map59_Init  },
  {  60, Map60_Init  },
  {  61, Map61_Init  },
  {  62, Map62_Init  },
  {  63, Map63_Init  },
  {  64, Map64_Init  },
  {  65, Map65_Init  },
  {  66, Map66_Init  },
  {  67, Map67_Init  },
  {  68, Map68_Init  },
  {  69, Map69_Init  },
  {  70, Map70_Init  },
  {  71, Map71_Init  },
  {  72, Map72_Init  },
  {  73, Map73_Init  },
  {  74, Map74_Init  },
  {  75, Map75_Init  },
  {  76, Map76_Init  },
  {  77, Map77_Init  }, 
  {  78, Map78_Init  }, 
  {  79, Map79_Init  }, 
  {  80, Map80_Init  }, 
  {  81, Map81_Init  },
  {  82, Map82_Init  }, 
  {  83, Map83_Init  },
  {  85, Map85_Init  },
  {  86, Map86_Init  },
  {  87, Map87_Init  },
  {  88, Map88_Init  },
  {  89, Map89_Init  },
  {  90, Map90_Init  },
  {  91, Map91_Init  },
  {  92, Map92_Init  },
  {  93, Map93_Init  },
  {  94, Map94_Init  },
  {  95, Map95_Init  },
  {  96, Map96_Init  },
  {  97, Map97_Init  },
  {  99, Map99_Init  },
  { 100, Map100_Init },
  { 101, Map101_Init },
  { 103, Map103_Init },
  { 104, Map104_Init },
  { 105, Map105_Init },
  { 106, Map106_Init },
  { 107, Map107_Init },
  { 108, Map108_Init },
  { 109, Map109_Init },
  { 110, Map110_Init },
  { 111, Map111_Init },
  { 112, Map112_Init },
  { 113, Map113_Init },
  { 114, Map114_Init },
  { 115, Map115_Init },
  { 116, Map116_Init },
  { 117, Map117_Init },
  { 118, Map118_Init },
  { 119, Map119_Init },
  { 120, Map120_Init },
  { 121, Map121_Init },
  { 122, Map122_Init },
  { 123, Map123_Init },
  { 125, Map125_Init },
  { 126, Map126_Init },
  { 128, Map128_Init },
  { 129, Map58_Init  },   /* a second number that was given to mapper 58's board */
  { 130, Map130_Init },
  { 131, Map205_Init },   /* the wiki: the same board as 205 */
  { 132, Map132_Init },
  { 133, Map133_Init },
  { 134, Map134_Init },
  { 135, Map135_Init },
  { 136, Map136_Init },
  { 137, Map137_Init },
  { 138, Map137_Init },   /* Sachen 8259 B: Map137 looks at the number */
  { 139, Map137_Init },   /* Sachen 8259 C */
  { 140, Map140_Init },
  { 141, Map137_Init },   /* Sachen 8259 A */
  { 142, Map142_Init },
  { 143, Map143_Init },
  { 144, Map144_Init },
  { 145, Map145_Init },
  { 146, Map79_Init  },   /* Sachen 3015 / SA-016: the same as mapper 79's NINA-03/06 */
  { 147, Map136_Init },   /* Sachen 3018: the JV001 of 136 on other bus bits */
  { 148, Map148_Init },
  { 149, Map149_Init },
  { 150, Map150_Init },
  { 151, Map151_Init }, 
  { 152, Map70_Init  },   /* the same board with the one-screen switch: what Map70 does with bit 7 */
  { 153, Map153_Init },
  { 154, Map154_Init },
  { 155, Map1_Init   },   /* MMC1A: the RAM at $6000 cannot be switched off, which Map1 never does anyway */
  { 156, Map156_Init },
  { 157, Map157_Init },
  { 158, Map158_Init },
  { 159, Map16_Init  },   /* the LZ93D50 with the 128 byte EEPROM: Map16 has no EEPROM of either size */
  { 160, Map160_Init }, 
  { 161, Map1_Init   },   /* a number once given to Hanjuku Hero, which is an MMC1 game */
  { 162, Map162_Init },
  { 163, Map163_Init },
  { 164, Map164_Init },
  { 165, Map165_Init },
  { 166, Map166_Init },
  { 167, Map167_Init },
  { 172, Map172_Init },
  { 173, Map173_Init },
  { 174, Map174_Init },
  { 176, Map176_Init },
  { 177, Map177_Init },
  { 178, Map178_Init },
  { 179, Map176_Init },   /* a number Nestopia gave to one mapper 176 game */
  { 180, Map180_Init }, 
  { 181, Map181_Init }, 
  { 182, Map182_Init }, 
  { 183, Map183_Init }, 
  { 184, Map184_Init },
  { 185, Map185_Init }, 
  { 187, Map187_Init }, 
  { 188, Map188_Init }, 
  { 189, Map189_Init }, 
  { 190, Map190_Init },
  { 191, Map191_Init }, 
  { 192, Map192_Init },
  { 193, Map193_Init }, 
  { 194, Map194_Init }, 
  { 195, Map195_Init },
  { 196, Map196_Init },
  { 197, Map197_Init },
  { 198, Map198_Init },
  { 199, Map199_Init },
  { 200, Map200_Init },
  { 201, Map201_Init },
  { 202, Map202_Init },
  { 203, Map203_Init },
  { 204, Map204_Init },
  { 205, Map205_Init },
  { 206, Map206_Init },
  { 207, Map207_Init },
  { 208, Map208_Init },
  { 209, Map209_Init },
  { 210, Map210_Init },
  { 211, Map209_Init },   /* the same board: 211 was given out before register $D001 was understood */
  { 212, Map212_Init },
  { 213, Map58_Init  },   /* a second number for the same multicarts */
  { 214, Map214_Init },
  { 215, Map215_Init },
  { 216, Map216_Init },
  { 217, Map217_Init },
  { 218, Map218_Init },
  { 219, Map219_Init },
  { 221, Map221_Init },
  { 222, Map222_Init },
  { 223, Map199_Init },   /* the wiki: a second number of 199 */
  { 224, Map224_Init },
  { 225, Map225_Init },
  { 226, Map226_Init },
  { 227, Map227_Init },
  { 228, Map228_Init },
  { 229, Map229_Init },
  { 230, Map230_Init },
  { 231, Map231_Init },
  { 232, Map232_Init },
  { 233, Map233_Init },
  { 234, Map234_Init },
  { 235, Map235_Init },
  { 236, Map236_Init },
  { 237, Map237_Init },
  { 238, Map238_Init },
  { 240, Map240_Init },
  { 241, Map241_Init },
  { 242, Map242_Init },
  { 243, Map243_Init },
  { 244, Map244_Init },
  { 245, Map245_Init },
  { 246, Map246_Init },
  { 248, Map248_Init },
  { 249, Map249_Init },
  { 250, Map250_Init },
  { 251, Map251_Init },
  { 252, Map252_Init },
  { 253, Map253_Init },
  { 254, Map254_Init },
  { 255, Map255_Init },
  { -1, NULL }
};

/*-------------------------------------------------------------------*/
/*  body of Mapper functions                                         */
/*-------------------------------------------------------------------*/

#include "mapper/InfoNES_Mapper_000.cpp"
#include "mapper/InfoNES_Mapper_001.cpp"
#include "mapper/InfoNES_Mapper_002.cpp"
#include "mapper/InfoNES_Mapper_003.cpp"
#include "mapper/InfoNES_Mapper_004.cpp"
#include "mapper/InfoNES_Mapper_005.cpp"
#include "mapper/InfoNES_Mapper_006.cpp"
#include "mapper/InfoNES_Mapper_007.cpp"
#include "mapper/InfoNES_Mapper_008.cpp"
#include "mapper/InfoNES_Mapper_009.cpp"
#include "mapper/InfoNES_Mapper_010.cpp"
#include "mapper/InfoNES_Mapper_011.cpp"
#include "mapper/InfoNES_Mapper_012.cpp"
#include "mapper/InfoNES_Mapper_013.cpp"
#include "mapper/InfoNES_Mapper_014.cpp"
#include "mapper/InfoNES_Mapper_015.cpp"
#include "mapper/InfoNES_Mapper_016.cpp"
#include "mapper/InfoNES_Mapper_017.cpp"
#include "mapper/InfoNES_Mapper_018.cpp"
#include "mapper/InfoNES_Mapper_019.cpp"
#include "mapper/InfoNES_Mapper_020.cpp"
#include "mapper/InfoNES_Mapper_021.cpp"          
#include "mapper/InfoNES_Mapper_022.cpp"  
#include "mapper/InfoNES_Mapper_023.cpp"  
#include "mapper/InfoNES_Mapper_024.cpp"  
#include "mapper/InfoNES_Mapper_025.cpp"  
#include "mapper/InfoNES_Mapper_026.cpp"  
#include "mapper/InfoNES_Mapper_027.cpp"
#include "mapper/InfoNES_Mapper_028.cpp"
#include "mapper/InfoNES_Mapper_029.cpp"
#include "mapper/InfoNES_Mapper_030.cpp"
#include "mapper/InfoNES_Mapper_031.cpp"
#include "mapper/InfoNES_Mapper_032.cpp"  
#include "mapper/InfoNES_Mapper_033.cpp" 
#include "mapper/InfoNES_Mapper_034.cpp" 
#include "mapper/InfoNES_Mapper_036.cpp"
#include "mapper/InfoNES_Mapper_037.cpp"
#include "mapper/InfoNES_Mapper_038.cpp"
#include "mapper/InfoNES_Mapper_039.cpp"
#include "mapper/InfoNES_Mapper_040.cpp"
#include "mapper/InfoNES_Mapper_041.cpp"
#include "mapper/InfoNES_Mapper_042.cpp"
#include "mapper/InfoNES_Mapper_043.cpp"
#include "mapper/InfoNES_Mapper_044.cpp"
#include "mapper/InfoNES_Mapper_045.cpp"
#include "mapper/InfoNES_Mapper_046.cpp"
#include "mapper/InfoNES_Mapper_047.cpp"
#include "mapper/InfoNES_Mapper_048.cpp"
#include "mapper/InfoNES_Mapper_049.cpp"
#include "mapper/InfoNES_Mapper_050.cpp"
#include "mapper/InfoNES_Mapper_051.cpp"
#include "mapper/InfoNES_Mapper_052.cpp"
#include "mapper/InfoNES_Mapper_055.cpp"
#include "mapper/InfoNES_Mapper_056.cpp"
#include "mapper/InfoNES_Mapper_057.cpp"
#include "mapper/InfoNES_Mapper_058.cpp"
#include "mapper/InfoNES_Mapper_059.cpp"
#include "mapper/InfoNES_Mapper_060.cpp"
#include "mapper/InfoNES_Mapper_061.cpp"
#include "mapper/InfoNES_Mapper_062.cpp"
#include "mapper/InfoNES_Mapper_063.cpp"
#include "mapper/InfoNES_Mapper_064.cpp"
#include "mapper/InfoNES_Mapper_065.cpp"
#include "mapper/InfoNES_Mapper_066.cpp"
#include "mapper/InfoNES_Mapper_067.cpp"
#include "mapper/InfoNES_Mapper_068.cpp"
#include "mapper/InfoNES_Mapper_069.cpp"
#include "mapper/InfoNES_Mapper_070.cpp"
#include "mapper/InfoNES_Mapper_071.cpp"
#include "mapper/InfoNES_Mapper_072.cpp"
#include "mapper/InfoNES_Mapper_073.cpp"
#include "mapper/InfoNES_Mapper_074.cpp"
#include "mapper/InfoNES_Mapper_075.cpp"
#include "mapper/InfoNES_Mapper_076.cpp"
#include "mapper/InfoNES_Mapper_077.cpp"
#include "mapper/InfoNES_Mapper_078.cpp"
#include "mapper/InfoNES_Mapper_079.cpp"
#include "mapper/InfoNES_Mapper_080.cpp"
#include "mapper/InfoNES_Mapper_081.cpp"
#include "mapper/InfoNES_Mapper_082.cpp"
#include "mapper/InfoNES_Mapper_083.cpp"
#include "mapper/InfoNES_Mapper_085.cpp"
#include "mapper/InfoNES_Mapper_086.cpp"
#include "mapper/InfoNES_Mapper_087.cpp"
#include "mapper/InfoNES_Mapper_088.cpp"
#include "mapper/InfoNES_Mapper_089.cpp"
#include "mapper/InfoNES_Mapper_090.cpp"
#include "mapper/InfoNES_Mapper_091.cpp"
#include "mapper/InfoNES_Mapper_092.cpp"
#include "mapper/InfoNES_Mapper_093.cpp"
#include "mapper/InfoNES_Mapper_094.cpp"
#include "mapper/InfoNES_Mapper_095.cpp"
#include "mapper/InfoNES_Mapper_096.cpp"
#include "mapper/InfoNES_Mapper_097.cpp"
#include "mapper/InfoNES_Mapper_099.cpp"
#include "mapper/InfoNES_Mapper_100.cpp"
#include "mapper/InfoNES_Mapper_101.cpp"
#include "mapper/InfoNES_Mapper_103.cpp"
#include "mapper/InfoNES_Mapper_104.cpp"
#include "mapper/InfoNES_Mapper_105.cpp"
#include "mapper/InfoNES_Mapper_106.cpp"
#include "mapper/InfoNES_Mapper_107.cpp"
#include "mapper/InfoNES_Mapper_108.cpp"
#include "mapper/InfoNES_Mapper_109.cpp"
#include "mapper/InfoNES_Mapper_110.cpp"
#include "mapper/InfoNES_Mapper_111.cpp"
#include "mapper/InfoNES_Mapper_112.cpp"
#include "mapper/InfoNES_Mapper_113.cpp"
#include "mapper/InfoNES_Mapper_114.cpp"
#include "mapper/InfoNES_Mapper_115.cpp"
#include "mapper/InfoNES_Mapper_116.cpp"
#include "mapper/InfoNES_Mapper_117.cpp"
#include "mapper/InfoNES_Mapper_118.cpp"
#include "mapper/InfoNES_Mapper_119.cpp"
#include "mapper/InfoNES_Mapper_120.cpp"
#include "mapper/InfoNES_Mapper_121.cpp"
#include "mapper/InfoNES_Mapper_122.cpp"
#include "mapper/InfoNES_Mapper_123.cpp"
#include "mapper/InfoNES_Mapper_125.cpp"
#include "mapper/InfoNES_Mapper_126.cpp"
#include "mapper/InfoNES_Mapper_128.cpp"
#include "mapper/InfoNES_Mapper_130.cpp"
#include "mapper/InfoNES_Mapper_132.cpp"
#include "mapper/InfoNES_Mapper_133.cpp"
#include "mapper/InfoNES_Mapper_134.cpp"
#include "mapper/InfoNES_Mapper_135.cpp"
#include "mapper/InfoNES_Mapper_136.cpp"
#include "mapper/InfoNES_Mapper_137.cpp"
#include "mapper/InfoNES_Mapper_140.cpp"
#include "mapper/InfoNES_Mapper_142.cpp"
#include "mapper/InfoNES_Mapper_143.cpp"
#include "mapper/InfoNES_Mapper_144.cpp"
#include "mapper/InfoNES_Mapper_145.cpp"
#include "mapper/InfoNES_Mapper_148.cpp"
#include "mapper/InfoNES_Mapper_149.cpp"
#include "mapper/InfoNES_Mapper_150.cpp"
#include "mapper/InfoNES_Mapper_151.cpp"
#include "mapper/InfoNES_Mapper_153.cpp"
#include "mapper/InfoNES_Mapper_154.cpp"
#include "mapper/InfoNES_Mapper_156.cpp"
#include "mapper/InfoNES_Mapper_157.cpp"
#include "mapper/InfoNES_Mapper_158.cpp"
#include "mapper/InfoNES_Mapper_160.cpp"
#include "mapper/InfoNES_Mapper_162.cpp"
#include "mapper/InfoNES_Mapper_163.cpp"
#include "mapper/InfoNES_Mapper_164.cpp"
#include "mapper/InfoNES_Mapper_165.cpp"
#include "mapper/InfoNES_Mapper_166.cpp"
#include "mapper/InfoNES_Mapper_167.cpp"
#include "mapper/InfoNES_Mapper_172.cpp"
#include "mapper/InfoNES_Mapper_173.cpp"
#include "mapper/InfoNES_Mapper_174.cpp"
#include "mapper/InfoNES_Mapper_176.cpp"
#include "mapper/InfoNES_Mapper_177.cpp"
#include "mapper/InfoNES_Mapper_178.cpp"
#include "mapper/InfoNES_Mapper_180.cpp"
#include "mapper/InfoNES_Mapper_181.cpp"
#include "mapper/InfoNES_Mapper_182.cpp"
#include "mapper/InfoNES_Mapper_183.cpp"
#include "mapper/InfoNES_Mapper_184.cpp"
#include "mapper/InfoNES_Mapper_185.cpp"
#include "mapper/InfoNES_Mapper_187.cpp"
#include "mapper/InfoNES_Mapper_188.cpp"
#include "mapper/InfoNES_Mapper_189.cpp"
#include "mapper/InfoNES_Mapper_190.cpp"
#include "mapper/InfoNES_Mapper_191.cpp"
#include "mapper/InfoNES_Mapper_192.cpp"
#include "mapper/InfoNES_Mapper_193.cpp"
#include "mapper/InfoNES_Mapper_194.cpp"
#include "mapper/InfoNES_Mapper_195.cpp"
#include "mapper/InfoNES_Mapper_196.cpp"
#include "mapper/InfoNES_Mapper_197.cpp"
#include "mapper/InfoNES_Mapper_198.cpp"
#include "mapper/InfoNES_Mapper_199.cpp"
#include "mapper/InfoNES_Mapper_200.cpp"
#include "mapper/InfoNES_Mapper_201.cpp"
#include "mapper/InfoNES_Mapper_202.cpp"
#include "mapper/InfoNES_Mapper_203.cpp"
#include "mapper/InfoNES_Mapper_204.cpp"
#include "mapper/InfoNES_Mapper_205.cpp"
#include "mapper/InfoNES_Mapper_206.cpp"
#include "mapper/InfoNES_Mapper_207.cpp"
#include "mapper/InfoNES_Mapper_208.cpp"
#include "mapper/InfoNES_Mapper_209.cpp"
#include "mapper/InfoNES_Mapper_210.cpp"
#include "mapper/InfoNES_Mapper_212.cpp"
#include "mapper/InfoNES_Mapper_214.cpp"
#include "mapper/InfoNES_Mapper_215.cpp"
#include "mapper/InfoNES_Mapper_216.cpp"
#include "mapper/InfoNES_Mapper_217.cpp"
#include "mapper/InfoNES_Mapper_218.cpp"
#include "mapper/InfoNES_Mapper_219.cpp"
#include "mapper/InfoNES_Mapper_221.cpp"
#include "mapper/InfoNES_Mapper_222.cpp"
#include "mapper/InfoNES_Mapper_224.cpp"
#include "mapper/InfoNES_Mapper_225.cpp"
#include "mapper/InfoNES_Mapper_226.cpp"
#include "mapper/InfoNES_Mapper_227.cpp"
#include "mapper/InfoNES_Mapper_228.cpp"
#include "mapper/InfoNES_Mapper_229.cpp"
#include "mapper/InfoNES_Mapper_230.cpp"
#include "mapper/InfoNES_Mapper_231.cpp"
#include "mapper/InfoNES_Mapper_232.cpp"
#include "mapper/InfoNES_Mapper_233.cpp"
#include "mapper/InfoNES_Mapper_234.cpp"
#include "mapper/InfoNES_Mapper_235.cpp"
#include "mapper/InfoNES_Mapper_236.cpp"
#include "mapper/InfoNES_Mapper_237.cpp"
#include "mapper/InfoNES_Mapper_238.cpp"
#include "mapper/InfoNES_Mapper_240.cpp"
#include "mapper/InfoNES_Mapper_241.cpp"
#include "mapper/InfoNES_Mapper_242.cpp"
#include "mapper/InfoNES_Mapper_243.cpp"
#include "mapper/InfoNES_Mapper_244.cpp"
#include "mapper/InfoNES_Mapper_245.cpp"
#include "mapper/InfoNES_Mapper_246.cpp"
#include "mapper/InfoNES_Mapper_248.cpp"
#include "mapper/InfoNES_Mapper_249.cpp"
#include "mapper/InfoNES_Mapper_250.cpp"
#include "mapper/InfoNES_Mapper_251.cpp"
#include "mapper/InfoNES_Mapper_252.cpp"
#include "mapper/InfoNES_Mapper_253.cpp"
#include "mapper/InfoNES_Mapper_254.cpp"
#include "mapper/InfoNES_Mapper_255.cpp"

BYTE MapperStateEnd[ 8 ];

/* End of InfoNES_Mapper.cpp */
