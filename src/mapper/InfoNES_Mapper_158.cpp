/*===================================================================*/
/*                                                                   */
/*           Mapper 158 (Tengen 800037: RAMBO-1, Alien Syndrome)     */
/*                                                                   */
/*===================================================================*/

/* Tengen's RAMBO-1 chip on the board that has no mirroring switch: as
   TLSROM does with the MMC3, bit 7 of each of the four 1K pattern banks
   at $0000-$0FFF says which of the two name tables is at $2000, $2400,
   $2800, $2C00. $A000 does nothing.

   The chip itself ( written here from its description, not taken from
   Map64, which has no interrupt counter and no 1K mode ):
     $8000  bits 0-3: the register $8001 writes to
            bit 5: R0 and R1 are 1K banks, R8 and R9 the 1K after each
            bit 6: $8000 and $C000 change places ( R6 / RF )
            bit 7: the two halves of the pattern memory change places
     R0, R1 2K ( or 1K ) at $0000, $0800; R2-R5 1K at $1000-$1C00;
     R8, R9 1K at $0400, $0C00; R6, R7, RF 8K at $8000, $A000, $C000
     $C000  the counter's start value
     $C001  bit 0: the counter counts scanlines ( 0 ) or every fourth CPU
            cycle ( 1 ); it starts again at the next count
     $E000  interrupt off and taken back, $E001 interrupt on
   The CPU cycle mode is counted here once a scanline, 113 cycles at a
   time, so its interrupt can come up to a scanline late. */

/* ( called where it is: at -O3 the compiler would copy it into Map158_Init ) */
void Map0_Init() __attribute__((noinline));

BYTE Map158_Cmd;
BYTE Map158_Regs[ 16 ];

BYTE Map158_IRQ_Latch;
BYTE Map158_IRQ_Cnt;
BYTE Map158_IRQ_Cycles;     /* $C001 bit 0 */
BYTE Map158_IRQ_Reload;     /* $C001 was written: start again at the next count */
BYTE Map158_IRQ_Enable;
BYTE Map158_IRQ_Request;
BYTE Map158_IRQ_Presc;      /* CPU cycles not yet counted ( 0-3 ) */

