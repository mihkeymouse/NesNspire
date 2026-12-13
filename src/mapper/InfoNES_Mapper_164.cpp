/*===================================================================*/
/*                                                                   */
/*        Mapper 164 (Dongda PEC-9588 / Yancheng cy2000-3)           */
/*                                                                   */
/*===================================================================*/

/* The chip set of the Pyramid educational computer, used for Chinese
   role-playing games ( Final Fantasy V, Dahua Xiyou, Pokemon Gold ): up
   to 2MB of program, RAM at $6000, 8K of pattern RAM. Four registers,
   picked by the address' high byte:
     $5000  bit 4 clear: 16K at $8000 from bits 5, 3-0; $C000 is bank
                         $1F, or with bit 6 set $1C or $1E ( bit 0 );
                         name tables side by side
            bit 4 set:   32K at $8000 from bits 3-0; mirroring from
                         $5300 bit 7 ( set: side by side )
            bit 7: the one bit per pixel picture mode
     $5100  bits 1-0: PRG A20-A19, in both layouts
     $5200  the lines to the serial EEPROM ( a 93C66 ), read back at
            $5500 bit 2
   All zero at reset: the reset vector comes from 16K bank $1F.

   Not emulated: the EEPROM that the games save to ( it reads as an
   empty one that is always ready, and keeps nothing ), and of the
   picture mode only the half that is mapper 162's automatic switch ( the
   other half makes one bit plane of each pattern byte, which the
   renderer has no way to draw ). */

BYTE Map164_Regs[ 4 ];

/*-------------------------------------------------------------------*/
/*  Set the program banks and the mirroring from the registers       */
/*-------------------------------------------------------------------*/
void Map164_Sync()
{
  const BYTE byReg = Map164_Regs[ 0 ];
  const DWORD dwHigh = (DWORD)( Map164_Regs[ 1 ] & 0x03 ) << 5;   /* in 16K banks */

  if ( byReg & 0x10 )
  {
    Map162_Prg32( ( dwHigh >> 1 ) | ( byReg & 0x0f ) );
    InfoNES_Mirroring( ( Map164_Regs[ 3 ] & 0x80 ) ? 1 : 0 );
  }
  else
  {
    const DWORD dwLow = ( dwHigh | ( ( byReg & 0x20 ) >> 1 ) | ( byReg & 0x0f ) ) << 1;
    const DWORD dwFixed = ( dwHigh | ( ( byReg & 0x40 ) ? 0x1c | ( ( byReg & 0x01 ) << 1 ) : 0x1f ) ) << 1;

    ROMBANK0 = ROMPAGE( dwLow );
    ROMBANK1 = ROMPAGE( dwLow + 1 );
    ROMBANK2 = ROMPAGE( dwFixed );
    ROMBANK3 = ROMPAGE( dwFixed + 1 );
    InfoNES_Mirroring( 1 );
  }
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 164                                            */
/*-------------------------------------------------------------------*/
void Map164_Init()
{
  /* Mapper 162's hooks and pattern RAM */
  Map162_Init();
  MapperInit = Map164_Init;
  MapperApu = Map164_Apu;
  MapperReadApu = Map164_ReadApu;
  MapperHSync = Map164_HSync;

  /* Set ROM Banks */
  Map164_Regs[ 0 ] = Map164_Regs[ 1 ] = Map164_Regs[ 2 ] = Map164_Regs[ 3 ] = 0;
  Map164_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 164 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map164_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xfc00 ) == 0x5000 )
  {
    Map164_Regs[ ( wAddr >> 8 ) & 0x03 ] = byData;
    Map164_Sync();
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 164 Read from APU Function                                */
/*-------------------------------------------------------------------*/
BYTE Map164_ReadApu( WORD wAddr )
{
  /* $5500 bit 2: the EEPROM's data line the other way up, nothing in the
     other bits. The line is high when the chip is idle, ready or reading
     an empty byte. */
  if ( ( wAddr & 0xfc00 ) == 0x5400 )
    return 0;
  return (BYTE)( wAddr >> 8 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 164 H-Sync Function                                       */
/*-------------------------------------------------------------------*/
void Map164_HSync()
{
  Map162_AutoChr( Map164_Regs[ 0 ] & 0x80 );
}
