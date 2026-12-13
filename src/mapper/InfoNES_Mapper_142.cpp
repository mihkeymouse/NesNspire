/*===================================================================*/
/*                                                                   */
/*       Mapper 142 (Kaiser KS7032, the KS202 chip: SMB2J)           */
/*                                                                   */
/*===================================================================*/

/* Kaiser's cartridges of Famicom Disk System games ( Super Mario Bros. 2
   of Japan ). Four 8K PRG banks, at $6000 ( ROM where the disk system
   had RAM ), $8000, $A000 and $C000, picked by number at $E000 and set
   at $F000; the last 8K is fixed. A 16 bit counter of CPU cycles for the
   interrupt, as Konami's VRC3 has it: $8000-$B000 its start value four
   bits at a time, $C000 on and off, $D000 takes the interrupt back.
   8K of CHR RAM.
   Approximate: the counter is stepped once a scanline by a scanline's
   cycles, and always counts 16 bits ( what the mode bit of $C000 does
   on this chip is not known ). */

BYTE  Map142_Cmd;
BYTE  Map142_IRQ_Enable;
WORD  Map142_IRQ_Latch;
DWORD Map142_IRQ_Cnt;

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 142                                            */
/*-------------------------------------------------------------------*/
void Map142_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map142_Init;
  MapperWrite = Map142_Write;
  MapperHSync = Map142_HSync;

  for ( int nSlot = 0; nSlot < 5; ++nSlot )
    Map120_Prg8K( nSlot, 0 );
  ROMBANK3 = ROMLASTPAGE( 0 );

  Map142_Cmd = 0;
  Map142_IRQ_Enable = 0;
  Map142_IRQ_Latch = 0;
  Map142_IRQ_Cnt = 0;
}

/*-------------------------------------------------------------------*/
/*  Mapper 142 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map142_Write( WORD wAddr, BYTE byData )
{
  const int nShift = ( ( wAddr >> 12 ) & 0x03 ) * 4;

  switch ( wAddr & 0xf000 )
  {
    case 0x8000:
    case 0x9000:
    case 0xa000:
    case 0xb000:
      Map142_IRQ_Latch = ( Map142_IRQ_Latch & ~( 0x0f << nShift ) ) | ( ( byData & 0x0f ) << nShift );
      break;

    case 0xc000:
    case 0xd000:
      if ( !( wAddr & 0x1000 ) )
      {
        Map142_IRQ_Enable = byData & 0x0f;
        if ( Map142_IRQ_Enable )
          Map142_IRQ_Cnt = Map142_IRQ_Latch;
      }
      /* Both take the interrupt back */
      IRQ_State = IRQ_Wiring;
      break;

    case 0xe000:
      Map142_Cmd = byData & 0x07;
      break;

    case 0xf000:
      /* 1-3: $8000, $A000, $C000; 4: $6000 */
      if ( Map142_Cmd >= 1 && Map142_Cmd <= 4 )
        Map120_Prg8K( ( Map142_Cmd == 4 ) ? 4 : Map142_Cmd - 1, byData & 0x0f );
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 142 H-Sync Function                                       */
/*-------------------------------------------------------------------*/
void Map142_HSync()
{
  if ( Map142_IRQ_Enable )
  {
    Map142_IRQ_Cnt += STEP_PER_SCANLINE;
    if ( Map142_IRQ_Cnt > 0xffff )
    {
      Map142_IRQ_Cnt = Map142_IRQ_Latch;
      IRQ_REQ;
    }
  }
}