/*-------------------------------------------------------------------*/
/*  Set the banks and the name tables from the registers             */
/*-------------------------------------------------------------------*/
__attribute__((noinline)) void Map158_Sync()
{
  BYTE abyChr[ 8 ];
  const int nSwap = ( Map158_Cmd & 0x80 ) ? 4 : 0;
  int nBank;

  if ( Map158_Cmd & 0x20 )
  {
    abyChr[ 0 ] = Map158_Regs[ 0 ];
    abyChr[ 1 ] = Map158_Regs[ 8 ];
    abyChr[ 2 ] = Map158_Regs[ 1 ];
    abyChr[ 3 ] = Map158_Regs[ 9 ];
  }
  else
  {
    abyChr[ 0 ] = Map158_Regs[ 0 ] & 0xfe;
    abyChr[ 1 ] = Map158_Regs[ 0 ] | 0x01;
    abyChr[ 2 ] = Map158_Regs[ 1 ] & 0xfe;
    abyChr[ 3 ] = Map158_Regs[ 1 ] | 0x01;
  }
  abyChr[ 4 ] = Map158_Regs[ 2 ];
  abyChr[ 5 ] = Map158_Regs[ 3 ];
  abyChr[ 6 ] = Map158_Regs[ 4 ];
  abyChr[ 7 ] = Map158_Regs[ 5 ];

  /* ( a loop, not eight copies of its body ) */
#pragma GCC unroll 1
  for ( nBank = 0; nBank < 8; ++nBank )
    PPUBANK[ nBank ^ nSwap ] = VROMPAGE( abyChr[ nBank ] );
  InfoNES_SetupChr();

  /* The name tables: bit 7 of what is now at $0000, $0400, $0800, $0C00 ( this board's; mapper 64's has a
     mirroring register instead, InfoNES_Mapper_064.cpp ) */
  if ( MapperInit != Map64_Init )
    for ( nBank = 0; nBank < 4; ++nBank )
      PPUBANK[ NAME_TABLE0 + nBank ] = VRAMPAGE( abyChr[ nBank ^ nSwap ] >> 7 );

  nBank = ( Map158_Cmd & 0x40 ) ? 15 : 6;
  ROMBANK0 = ROMPAGE( Map158_Regs[ nBank ] );
  ROMBANK1 = ROMPAGE( Map158_Regs[ 7 ] );
  ROMBANK2 = ROMPAGE( Map158_Regs[ nBank ^ 9 ] );   /* 6 <-> 15 */
  ROMBANK3 = ROMLASTPAGE( 0 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 158                                            */
/*-------------------------------------------------------------------*/
void Map158_Init()
{
  /* Mapper 0's hooks, and RAM at $6000 */
  Map0_Init();
  MapperInit = Map158_Init;
  MapperWrite = Map158_Write;
  MapperHSync = Map158_HSync;

  /* The registers: the chip does not say how it starts, only $E000 is
     sure to be the last bank. The same start as the MMC3's here, with the
     second last bank at $C000. */
  InfoNES_MemorySet( Map158_Regs, 0, sizeof Map158_Regs );
  Map158_Cmd = 0;
  Map158_Regs[ 1 ] = 2;
  Map158_Regs[ 2 ] = 4;
  Map158_Regs[ 3 ] = 5;
  Map158_Regs[ 4 ] = 6;
  Map158_Regs[ 5 ] = 7;
  Map158_Regs[ 7 ] = 1;
  Map158_Regs[ 8 ] = 1;
  Map158_Regs[ 9 ] = 3;
  Map158_Regs[ 15 ] = (BYTE)( ROM_8K_Banks - 2 );
  Map158_Sync();

  Map158_IRQ_Latch = 0;
  Map158_IRQ_Cnt = 0;
  Map158_IRQ_Cycles = 0;
  Map158_IRQ_Reload = 0;
  Map158_IRQ_Enable = 0;
  Map158_IRQ_Request = 0;
  Map158_IRQ_Presc = 0;
}

/*-------------------------------------------------------------------*/
/*  Mapper 158 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map158_Write( WORD wAddr, BYTE byData )
{
  switch ( wAddr & 0xe001 )
  {
    case 0x8000:
      Map158_Cmd = byData;
      Map158_Sync();
      break;

    case 0x8001:
      Map158_Regs[ Map158_Cmd & 0x0f ] = byData;
      Map158_Sync();
      break;

    case 0xc000:
      Map158_IRQ_Latch = byData;
      break;

    case 0xc001:
      Map158_IRQ_Cycles = byData & 0x01;
      Map158_IRQ_Reload = 1;
      Map158_IRQ_Presc = 0;
      break;

    case 0xe000:
      Map158_IRQ_Enable = 0;
      Map158_IRQ_Request = 0;
      break;

    case 0xe001:
      Map158_IRQ_Enable = 1;
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  One count of the interrupt counter                               */
/*-------------------------------------------------------------------*/
static __attribute__((noinline)) void Map158_Count()
{
  if ( Map158_IRQ_Reload )
  {
    /* ( the chip starts one higher after $C001, unless from 0 ) */
    Map158_IRQ_Cnt = Map158_IRQ_Latch ? ( Map158_IRQ_Latch | 0x01 ) : 0;
    Map158_IRQ_Reload = 0;
  }
  else if ( Map158_IRQ_Cnt == 0 )
    Map158_IRQ_Cnt = Map158_IRQ_Latch;
  else
    --Map158_IRQ_Cnt;

  if ( Map158_IRQ_Cnt == 0 && Map158_IRQ_Enable )
    Map158_IRQ_Request = 1;
}

/*-------------------------------------------------------------------*/
/*  Mapper 158 H-Sync Function                                       */
/*-------------------------------------------------------------------*/
void Map158_HSync()
{
  if ( Map158_IRQ_Cycles )
  {
    unsigned uCycles = Map158_IRQ_Presc + STEP_PER_SCANLINE;

    for ( ; uCycles >= 4; uCycles -= 4 )
      Map158_Count();
    Map158_IRQ_Presc = (BYTE)uCycles;
  }
  else if ( PPU_Scanline <= 239 && ( PPU_R1 & ( R1_SHOW_SCR | R1_SHOW_SP ) ) )
  {
    Map158_Count();
  }

  if ( Map158_IRQ_Request )
    IRQ_REQ;
}
