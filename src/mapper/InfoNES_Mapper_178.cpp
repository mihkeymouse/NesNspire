/*===================================================================*/
/*                                                                   */
/*       Mapper 178 (Waixing FS305, Nanjing NJ0430, GameStar)        */
/*                                                                   */
/*===================================================================*/

/* Four registers at $4800-$4803, 8K of pattern RAM:

     $4800 bit 0    : mirroring, 0 = vertical, 1 = horizontal
           bits 1-2 : how the program is switched
                        0 = 32K
                        1 = 16K at $8000, the last 16K of 128K at $C000
                        2 = one 16K bank at $8000 and again at $C000
                        3 = as 1, but the bank at $C000 is the last or
                            the one before it, by bit 0 of $4801
     $4801 bits 0-2 : the 16K bank inside 128K
     $4802          : which 128K
     $4803          : the 8K bank of work RAM at $6000
                      ( see Map176_Ram_Page() )

   Not here: the infrared sensor, the speech chip and the solder pads of
   submappers 1 to 3. The educational cartridges want a Dendy's timing. */

BYTE Map178_Regs[ 4 ];

/*-------------------------------------------------------------------*/
/*  Set the banks from the registers                                 */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map178_Sync()
{
  DWORD dwLow = ( (DWORD)Map178_Regs[ 2 ] << 3 ) | ( Map178_Regs[ 1 ] & 7 );   /* in 16K */
  DWORD dwHigh;

  switch ( ( Map178_Regs[ 0 ] >> 1 ) & 3 )
  {
    case 0:
      dwLow &= ~1u;
      dwHigh = dwLow | 1;
      break;
    case 1:
      dwHigh = dwLow | 7;
      break;
    case 2:
      dwHigh = dwLow;
      break;
    default:
      dwHigh = dwLow | 6;
      break;
  }
  ROMBANK0 = ROMPAGE( dwLow << 1 );
  ROMBANK1 = ROMPAGE( ( dwLow << 1 ) + 1 );
  ROMBANK2 = ROMPAGE( dwHigh << 1 );
  ROMBANK3 = ROMPAGE( ( dwHigh << 1 ) + 1 );

  SRAMBANK = Map176_Ram_Page( Map178_Regs[ 3 ] );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 178                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map178_Init()
{
  /* A cartridge without a mapper, then the registers: all 0 */
  Map0_Init();
  MapperInit = Map178_Init;
  MapperApu = Map178_Apu;
  Map176_Ram_Init();

  Map178_Regs[ 0 ] = Map178_Regs[ 1 ] = Map178_Regs[ 2 ] = Map178_Regs[ 3 ] = 0;
  Map178_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 178 Write to APU Function ( $4800-$4FFF )                 */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map178_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xf800 ) != 0x4800 )
    return;

  Map178_Regs[ wAddr & 3 ] = byData;
  Map178_Sync();
  if ( ( wAddr & 3 ) == 0 )
    InfoNES_Mirroring( ( byData & 1 ) ? 0 : 1 );
}
