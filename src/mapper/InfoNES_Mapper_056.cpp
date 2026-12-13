/*===================================================================*/
/*                                                                   */
/*           Mapper 56 (Kaiser KS202: Super Mario Bros. 3)           */
/*                                                                   */
/*===================================================================*/

/* An unlicensed Super Mario Bros. 3. Kaiser's chip ( made after
   Konami's VRC3 ) counts CPU cycles for the interrupt at $8000-$DFFF and
   has three 8K PRG bank registers behind $E000 ( which ) and $F000
   ( value ); latches around it add a fifth PRG bank bit for each 8K
   ( $F000-$F003 ), the mirroring ( $F800 ) and eight 1K CHR banks
   ( $FC00-$FC07 ). $E000-$FFFF is the last bank of either half of the
   ROM. 8K of RAM at $6000.

   The counter is stepped a scanline's cycles at a time. */

BYTE Map56_Select;      /* $E000 */
BYTE Map56_Prg[ 4 ];    /* bits 0-3 from the chip, bit 4 from the latch */

BYTE  Map56_IRQ_Enable;
WORD  Map56_IRQ_Latch;
DWORD Map56_IRQ_Cnt;

/*-------------------------------------------------------------------*/
/*  Set the PRG banks                                                */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map56_Sync()
{
  ROMBANK0 = ROMPAGE( Map56_Prg[ 0 ] );
  ROMBANK1 = ROMPAGE( Map56_Prg[ 1 ] );
  ROMBANK2 = ROMPAGE( Map56_Prg[ 2 ] );
  ROMBANK3 = ROMPAGE( Map56_Prg[ 3 ] | 0x0f );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 56                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map56_Init()
{
  Map0_Init();

  MapperInit = Map56_Init;
  MapperWrite = Map56_Write;
  MapperHSync = Map56_HSync;

  /* The game expects the latches' PRG bit to start as 1 */
  Map56_Prg[ 0 ] = Map56_Prg[ 1 ] = Map56_Prg[ 2 ] = Map56_Prg[ 3 ] = 0x10;
  Map56_Select = 0;
  Map56_IRQ_Enable = 0;
  Map56_IRQ_Latch = 0;
  Map56_IRQ_Cnt = 0;
  Map56_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 56 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map56_Write( WORD wAddr, BYTE byData )
{
  int nShift = ( ( wAddr >> 12 ) & 3 ) * 4;

  switch ( wAddr & 0xf000 )
  {
    /* The counter's start value, four bits at a time */
    case 0x8000:
    case 0x9000:
    case 0xa000:
    case 0xb000:
      Map56_IRQ_Latch = ( Map56_IRQ_Latch & ~( 0x0f << nShift ) ) | ( ( byData & 0x0f ) << nShift );
      break;

    case 0xc000:
      Map56_IRQ_Enable = byData & 0x0f;
      if ( Map56_IRQ_Enable )
        Map56_IRQ_Cnt = Map56_IRQ_Latch;
      break;

    case 0xd000:  /* Acknowledge */
      break;

    case 0xe000:
      Map56_Select = byData & 0x07;
      break;

    case 0xf000:
      /* The chip's register that $E000 chose ( 1-3 ), and at the same
         time the latch at this address */
      if ( Map56_Select >= 1 && Map56_Select <= 3 )
        Map56_Prg[ Map56_Select - 1 ] = ( Map56_Prg[ Map56_Select - 1 ] & 0x10 ) | ( byData & 0x0f );

      switch ( wAddr & 0xfc00 )
      {
        case 0xf000:
          Map56_Prg[ wAddr & 3 ] = ( Map56_Prg[ wAddr & 3 ] & 0x0f ) | ( byData & 0x10 );
          break;

        case 0xf800:
          InfoNES_Mirroring( byData & 0x01 );
          break;

        case 0xfc00:
          PPUBANK[ wAddr & 7 ] = VROMPAGE( byData & 0x7f );
          InfoNES_SetupChr();
          break;
      }
      Map56_Sync();
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 56 H-Sync Function                                        */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map56_HSync()
{
  /* Counts up; the interrupt comes when it runs over, and stops it */
  if ( Map56_IRQ_Enable && ( Map56_IRQ_Cnt += STEP_PER_SCANLINE ) >= 0xffff )
  {
    Map56_IRQ_Cnt = Map56_IRQ_Latch;
    Map56_IRQ_Enable = 0;
    IRQ_REQ;
  }
}
