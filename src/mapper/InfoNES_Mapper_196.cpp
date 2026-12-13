/*===================================================================*/
/*                                                                   */
/*                     Mapper 196 (MRCM)                             */
/*                                                                   */
/*===================================================================*/

/* An MMC3 whose address line 0 is wired to another line of the CPU, so
   that a game copied to a plain MMC3 board does not run; one variant
   also switches the whole 32K of program as mapper 189 does. Mario
   hacks of other games.

   The variants ( a NES 2.0 header's submapper ):
     1 : the MMC3's A0 is the CPU's A1
     2 : the MMC3's A0 is the CPU's A2
     3 : A1, and 32K program banks: any write to $4020-$7FFF, the high
         and the low half of the value or-ed
     0 : not known which: A0 is 1 when A1, A2 or A3 is and the CPU's A0
         is not; 32K banks from the first write to $6000-$7FFF on

   The MMC3 is Map4's. */

BYTE Map196_Prg;   /* bit 7: 32K banks are in use; bits 0-3: which */

/*-------------------------------------------------------------------*/
/*  Mapper 196 Set CPU Banks Function                                */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map196_Set_CPU_Banks()
{
  if ( Map196_Prg & 0x80 )
  {
    const DWORD dwPage = (DWORD)( Map196_Prg & 0x0f ) << 2;

    ROMBANK0 = ROMPAGE( dwPage );
    ROMBANK1 = ROMPAGE( dwPage + 1 );
    ROMBANK2 = ROMPAGE( dwPage + 2 );
    ROMBANK3 = ROMPAGE( dwPage + 3 );
  }
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 196                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map196_Init()
{
  Map4_Init();
  MapperInit = Map196_Init;
  MapperWrite = Map196_Write;

  Map196_Prg = 0;
  if ( MapperSub == 0 || MapperSub == 3 )
    MapperSram = Map196_Bank;
  if ( MapperSub == 3 )
  {
    MapperApu = Map196_Bank;
    Map196_Prg = 0x80;
    Map196_Set_CPU_Banks();
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 196 Write Function                                        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map196_Write( WORD wAddr, BYTE byData )
{
  WORD wA0;

  switch ( MapperSub )
  {
    case 1:
    case 3:
      wA0 = wAddr >> 1;
      break;
    case 2:
      wA0 = wAddr >> 2;
      break;
    default:
      wA0 = ( ( wAddr & 0x0e ) && !( wAddr & 1 ) ) ? 1 : 0;
      break;
  }
  Map4_Write( ( wAddr & 0xfffe ) | ( wA0 & 1 ), byData );

  /* ( Map4 has set its own program banks ) */
  Map196_Set_CPU_Banks();
}

/*-------------------------------------------------------------------*/
/*  The 32K program bank ( writes to $4020-$7FFF )                   */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map196_Bank( WORD wAddr, BYTE byData )
{
  if ( wAddr < 0x4020 )
    return;

  Map196_Prg = 0x80 | ( ( byData | ( byData >> 4 ) ) & 0x0f );
  Map196_Set_CPU_Banks();
}
