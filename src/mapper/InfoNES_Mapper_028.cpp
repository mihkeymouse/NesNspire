/*===================================================================*/
/*                                                                   */
/*                    Mapper 28 (Action 53)                          */
/*                                                                   */
/*===================================================================*/

/* The homebrew multicart board ( Action 53, STREEMERZ ): four registers
   behind one address, $5000 picks which and $8000-$FFFF writes it. A
   game gets a piece of the ROM ( 32K to 256K, the "outer bank" ) and is
   given the banking of the board it was written for inside it: 32K
   banks, or 16K banks with the first or the last 16K of the piece fixed.
   32K of pattern RAM in 8K banks. */

BYTE Map28_Select;      /* $5000: which register */
BYTE Map28_Inner;       /* $01 ( $00, the CHR bank, is not kept ) */
BYTE Map28_Mode;        /* $80 */
BYTE Map28_Outer;       /* $81 */

/*-------------------------------------------------------------------*/
/*  Bank helpers of the simple boards ( 28-111 )                     */
/*-------------------------------------------------------------------*/

/* 16K of PRG at $8000 ( nSlot 0 ) or $C000 ( nSlot 1 ) */
NES_MAPPER_SMALL void Map28_Prg16K( int nSlot, DWORD dwBank )
{
  ROMBANK[ nSlot * 2 ]     = ROMPAGE( dwBank * 2 );
  ROMBANK[ nSlot * 2 + 1 ] = ROMPAGE( dwBank * 2 + 1 );
}

/* 8K of the 32K of pattern RAM. These boards have no CHR ROM: the RAM
   is used and written whatever the header says. */
NES_MAPPER_SMALL void Map28_Cram8K( DWORD dwBank )
{
  for ( int nPage = 0; nPage < 8; ++nPage )
    PPUBANK[ nPage ] = CRAMPAGE( ( dwBank & 3 ) * 8 + nPage );
  InfoNES_SetupChr();
  byVramWriteEnable = 1;
}

/*-------------------------------------------------------------------*/
/*  Set the PRG banks and the mirroring from the registers           */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map28_Sync()
{
  /* In 16K banks: the outer bank, and the low bits of it the game's own
     bank number may replace */
  DWORD dwOuter = (DWORD)Map28_Outer << 1;
  DWORD dwMask = ( 2u << ( ( Map28_Mode >> 4 ) & 3 ) ) - 1;
  DWORD dwInner = ( dwOuter & ~dwMask ) | ( Map28_Inner & dwMask );

  switch ( ( Map28_Mode >> 2 ) & 3 )
  {
    case 2:   /* $8000 fixed to the first 16K of the outer bank */
      Map28_Prg16K( 0, dwOuter );
      Map28_Prg16K( 1, dwInner );
      break;

    case 3:   /* $C000 fixed to its last 16K */
      Map28_Prg16K( 0, dwInner );
      Map28_Prg16K( 1, dwOuter | 1 );
      break;

    default:  /* 32K banks */
      dwInner = ( dwOuter & ~dwMask ) | ( ( Map28_Inner << 1 ) & dwMask );
      Map28_Prg16K( 0, dwInner );
      Map28_Prg16K( 1, dwInner | 1 );
      break;
  }

  /* 0 and 1: one screen, the lower or the upper; 2: vertical; 3: horizontal */
  InfoNES_Mirroring( 3 - ( Map28_Mode & 3 ) );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 28                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map28_Init()
{
  Map0_Init();

  MapperInit = Map28_Init;
  MapperWrite = Map28_Write;
  MapperApu = Map28_Apu;

  /* The last 16K of the ROM is at $C000 ( the last 32K at $8000 ) */
  Map28_Select = 0;
  Map28_Inner = 0;
  Map28_Mode = 0;
  Map28_Outer = 0xff;
  Map28_Sync();
  Map28_Cram8K( 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 28 Write to APU Function                                  */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map28_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xf000 ) == 0x5000 )
    Map28_Select = byData & 0x81;
}

/*-------------------------------------------------------------------*/
/*  Mapper 28 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map28_Write( WORD wAddr, BYTE byData )
{
  switch ( Map28_Select )
  {
    case 0x00:
      Map28_Cram8K( byData );
      break;

    case 0x01:
      Map28_Inner = byData & 0x0f;
      break;

    case 0x80:
      Map28_Mode = byData & 0x3f;
      break;

    case 0x81:
      Map28_Outer = byData;
      break;
  }

  /* With one screen, bit 4 of the two game registers says which ( as
     the boards with one screen have it in their bank register ) */
  if ( !( Map28_Select & 0x80 ) && !( Map28_Mode & 0x02 ) )
    Map28_Mode = ( Map28_Mode & 0xfe ) | ( ( byData >> 4 ) & 1 );

  Map28_Sync();
}
