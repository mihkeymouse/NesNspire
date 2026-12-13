/*===================================================================*/
/*                                                                   */
/*      Mapper 126 (TEC9719: MMC3 multicart, Power Joy 84-in-1)      */
/*                                                                   */
/*===================================================================*/

/* An MMC3 ( mapper 4's code and variables ) inside a chip with four more
   registers at $6000-$6003, which the menu sets before it starts a game:
   $6000 the 128K or 256K of each ROM the MMC3 works in, $6001 whether
   the MMC3 may ask for one-screen mirroring, $6002 an 8K VROM bank for
   games that had no MMC3, $6003 the kind of board the game was made for:
   the MMC3's register 6 then is the 16K or 32K bank of an NROM, UNROM
   or ANROM game. They take a write only while the MMC3's RAM enable
   ( $A001 bit 7 ) is on, and $6003 bit 7 locks all but $6002.
   Not done: the solder pad of $6001 bit 0, and the two-chip boards
   ( NES 2.0 submappers 1 and 2 ). */

BYTE Map126_Regs[ 4 ];

/*-------------------------------------------------------------------*/
/*  The 8K PRG bank at $8000 + nSlot * $2000, before $6000's part    */
/*-------------------------------------------------------------------*/
MAP120_ONCE DWORD Map126_Prg( int nSlot )
{
  const DWORD dwR6 = Map4_Prg0;
  const DWORD dwR = ( nSlot & 1 ) ? Map4_Prg1 : dwR6;
  BYTE byMode = Map126_Regs[ 3 ] & 0x0f;

  /* 4-7 are 0-3, 8-B are C-F */
  byMode = ( byMode & 0x08 ) ? ( byMode | 0x04 ) : ( byMode & 0x03 );

  switch ( byMode )
  {
    case 0x1:
    case 0x2:  /* NROM, 16K */
      return ( dwR6 & ~1 ) | ( nSlot & 1 );
    case 0x3:  /* NROM, 32K */
      return ( dwR6 & ~3 ) | nSlot;
    case 0xf:  /* ANROM: register 6 counts 32K */
      return ( dwR6 << 2 ) | nSlot;
  }

  if ( byMode == 0x0 )
    return Map121_Mmc3Prg( nSlot );

  /* The others have the last 16K at $C000 */
  if ( nSlot >= 2 )
    return 0xfe | nSlot;

  switch ( byMode )
  {
    case 0xd:  /* UNROM: register 6 counts 16K */
      return ( dwR6 << 1 ) | nSlot;
    case 0xc:  /* ( of no use: the registers' bit 1 comes twice ) */
      return ( ( dwR & 0x0e ) << 1 ) | ( dwR & 0x03 );
    default:   /* $E ( of no use: bits 1 and 0 come twice ) */
      return ( ( dwR & 0x07 ) << 2 ) | ( dwR & 0x03 );
  }
}

