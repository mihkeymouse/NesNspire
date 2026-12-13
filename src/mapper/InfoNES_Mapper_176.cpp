/*===================================================================*/
/*                                                                   */
/*     Mapper 176 (the 8025 chip: FK23C, Waixing FS005, YH-xxx)      */
/*                                                                   */
/*===================================================================*/

/* An MMC3 with four registers in front of it at $5000-$5FFF, which say
   where in a big ROM the MMC3's banks lie and how much of it they may
   reach, or put the MMC3 aside for a game without a mapper, a UNROM or a
   CNROM one. Many multicarts ( FK-xxx, YH-xxx, Rockman 6-in-1 ) and the
   Chinese single games Waixing sold again from 2005 on.

   The boards differ, and only a NES 2.0 header says which ( submapper ):
     0  LP-8002KB, SFC-12B   the plain one; pattern RAM beside the ROM
     1  FK23C / FK23CA       eight-bit MMC3 program banks, extended mode,
                             CNROM latch
     2  Waixing FS005        extended mode, $A001 as RAM register: 32K of
                             work RAM, the first 8K of pattern memory as
                             RAM, one-screen mirroring
     3  JX9003B              eight registers, more bank bits
     4  GameStar             one more program bank bit
     5  HST-162              the high program bank bits at $4800
   An old header is guessed in Map176_Init().

   Extended mode ( $5xx3 bit 1, submappers 1 and 2 ): four more MMC3 bank
   registers, 8-11, that switch the two fixed program banks and split the
   two 2K pattern banks into 1K ones.

   Not here: the solder pad that moves the registers' address ( setting 0
   is used: address bit 4 has to be set ), and what the core cannot do:
   see Map176_Ram_Page(). The scanline counter is Map4's. */

BYTE Map176_Sub;          /* the board, as above */
BYTE Map176_Regs[ 8 ];    /* $5xx0-$5xx7; [ 4 ] is submapper 5's $4800 */
BYTE Map176_Mmc3[ 12 ];   /* the MMC3's bank registers and the extended four */
BYTE Map176_Cmd;          /* $8000 */
BYTE Map176_Mirror;       /* $A000 */
BYTE Map176_Ram;          /* $A001 */
BYTE Map176_Latch;        /* the last value written to $8000-$FFFF */
BYTE Map176_Has_Cram;     /* pattern RAM beside the pattern ROM, picked by $5xx0 bit 5 */
BYTE Map176_Cram_Mask;    /* the pattern RAM's size in 1K pages, less one */

#define Map176_Ext()      ( ( Map176_Regs[ 3 ] & 0x02 ) && ( Map176_Sub == 1 || Map176_Sub == 2 ) )
#define Map176_Ram_Ext()  ( ( Map176_Ram & 0x20 ) && Map176_Sub == 2 )

/*-------------------------------------------------------------------*/
/*  Work RAM in 8K banks ( also for mappers 177 and 178 )            */
/*-------------------------------------------------------------------*/

/* Four banks, in DRAM. A cartridge whose header says battery has the
   core's 8K and nothing else: the core reads and writes that without
   asking the mapper, so every bank is the same one then. */
MAP_SMALL BYTE *Map176_Ram_Page( DWORD dwBank )
{
  return ROM_SRAM ? SRAM : &DRAM[ ( dwBank & 3 ) << 13 ];
}

MAP_SMALL void Map176_Sram( WORD wAddr, BYTE byData )
{
  SRAMBANK[ wAddr & 0x1fff ] = byData;
}

