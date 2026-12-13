/*===================================================================*/
/*                                                                   */
/*               Mapper 156 (Daou DIS23C01 "Daou 245")               */
/*                                                                   */
/*===================================================================*/

/* The Korean Daou Infosys games ( Metal Force, Koko Adventure, General's
   Son ). Registers at $C000-$FFFF, picked by the low five address bits:
     $C000-$C003, $C008-$C00B  low eight bits of the 1K pattern banks 0-3, 4-7
     $C004-$C007, $C00C-$C00F  bits 9 and 8 of the same
     $C010                     16K program bank at $8000 ( $C000: the last )
     $C014                     bit 0: name tables side by side ( 0 ) or
                               one above the other ( 1 )
   Koko Adventure's board has one name table everywhere and the game never
   writes $C014: that is how every game starts here. No interrupts, RAM
   at $6000. */

/* ( called where it is: at -O3 the compiler would copy it into Map156_Init ) */
void Map0_Init() __attribute__((noinline));

BYTE Map156_Chr[ 8 ];       /* low eight bits */
BYTE Map156_ChrHigh[ 8 ];   /* bits 9 and 8 */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 156                                            */
/*-------------------------------------------------------------------*/
void Map156_Init()
{
  /* Mapper 0's hooks, RAM at $6000 and the first 8K of VROM */
  Map0_Init();
  MapperInit = Map156_Init;
  MapperWrite = Map156_Write;

  /* Set ROM Banks */
  ROMBANK0 = ROMPAGE( 0 );
  ROMBANK1 = ROMPAGE( 1 );
  ROMBANK2 = ROMLASTPAGE( 1 );
  ROMBANK3 = ROMLASTPAGE( 0 );

  /* The pattern bank registers to match */
  for ( int nBank = 0; nBank < 8; ++nBank )
  {
    Map156_Chr[ nBank ] = nBank;
    Map156_ChrHigh[ nBank ] = 0;
  }

  InfoNES_Mirroring( 3 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 156 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map156_Write( WORD wAddr, BYTE byData )
{
  const BYTE byReg = wAddr & 0x1f;

  if ( wAddr < 0xc000 )
    return;

  if ( byReg < 0x10 )
  {
    const int nBank = ( byReg & 0x03 ) | ( ( byReg & 0x08 ) >> 1 );

    if ( byReg & 0x04 )
      Map156_ChrHigh[ nBank ] = byData & 0x03;
    else
      Map156_Chr[ nBank ] = byData;
    PPUBANK[ nBank ] = VROMPAGE( ( (DWORD)Map156_ChrHigh[ nBank ] << 8 ) | Map156_Chr[ nBank ] );
    InfoNES_SetupChr();
  }
  else if ( byReg == 0x10 )
  {
    ROMBANK0 = ROMPAGE( ( byData & 0x7f ) << 1 );
    ROMBANK1 = ROMPAGE( ( ( byData & 0x7f ) << 1 ) | 1 );
  }
  else if ( byReg == 0x14 )
  {
    InfoNES_Mirroring( ( byData & 0x01 ) ? 0 : 1 );
  }
}
