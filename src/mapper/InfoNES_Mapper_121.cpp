/*===================================================================*/
/*                                                                   */
/*      Mapper 121 (Kasheng A9711 and A9713: protected MMC3)         */
/*                                                                   */
/*===================================================================*/

/* An MMC3 ( mapper 4's code and variables are that part ) with a copy
   protection chip beside it. The chip answers reads of $5000-$5FFF from
   a four byte list, and through $8001 and $8003 it puts PRG banks of
   its own at $A000-$FFFF, over the MMC3's. The A9713 ( 512K of PRG )
   also has a register at $5180 that picks one of two 256K halves of
   both ROMs. On the A9711 a second 256K of VROM is simply the right
   pattern table's. */

BYTE Map121_Index;      /* the protection's mode, from $8003; 0: the MMC3's banks */
BYTE Map121_Latch;      /* the last $8001 value, its low six bits end for end */
BYTE Map121_Prg[ 3 ];   /* the protection's banks for $E000, $C000, $A000 */
BYTE Map121_Outer;      /* $5180 */
BYTE Map121_Read;       /* which of the four bytes $5000 gives */

/*-------------------------------------------------------------------*/
/*  What mapper 4's MMC3 has at a place: for the boards that put     */
/*  something around an MMC3 ( 121, 126 )                            */
/*-------------------------------------------------------------------*/

/* The 8K bank at $8000 + nSlot * $2000; the two fixed ones are $fe, $ff */
MAP120_ONCE DWORD Map121_Mmc3Prg( int nSlot )
{
  if ( nSlot & 1 )
    return ( nSlot == 3 ) ? 0xff : Map4_Prg1;
  return ( ( nSlot == 2 ) == ( Map4_Prg_Swap() != 0 ) ) ? Map4_Prg0 : 0xfe;
}

/* The 1K bank at pattern address nSlot * $400 */
MAP120_ONCE DWORD Map121_Mmc3Chr( int nSlot )
{
  if ( Map4_Chr_Swap() )
    nSlot ^= 4;
  if ( nSlot < 4 )
    return ( ( nSlot & 2 ) ? Map4_Chr23 : Map4_Chr01 ) + ( nSlot & 1 );
  return ( nSlot & 2 ) ? ( ( nSlot & 1 ) ? Map4_Chr7 : Map4_Chr6 )
                       : ( ( nSlot & 1 ) ? Map4_Chr5 : Map4_Chr4 );
}

/* A write to the MMC3 is a call of mapper 4's function from each of the
   boards ( 121, 123, 126 ), not a copy of it in each: nothing else calls
   it by name, so this changes nothing for mapper 4 itself */
void Map4_Write( WORD wAddr, BYTE byData ) __attribute__(( noinline ));

/*-------------------------------------------------------------------*/
/*  Set the banks                                                    */
/*-------------------------------------------------------------------*/
void Map121_Sync()
{
  const DWORD dwOuter = ( Map121_Outer & 0x80 ) >> 2;   /* 256K: 32 banks */
  int n;

  for ( n = 0; n < 4; ++n )
  {
    DWORD dwBank = Map121_Mmc3Prg( n );
    if ( n && Map121_Index )
      dwBank = Map121_Prg[ 3 - n ];
    Map120_Prg8K( n, ( dwBank & 0x1f ) | dwOuter );
  }

  if ( NesHeader.byVRomSize > 0 )
  {
    for ( n = 0; n < 8; ++n )
    {
      /* The 257th bank and up: A9713 ( told by its 512K of PRG ) the
         outer bank's, A9711 the right pattern table's */
      DWORD dwHigh = ( ROM_8K_Banks > 32 ) ? ( dwOuter << 3 ) : ( ( n & 4 ) << 6 );
      Map120_Chr1K( n, Map121_Mmc3Chr( n ) | dwHigh );
    }
    InfoNES_SetupChr();
  }
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 121                                            */
/*-------------------------------------------------------------------*/
void Map121_Init()
{
  /* An MMC3, but: */
  Map4_Init();
  MapperInit = Map121_Init;
  MapperWrite = Map121_Write;
  MapperApu = Map121_Apu;
  MapperReadApu = Map121_ReadApu;

  Map121_Index = 0;
  Map121_Latch = 0;
  Map121_Prg[ 0 ] = Map121_Prg[ 1 ] = Map121_Prg[ 2 ] = 0;
  Map121_Read = 0;

  /* The A9713 starts in its second half ( as FCEUX and Mesen have it:
     the wiki does not say ); with 256K of PRG the bit does nothing */
  Map121_Outer = 0x80;
  Map121_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 121 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map121_Write( WORD wAddr, BYTE byData )
{
  switch ( wAddr & 0xe003 )
  {
    case 0x8001:
      /* Kept for the next $8003; at once in the three modes that say so */
      Map121_Latch = 0;
      for ( int nBit = 0; nBit < 6; ++nBit )
        if ( byData & ( 1 << nBit ) )
          Map121_Latch |= 0x20 >> nBit;
      switch ( Map121_Index )
      {
        case 0x26: Map121_Prg[ 0 ] = Map121_Latch; break;
        case 0x28: Map121_Prg[ 1 ] = Map121_Latch; break;
        case 0x2a: Map121_Prg[ 2 ] = Map121_Latch; break;
      }
      break;

    case 0x8003:
      Map121_Index = byData & 0x3f;
      switch ( Map121_Index )
      {
        case 0x28: Map121_Prg[ 1 ] = Map121_Latch; break;
        case 0x2a: Map121_Prg[ 2 ] = Map121_Latch; break;
        case 0x2f: break;                               /* as it is */
        case 0x2c:                                      /* not a zero */
          if ( Map121_Latch )
            Map121_Prg[ 0 ] = Map121_Latch;
          break;
        case 0x20: case 0x26: case 0x29: case 0x2b: case 0x3c: case 0x3f:
          Map121_Prg[ 0 ] = Map121_Latch;
          break;
        default:
          Map121_Index = 0;                             /* back to the MMC3's banks */
          break;
      }
      /* The MMC3 takes it as a write to its $8000 */
      wAddr = 0x8000;
      break;
  }

  /* The MMC3 gets every write, and sets banks of its own on these */
  Map4_Write( wAddr, byData );
  if ( wAddr < 0xa000 )
    Map121_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 121 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map121_Apu( WORD wAddr, BYTE byData )
{
  if ( wAddr < 0x5000 )
    return;

  Map121_Read = byData & 0x03;
  if ( ( wAddr & 0xf180 ) == 0x5180 )
  {
    Map121_Outer = byData;
    Map121_Sync();
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 121 Read from APU Function                                */
/*-------------------------------------------------------------------*/
BYTE Map121_ReadApu( WORD wAddr )
{
  static const BYTE abyList[ 4 ] = { 0x83, 0x83, 0x42, 0x00 };

  if ( wAddr < 0x5000 )
    return Map0_ReadApu( wAddr );
  return abyList[ Map121_Read ];
}