/*-------------------------------------------------------------------*/
/*  Set the banks and the mirroring                                  */
/*-------------------------------------------------------------------*/
void Map126_Sync()
{
  const DWORD dwOuter = Map126_Regs[ 0 ] ^ 0x20;   /* bit 5 comes out of the chip inverted */
  int n;

  /* PRG: 128K or 256K for the game. Bits 0-2 are A17-A19, 4 is A20,
     5 is A21. */
  const DWORD dwPrgAnd = ( dwOuter & 0x40 ) ? 0x0f : 0x1f;
  const DWORD dwPrgOr = ( ( ( dwOuter & 0x07 ) << 4 ) | ( ( dwOuter & 0x30 ) << 3 ) ) & ~dwPrgAnd;

  for ( n = 0; n < 4; ++n )
    Map120_Prg8K( n, ( Map126_Prg( n ) & dwPrgAnd ) | dwPrgOr );

  /* CHR: 128K or 256K for the game. Bit 3 is A17; the PRG lines A21,
     A20 and A19 go on as A18, A19 and A20. */
  if ( NesHeader.byVRomSize > 0 )
  {
    const DWORD dwChrAnd = ( dwOuter & 0x80 ) ? 0x7f : 0xff;
    const DWORD dwChrOr = ( ( ( dwOuter & 0x08 ) << 4 ) | ( ( dwOuter & 0x20 ) << 3 ) |
                            ( ( dwOuter & 0x10 ) << 5 ) | ( ( dwOuter & 0x04 ) << 8 ) ) & ~dwChrAnd;

    for ( n = 0; n < 8; ++n )
    {
      DWORD dwBank = Map121_Mmc3Chr( n );

      /* An 8K bank from $6002 in place of the MMC3's A16-A10 */
      if ( Map126_Regs[ 3 ] & 0x10 )
        dwBank = ( dwBank & 0x80 ) | ( ( Map126_Regs[ 2 ] & 0x0f ) << 3 ) | n;
      Map120_Chr1K( n, ( dwBank & dwChrAnd ) | dwChrOr );
    }
    InfoNES_SetupChr();
  }

  /* Mirroring: an ANROM game's is bit 4 of what it thinks is its bank
     register; else the MMC3's $A000, of which bit 1 asks for one screen
     if $6001 lets it */
  if ( Map126_Regs[ 3 ] & 0x20 )
    InfoNES_Mirroring( ( Map4_Prg0 & 0x10 ) ? 2 : 3 );
  else if ( Map126_Regs[ 1 ] & Map4_Regs[ 2 ] & 0x02 )
    InfoNES_Mirroring( ( Map4_Regs[ 2 ] & 0x01 ) ? 2 : 3 );
  else
    InfoNES_Mirroring( ( Map4_Regs[ 2 ] & 0x01 ) ? 0 : 1 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 126                                            */
/*-------------------------------------------------------------------*/
void Map126_Init()
{
  /* An MMC3, but: */
  Map4_Init();
  MapperInit = Map126_Init;
  MapperWrite = Map126_Write;
  MapperSram = Map126_Sram;

  Map126_Regs[ 0 ] = Map126_Regs[ 1 ] = Map126_Regs[ 2 ] = Map126_Regs[ 3 ] = 0;
  Map126_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 126 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map126_Write( WORD wAddr, BYTE byData )
{
  /* For the UNROM and ANROM games, whose one register is anywhere in
     $8000-$FFFF, the chip changes the address the MMC3 sees: always an
     odd one, and in two of the modes always $8001 */
  if ( Map126_Regs[ 3 ] & 0x08 )
  {
    wAddr |= 0x0001;
    if ( ( Map126_Regs[ 3 ] & 0x05 ) == 0x05 )
      wAddr &= 0x9fff;
  }

  Map4_Write( wAddr, byData );

  /* The MMC3 has just set banks and mirroring of its own */
  if ( wAddr < 0xc000 )
    Map126_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 126 Write to SRAM Function                                */
/*-------------------------------------------------------------------*/
void Map126_Sram( WORD wAddr, BYTE byData )
{
  const int nReg = wAddr & 0x03;

  if ( !( Map4_Regs[ 3 ] & 0x80 ) )
    return;

  if ( nReg == 2 )
  {
    /* $6002 has locks of its own: bits 4, 5 and 6 each keep the bit
       three places lower as it is, bit 7 keeps bits 4-7 */
    const BYTE byOld = Map126_Regs[ 2 ];
    const BYTE byKeep = ( ( byOld >> 3 ) & 0x0e ) | ( ( byOld & 0x80 ) ? 0xf0 : 0x00 );
    byData = ( byData & ~byKeep ) | ( byOld & byKeep );
  }
  else if ( Map126_Regs[ 3 ] & 0x80 )
  {
    return;
  }

  Map126_Regs[ nReg ] = byData;
  Map126_Sync();
}
