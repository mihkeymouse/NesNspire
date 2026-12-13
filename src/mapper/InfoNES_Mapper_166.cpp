/*===================================================================*/
/*                                                                   */
/*          Mappers 166 and 167 (Subor learning computer)            */
/*                                                                   */
/*===================================================================*/

/* The cartridges of Subor's Chinese and Russian learning computers: up
   to 1MB of program, 8K of RAM at $6000, 8K of pattern RAM. Four
   registers, one in each 8K of $8000-$FFFF:
     $8000  bit 0: name tables side by side ( 0 ) or one above the
            other ( 1 ); bit 4: with $A000's bit 4, PRG A19
     $A000  bits 3-2: the layout
              0  switched 16K at $8000, bank $20 at $C000
              1  bank $1F at $8000, switched 16K at $C000
              2, 3  32K at $8000, its two halves the other way round
     $C000, $E000  bits 4-0: PRG A18-A14
   Every bank bit is in two registers; the two exclusive-or'ed are the
   bank number.

   Mapper 167 is the board. Mapper 166 is the number that was given to
   images of the same cartridges with their banks in another order: for
   those, layout 0 has bank 7 at $C000 and layouts 2 and 3 have the 32K's
   halves the right way round.

   The computers' keyboard is not emulated: only what a cartridge does
   with the controllers can be used. */

/* ( called where it is: at -O3 the compiler would copy it into Map166_Init ) */
void Map0_Init() __attribute__((noinline));

BYTE Map166_Regs[ 4 ];
BYTE Map166_Old;        /* 1: mapper 166's bank order */

/*-------------------------------------------------------------------*/
/*  Set the banks and the mirroring from the registers               */
/*-------------------------------------------------------------------*/
__attribute__((noinline)) void Map166_Sync()
{
  const DWORD dwBank = ( ( ( Map166_Regs[ 0 ] ^ Map166_Regs[ 1 ] ) & 0x10 ) << 1 ) |
                       ( ( Map166_Regs[ 2 ] ^ Map166_Regs[ 3 ] ) & 0x1f );
  DWORD dwLow = dwBank;
  DWORD dwHigh = dwBank;

  switch ( ( Map166_Regs[ 1 ] >> 2 ) & 0x03 )
  {
    case 0:
      dwHigh = Map166_Old ? 0x07 : 0x20;
      break;

    case 1:
      dwLow = 0x1f;
      break;

    default:
      dwLow = ( dwBank & ~1u ) | ( Map166_Old ? 0 : 1 );
      dwHigh = dwLow ^ 1;
      break;
  }

  ROMBANK0 = ROMPAGE( dwLow << 1 );
  ROMBANK1 = ROMPAGE( ( dwLow << 1 ) | 1 );
  ROMBANK2 = ROMPAGE( dwHigh << 1 );
  ROMBANK3 = ROMPAGE( ( dwHigh << 1 ) | 1 );

  InfoNES_Mirroring( ( Map166_Regs[ 0 ] & 0x01 ) ? 0 : 1 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 166                                            */
/*-------------------------------------------------------------------*/
__attribute__((noinline)) void Map166_Init()
{
  /* Mapper 0's hooks, and RAM at $6000 */
  Map0_Init();
  MapperInit = Map166_Init;
  MapperWrite = Map166_Write;

  /* Set ROM Banks */
  Map166_Old = 1;
  Map166_Regs[ 0 ] = Map166_Regs[ 1 ] = Map166_Regs[ 2 ] = Map166_Regs[ 3 ] = 0;
  Map166_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 166 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map166_Write( WORD wAddr, BYTE byData )
{
  Map166_Regs[ ( wAddr >> 13 ) & 0x03 ] = byData;
  Map166_Sync();
}
