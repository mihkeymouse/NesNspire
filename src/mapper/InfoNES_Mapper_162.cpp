/*===================================================================*/
/*                                                                   */
/*                 Mapper 162 (Waixing FS304)                        */
/*                                                                   */
/*===================================================================*/

/* Waixing's and Nanjing's Chinese role-playing games ( the Zelda and
   Fire Emblem conversions, Liang Shan Ying Xiong ): up to 4MB of program
   switched 32K at a time, 8K of battery RAM at $6000, 8K of pattern RAM.
   Four registers, picked by the address' high byte:
     $5000  bit 7: the automatic pattern switch ( below )
            bits 3-2: PRG A18-A17; bits 1-0: A16-A15 when $5300 says so
     $5100  bit 1: A15 when $5300 bit 0 is clear
     $5200  bits 1-0: A20-A19
     $5300  bit 2: A16 is $5000 bit 1 ( else 1 )
            bit 0: A15 is $5000 bit 0 if bit 2 is set, else 1
                   ( clear: A15 is $5100 bit 1 )
   All zero at reset, which puts the 32K bank 2 at $8000. */

/* ( called where it is: at -O3 the compiler would copy it into Map162_Init ) */
void Map0_Init() __attribute__((noinline));

BYTE Map162_Regs[ 4 ];

/*-------------------------------------------------------------------*/
/*  The automatic pattern switch of mappers 162, 163 and 164         */
/*-------------------------------------------------------------------*/

/* When it is on, the board gives the 8K of pattern RAM its top address
   line itself: from the name table row the PPU last fetched from. Rows
   0-15 of a name table are drawn ( and their scanlines' sprites ) with
   the first 4K in both pattern tables, rows 16-29 with the second 4K: a
   whole-screen picture of more than 256 tiles. Here the two halves are
   put in place for the scanline that is about to be drawn; outside the
   picture and with the screen off the RAM is the plain 8K. */

BYTE Map162_ChrNow;     /* in place now: 0 the plain 8K, 1 the first 4K twice, 2 the second 4K twice */

__attribute__((noinline)) void Map162_AutoChr( BYTE byOn )
{
  BYTE byWant = 0;
  int nPage;

  if ( byOn && PPU_Scanline <= 239 && ( PPU_R1 & ( R1_SHOW_SCR | R1_SHOW_SP ) ) )
  {
    /* The scanline's name table row, as InfoNES_DrawBg() works it out */
    int nRow = PPU_Scr_V_Byte + ( PPU_Scanline >> 3 ) + ( ( PPU_Scr_V_Bit + ( PPU_Scanline & 7 ) ) >> 3 );
    if ( nRow > 29 )
      nRow -= 30;
    byWant = ( nRow < 16 ) ? 1 : 2;
  }

  if ( byWant == Map162_ChrNow )
    return;
  Map162_ChrNow = byWant;

  /* ( a loop, not eight copies of its body ) */
#pragma GCC unroll 1
  for ( nPage = 0; nPage < 8; ++nPage )
    PPUBANK[ nPage ] = CRAMPAGE( byWant ? ( ( byWant - 1 ) << 2 ) | ( nPage & 3 ) : nPage );
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  A 32K program bank at $8000 ( mappers 162, 163, 164 )            */
/*-------------------------------------------------------------------*/
__attribute__((noinline)) void Map162_Prg32( DWORD dwBank )
{
  dwBank <<= 2;
  ROMBANK0 = ROMPAGE( dwBank + 0 );
  ROMBANK1 = ROMPAGE( dwBank + 1 );
  ROMBANK2 = ROMPAGE( dwBank + 2 );
  ROMBANK3 = ROMPAGE( dwBank + 3 );
}

/*-------------------------------------------------------------------*/
/*  Set the program bank from the registers                          */
/*-------------------------------------------------------------------*/
void Map162_Sync()
{
  const BYTE byMode = Map162_Regs[ 3 ];
  DWORD dwBank = ( (DWORD)( Map162_Regs[ 2 ] & 0x03 ) << 4 ) | ( Map162_Regs[ 0 ] & 0x0c );

  /* A16 */
  dwBank |= ( byMode & 0x04 ) ? ( Map162_Regs[ 0 ] & 0x02 ) : 0x02;

  /* A15 */
  if ( !( byMode & 0x01 ) )
    dwBank |= ( Map162_Regs[ 1 ] >> 1 ) & 0x01;
  else
    dwBank |= ( byMode & 0x04 ) ? ( Map162_Regs[ 0 ] & 0x01 ) : 0x01;

  Map162_Prg32( dwBank );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 162                                            */
/*-------------------------------------------------------------------*/
__attribute__((noinline)) void Map162_Init()
{
  /* Mapper 0's hooks, and RAM at $6000 */
  Map0_Init();
  MapperInit = Map162_Init;
  MapperApu = Map162_Apu;
  MapperHSync = Map162_HSync;

  /* Set ROM Banks */
  Map162_Regs[ 0 ] = Map162_Regs[ 1 ] = Map162_Regs[ 2 ] = Map162_Regs[ 3 ] = 0;
  Map162_Sync();

  /* ( the pattern RAM is the plain 8K after a reset: InfoNES_SetupPPU() ) */
  Map162_ChrNow = 0;
}

/*-------------------------------------------------------------------*/
/*  Mapper 162 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map162_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xfc00 ) == 0x5000 )
  {
    Map162_Regs[ ( wAddr >> 8 ) & 0x03 ] = byData;
    Map162_Sync();
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 162 H-Sync Function                                       */
/*-------------------------------------------------------------------*/
void Map162_HSync()
{
  Map162_AutoChr( Map162_Regs[ 0 ] & 0x80 );
}
