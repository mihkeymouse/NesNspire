/*===================================================================*/
/*                                                                   */
/*                     Mapper 163 (Nanjing)                          */
/*                                                                   */
/*===================================================================*/

/* Nanjing's Chinese role-playing games ( Harvest Moon, Diablo, Final
   Fantasy IV, Shui Hu Shen Shou ): mapper 162's memory ( 32K program
   banks, 8K of battery RAM, 8K of pattern RAM with the automatic
   switch ) behind a chip that the games also test:
     $5000  bit 7: the automatic pattern switch ( Map162_AutoChr )
            bits 3-0: PRG A18-A15
     $5200  bits 1-0: PRG A20-A19 ( a 1MB cartridge has both on A19 )
     $5300  bit 2 clear: A16 and A15 are 1 whatever $5000 says
            bit 0: bits 0 and 1 of what is written to $5000-$52FF
                   change places
     $5100  bit 2 and bit 0 are kept
     $5101  written with bit 0 clear while the kept bit 0 is set: the
            kept bit 2 turns over
     read at $5100, $5500, $5900, $5D00: the kept bit 2 the other way
            up, nothing in the other bits
   All zero at reset, which puts the 32K bank 3 at $8000. */

BYTE Map163_Regs[ 4 ];    /* [ 1 ]: what $5100 keeps */

/*-------------------------------------------------------------------*/
/*  Set the program bank from the registers                          */
/*-------------------------------------------------------------------*/
void Map163_Sync()
{
  DWORD dwBank = Map163_Regs[ 0 ] & 0x0f;

  if ( !( Map163_Regs[ 3 ] & 0x04 ) )
    dwBank |= 0x03;

  if ( NesHeader.byRomSize > 64 )
    dwBank |= (DWORD)( Map163_Regs[ 2 ] & 0x03 ) << 4;
  else if ( Map163_Regs[ 2 ] & 0x03 )
    dwBank |= 0x10;

  Map162_Prg32( dwBank );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 163                                            */
/*-------------------------------------------------------------------*/
void Map163_Init()
{
  /* Mapper 162's hooks and pattern RAM */
  Map162_Init();
  MapperInit = Map163_Init;
  MapperApu = Map163_Apu;
  MapperReadApu = Map163_ReadApu;
  MapperHSync = Map163_HSync;

  /* Set ROM Banks */
  Map163_Regs[ 0 ] = Map163_Regs[ 1 ] = Map163_Regs[ 2 ] = Map163_Regs[ 3 ] = 0;
  Map163_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 163 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map163_Apu( WORD wAddr, BYTE byData )
{
  const BYTE byReg = ( wAddr >> 8 ) & 0x03;

  if ( ( wAddr & 0xfc00 ) != 0x5000 )
    return;

  if ( byReg != 3 && ( Map163_Regs[ 3 ] & 0x01 ) )
    byData = ( byData & 0xfc ) | ( ( byData & 0x01 ) << 1 ) | ( ( byData >> 1 ) & 0x01 );

  if ( byReg == 1 && ( wAddr & 0x01 ) )
  {
    /* $5101 */
    if ( ( Map163_Regs[ 1 ] & 0x01 ) && !( byData & 0x01 ) )
      Map163_Regs[ 1 ] ^= 0x04;
    return;
  }

  Map163_Regs[ byReg ] = byData;
  Map163_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 163 Read from APU Function                                */
/*-------------------------------------------------------------------*/
BYTE Map163_ReadApu( WORD wAddr )
{
  if ( ( wAddr & 0xf300 ) == 0x5100 )
    return ~Map163_Regs[ 1 ] & 0x04;
  return (BYTE)( wAddr >> 8 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 163 H-Sync Function                                       */
/*-------------------------------------------------------------------*/
void Map163_HSync()
{
  Map162_AutoChr( Map163_Regs[ 0 ] & 0x80 );
}
