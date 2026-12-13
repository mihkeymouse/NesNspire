/*===================================================================*/
/*                                                                   */
/*     Mapper 106 (Super Mario Bros. 3 on a board of plain chips)    */
/*                                                                   */
/*===================================================================*/

/* An unlicensed Super Mario Bros. 3. Sixteen registers at $8000-$800F
   ( A0-A3 of any address from $8000 ): 0-7 the 1K CHR banks ( the first
   four make two 2K pairs: bit 0 comes from the register's number ), 8-11
   the 8K PRG banks ( the first and the last of them in the second half
   of the ROM only ), 12 the mirroring, 13-15 a 16-bit counter of CPU
   cycles that stops at $FFFF and holds the interrupt line there. 8K of
   RAM at $6000.

   The counter is stepped a scanline's cycles at a time. */

BYTE  Map106_IRQ_Enable;
DWORD Map106_IRQ_Cnt;

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 106                                            */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map106_Init()
{
  Map0_Init();

  MapperInit = Map106_Init;
  MapperWrite = Map106_Write;
  MapperHSync = Map106_HSync;

  /* The register chips wake up with every bit set */
  for ( int nReg = 0; nReg < 12; ++nReg )
    Map106_Write( 0x8000 + nReg, 0xff );

  Map106_IRQ_Enable = 0;
  Map106_IRQ_Cnt = 0;
}

/*-------------------------------------------------------------------*/
/*  Mapper 106 Write Function                                        */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map106_Write( WORD wAddr, BYTE byData )
{
  int nReg = wAddr & 0x0f;

  switch ( nReg )
  {
    case 0: case 1: case 2: case 3:
      byData = ( byData & 0xfe ) | ( nReg & 1 );
      /* no break */
    case 4: case 5: case 6: case 7:
      PPUBANK[ nReg ] = VROMPAGE( byData & 0x7f );
      InfoNES_SetupChr();
      break;

    case 8: case 11:
      byData |= 0x10;
      /* no break */
    case 9: case 10:
      ROMBANK[ nReg - 8 ] = ROMPAGE( byData & 0x1f );
      break;

    case 12:
      InfoNES_Mirroring( ( byData & 0x01 ) ? 0 : 1 );
      break;

    case 13:
      Map106_IRQ_Cnt = 0;
      Map106_IRQ_Enable = 0;
      break;

    case 14:
      Map106_IRQ_Cnt = ( Map106_IRQ_Cnt & 0xff00 ) | byData;
      break;

    case 15:
      Map106_IRQ_Cnt = ( Map106_IRQ_Cnt & 0x00ff ) | ( byData << 8 );
      Map106_IRQ_Enable = 1;
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 106 H-Sync Function                                       */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map106_HSync()
{
  if ( Map106_IRQ_Cnt != 0xffff && ( Map106_IRQ_Cnt += STEP_PER_SCANLINE ) > 0xffff )
    Map106_IRQ_Cnt = 0xffff;

  if ( Map106_IRQ_Cnt == 0xffff && Map106_IRQ_Enable )
    IRQ_REQ;
}
