/*===================================================================*/
/*                                                                   */
/*          Mapper 132 (TXC 01-22003-400 and its like)               */
/*                                                                   */
/*===================================================================*/

/* TXC's games ( Qi Wang, Creatom ). A small chip at $4100-$4103 that
   keeps, counts up and inverts a three bit number, which the game reads
   back to see that it is on its own cartridge; any write to $8000-$FFFF
   then makes that number the banks: bit 2 the 32K of PRG, bits 1-0 the
   8K of VROM. */

BYTE Map132_Input;    /* $4102: bits 0-2 the number, bit 3 only read back */
BYTE Map132_Reg;      /* the number that becomes the banks */
BYTE Map132_Invert;   /* $4101 bit 0 */
BYTE Map132_Count;    /* $4103 bit 0 */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 132                                            */
/*-------------------------------------------------------------------*/
void Map132_Init()
{
  /* Everything as mapper 0 has it, but: */
  Map0_Init();
  MapperInit = Map132_Init;
  MapperWrite = Map132_Write;
  MapperApu = Map132_Apu;
  MapperReadApu = Map132_ReadApu;

  Map132_Input = Map132_Reg = Map132_Invert = Map132_Count = 0;
}

/*-------------------------------------------------------------------*/
/*  Mapper 132 Write to APU Function                                 */
/*-------------------------------------------------------------------*/
void Map132_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xe100 ) != 0x4100 )
    return;

  switch ( wAddr & 0x03 )
  {
    case 0:
      if ( Map132_Count )
        Map132_Reg = ( Map132_Reg + 1 ) & 0x07;
      else
        Map132_Reg = ( Map132_Input ^ ( Map132_Invert ? 0x07 : 0x00 ) ) & 0x07;
      break;
    case 1:
      Map132_Invert = byData & 0x01;
      break;
    case 2:
      Map132_Input = byData & 0x0f;
      break;
    case 3:
      Map132_Count = byData & 0x01;
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 132 Read from APU Function                                */
/*-------------------------------------------------------------------*/
BYTE Map132_ReadApu( WORD wAddr )
{
  if ( ( wAddr & 0xe100 ) != 0x4100 )
    return Map0_ReadApu( wAddr );

  /* Bits 0-2 the number, bit 3 that of $4102 ( inverted in the invert
     mode ), bits 4-7 not driven: what was last on the bus, the $41 */
  return 0x40 | ( ( Map132_Input ^ ( Map132_Invert << 3 ) ) & 0x08 ) | Map132_Reg;
}

/*-------------------------------------------------------------------*/
/*  Mapper 132 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map132_Write( WORD wAddr, BYTE byData )
{
  Map120_Prg32K( Map132_Reg >> 2 );
  Map120_Chr8K( Map132_Reg & 0x03 );
}