MAP_SMALL void Map176_Ram_Init()
{
  InfoNES_MemorySet( DRAM, 0, DRAM_SIZE );
  MapperSram = Map176_Sram;
  SRAMBANK = Map176_Ram_Page( 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 176 Set CPU Banks Function                                */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map176_Set_CPU_Banks()
{
  const BYTE byMode = Map176_Regs[ 0 ] & 7;
  const int bExt = Map176_Ext();
  DWORD dwBase = (DWORD)( Map176_Regs[ 1 ] & 0x7f ) << 1;   /* in 8K pages */
  DWORD adwBank[ 4 ];

  /* The bits above 2 MB, where the board has them */
  switch ( Map176_Sub )
  {
    case 2:
      dwBase |= ( (DWORD)( Map176_Regs[ 0 ] & 0x08 ) << 5 ) | ( (DWORD)( Map176_Regs[ 0 ] & 0x80 ) << 2 ) |
                ( (DWORD)( Map176_Regs[ 2 ] & 0xc0 ) << 4 ) | ( (DWORD)( Map176_Regs[ 2 ] & 0x20 ) << 7 );
      break;
    case 3:
      dwBase |= (DWORD)( Map176_Regs[ 5 ] & 0x0f ) << 8;
      break;
    case 4:
      dwBase |= (DWORD)( Map176_Regs[ 2 ] & 0x80 ) << 1;
      break;
    case 5:
      dwBase = ( dwBase & 0x3f ) | ( (DWORD)( Map176_Regs[ 4 ] & 0x3f ) << 6 );
      break;
  }

  if ( byMode <= 2 || bExt )
  {
    /* The MMC3's four banks; the mode says how many of their bits count,
       the rest comes from the base */
    DWORD dwMask = 0x3f >> byMode;
    const int nSwap = ( Map176_Cmd & 0x40 ) ? 2 : 0;

    if ( bExt || ( byMode == 0 && ( Map176_Sub == 1 || Map176_Sub == 3 ) ) )
      dwMask = 0xff;
    adwBank[ 0 ^ nSwap ] = Map176_Mmc3[ 6 ];
    adwBank[ 1 ]         = Map176_Mmc3[ 7 ];
    adwBank[ 2 ^ nSwap ] = bExt ? Map176_Mmc3[ 8 ] : 0xfe;
    adwBank[ 3 ]         = bExt ? Map176_Mmc3[ 9 ] : 0xff;
    for ( int nPage = 0; nPage < 4; ++nPage )
      adwBank[ nPage ] = ( adwBank[ nPage ] & dwMask ) | ( dwBase & ~dwMask );
  }
  else
  {
    /* No MMC3: 3 = 16K twice, 5 = UNROM ( the latch, and the last 16K of
       128K ), else 32K */
    DWORD dwLow = dwBase, dwHigh = dwBase;

    if ( byMode == 5 )
    {
      dwLow = ( dwBase & ~0x0fu ) | ( (DWORD)( Map176_Latch & 7 ) << 1 );
      dwHigh = dwBase | 0x0e;
    }
    else if ( byMode != 3 )
    {
      dwLow &= ~2u;
      dwHigh = dwLow + 2;
    }
    adwBank[ 0 ] = dwLow;
    adwBank[ 1 ] = dwLow + 1;
    adwBank[ 2 ] = dwHigh;
    adwBank[ 3 ] = dwHigh + 1;
  }

  ROMBANK0 = ROMPAGE( adwBank[ 0 ] );
  ROMBANK1 = ROMPAGE( adwBank[ 1 ] );
  ROMBANK2 = ROMPAGE( adwBank[ 2 ] );
  ROMBANK3 = ROMPAGE( adwBank[ 3 ] );
}

/*-------------------------------------------------------------------*/
/*  Mapper 176 Set PPU Banks Function                                */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map176_Set_PPU_Banks()
{
  /* The MMC3 register behind each 1K place: as an MMC3, extended mode */
  static const BYTE abyReg[ 2 ][ 8 ] = { { 0, 0, 1, 1, 2, 3, 4, 5 }, { 0, 10, 1, 11, 2, 3, 4, 5 } };
  DWORD dwBase = Map176_Regs[ 2 ];   /* in 8K banks */
  DWORD adwBank[ 8 ];
  int nPage;

  if ( Map176_Sub == 3 )
    dwBase |= (DWORD)( Map176_Regs[ 6 ] & 0x0f ) << 8;

  if ( Map176_Regs[ 0 ] & 0x40 )
  {
    /* 8K at once: the base, on submapper 1 its low bits from the CNROM
       latch unless that is switched off */
    DWORD dwMask = 0;

    if ( Map176_Sub == 1 && !( Map176_Regs[ 0 ] & 0x20 ) )
      dwMask = ( Map176_Regs[ 0 ] & 0x10 ) ? 1 : 3;
    dwBase = ( ( dwBase & ~dwMask ) | ( Map176_Latch & dwMask ) ) << 3;
    for ( nPage = 0; nPage < 8; ++nPage )
      adwBank[ nPage ] = dwBase + nPage;
  }
  else
  {
    /* The MMC3's banks inside 256K or 128K at the base */
    const DWORD dwMask = ( Map176_Regs[ 0 ] & 0x10 ) ? 0x7f : 0xff;
    const int bExt = Map176_Ext() ? 1 : 0;
    const int nSwap = ( Map176_Cmd & 0x80 ) ? 4 : 0;

    dwBase = ( dwBase << 3 ) & ~dwMask;
    for ( nPage = 0; nPage < 8; ++nPage )
    {
      DWORD dwBank = Map176_Mmc3[ abyReg[ bExt ][ nPage ] ];

      if ( !bExt && nPage < 4 )
        dwBank = ( dwBank & 0xfe ) | ( nPage & 1 );
      adwBank[ nPage ^ nSwap ] = ( dwBank & dwMask ) | dwBase;
    }
  }

  /* ROM or RAM */
  byVramWriteEnable = 0;
  for ( nPage = 0; nPage < 8; ++nPage )
  {
    const DWORD dwBank = adwBank[ nPage ];

    if ( NesHeader.byVRomSize == 0 ||
         ( Map176_Has_Cram && ( Map176_Regs[ 0 ] & 0x20 ) &&
           ( Map176_Sub == 0 || !( Map176_Regs[ 0 ] & 0x40 ) ) ) ||
         ( dwBank < 8 && Map176_Ram_Ext() && ( Map176_Ram & 0x04 ) ) )
    {
      PPUBANK[ nPage ] = CRAMPAGE( dwBank & Map176_Cram_Mask );
      byVramWriteEnable = 1;
    }
    else
    {
      PPUBANK[ nPage ] = VROMPAGE( dwBank );
    }
  }
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  Mirroring and work RAM from $A000 and $A001                      */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map176_Set_Mirror_Ram()
{
  static const BYTE abyType[ 4 ] = { 1, 0, 3, 2 };   /* vertical, horizontal, one screen */

  InfoNES_Mirroring( abyType[ Map176_Mirror & ( Map176_Ram_Ext() ? 3 : 1 ) ] );
  SRAMBANK = Map176_Ram_Page( Map176_Ram_Ext() ? Map176_Ram : 0 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 176                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map176_Init()
{
  static const BYTE abyMmc3[ 12 ] = { 0, 2, 4, 5, 6, 7, 0, 1, 0xfe, 0xff, 0xff, 0xff };
  int nIdx;

  /* An MMC3 ( for its scanline counter ), then what this chip has */
  Map4_Init();
  MapperInit = Map176_Init;
  MapperWrite = Map176_Write;
  MapperApu = Map176_Apu;
  MapperReadApu = Map176_ReadApu;
  Map176_Ram_Init();

  Map176_Sub = MapperSub;
  Map176_Cram_Mask = 7;
  if ( ( NesHeader.byInfo2 & 0x0c ) == 0x08 )
  {
    /* NES 2.0: the board, and how much pattern RAM ( 64 << n bytes ) */
    BYTE bySize = NesHeader.byReserve[ 3 ] & 0x0f;

    if ( bySize < ( NesHeader.byReserve[ 3 ] >> 4 ) )
      bySize = NesHeader.byReserve[ 3 ] >> 4;
    Map176_Has_Cram = ( bySize != 0 );
    if ( bySize >= 8 )
      Map176_Cram_Mask = ( bySize == 8 ) ? 15 : 31;
  }
  else
  {
    /* An old header: a guess. Battery: Waixing. Else the FK23C, whose
       eight-bit MMC3 banks start a ROM of more than 512K at its end,
       but for the sizes the plain board's big multicarts have, which
       start at 512K. Only the plain board is taken to have pattern RAM
       beside its ROM. */
    if ( ROM_SRAM )
      Map176_Sub = 2;
    else if ( NesHeader.byRomSize == 128 || ( NesHeader.byRomSize == 64 && NesHeader.byVRomSize == 64 ) )
      Map176_Sub = 0;
    else
      Map176_Sub = 1;
    Map176_Has_Cram = ( Map176_Sub == 0 );
  }
  if ( Map176_Sub > 1 )
    Map176_Has_Cram = 0;

  for ( nIdx = 0; nIdx < 8; ++nIdx )
    Map176_Regs[ nIdx ] = 0;
  for ( nIdx = 0; nIdx < 12; ++nIdx )
    Map176_Mmc3[ nIdx ] = abyMmc3[ nIdx ];
  Map176_Cmd = Map176_Mirror = Map176_Ram = Map176_Latch = 0;

  Map176_Set_CPU_Banks();
  Map176_Set_PPU_Banks();
  Map176_Set_Mirror_Ram();
}

/*-------------------------------------------------------------------*/
/*  Mapper 176 Write to APU Function ( $4800, $5000-$5FFF )          */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map176_Apu( WORD wAddr, BYTE byData )
{
  if ( wAddr < 0x5000 )
  {
    if ( wAddr >= 0x4800 && Map176_Sub == 5 )
    {
      Map176_Regs[ 4 ] = byData;
      Map176_Set_CPU_Banks();
    }
  }
  else if ( Map176_Ram_Ext() && !( Map176_Ram & 0x40 ) )
  {
    /* The registers are switched off: the second half of RAM bank 2 */
    Map176_Ram_Page( 2 )[ 0x1000 | ( wAddr & 0x0fff ) ] = byData;
  }
  else if ( wAddr & 0x10 )
  {
    Map176_Regs[ wAddr & ( Map176_Sub == 3 ? 7 : 3 ) ] = byData;
    Map176_Set_CPU_Banks();
    Map176_Set_PPU_Banks();
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 176 Read from APU Function                                */
/*-------------------------------------------------------------------*/
MAP_SMALL BYTE Map176_ReadApu( WORD wAddr )
{
  if ( wAddr >= 0x5000 && Map176_Ram_Ext() && !( Map176_Ram & 0x40 ) )
    return Map176_Ram_Page( 2 )[ 0x1000 | ( wAddr & 0x0fff ) ];
  return ( wAddr >> 8 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 176 Write Function                                        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map176_Write( WORD wAddr, BYTE byData )
{
  /* Every write is taken by the UNROM and CNROM latch */
  Map176_Latch = byData;
  if ( ( Map176_Regs[ 0 ] & 7 ) == 5 )
    Map176_Set_CPU_Banks();
  if ( Map176_Regs[ 0 ] & 0x40 )
    Map176_Set_PPU_Banks();

  /* The MMC3 of this chip decodes address bit 1 too: $8002, $8003 and
     so on are nothing */
  if ( wAddr & 2 )
    return;

  switch ( wAddr & 0xe001 )
  {
    case 0x8000:
      /* On the Waixing board $46 and $47 are each other */
      if ( Map176_Sub == 2 && ( byData == 0x46 || byData == 0x47 ) )
        byData ^= 1;
      Map176_Cmd = byData;
      Map176_Set_CPU_Banks();
      Map176_Set_PPU_Banks();
      break;

    case 0x8001:
    {
      const BYTE byReg = Map176_Cmd & ( Map176_Ext() ? 0x0f : 0x07 );

      if ( byReg < 12 )
      {
        Map176_Mmc3[ byReg ] = byData;
        if ( byReg >= 6 && byReg <= 9 )
          Map176_Set_CPU_Banks();
        else
          Map176_Set_PPU_Banks();
      }
      break;
    }

    case 0xa000:
      Map176_Mirror = byData;
      Map176_Set_Mirror_Ram();
      break;

    case 0xa001:
      Map176_Ram = byData;
      Map176_Set_Mirror_Ram();
      Map176_Set_PPU_Banks();
      break;

    default:
      /* $C000-$FFFF: the scanline counter */
      Map4_Write( wAddr, byData );
      break;
  }
}
