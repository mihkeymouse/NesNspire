/*===================================================================*/
/*                                                                   */
/*                Mapper 36 (TXC 01-22000-400)                       */
/*                                                                   */
/*===================================================================*/

/* Strike Wolf and Policeman. The 8K CHR bank is a latch at $4200. The
   32K PRG bank comes out of TXC's protection chip: a value is put into
   it at $4102, taken over ( as it is, inverted, or the old one counted
   up ) by a write to $4100, read back at $4100, and reaches the ROM at
   the next write to $8000-$FFFF. */

BYTE Map36_RR;          /* the chip's register, 2 bits */
BYTE Map36_PP;          /* what $4102 was given */
BYTE Map36_Invert;      /* $4101 */
BYTE Map36_Increment;   /* $4103 */

/*-------------------------------------------------------------------*/
/*  8K of CHR ROM ( also for 38, 59, 81 )                            */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map36_Chr8K( DWORD dwBank )
{
  for ( int nPage = 0; nPage < 8; ++nPage )
    PPUBANK[ nPage ] = VROMPAGE( dwBank * 8 + nPage );
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 36                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map36_Init()
{
  /* The first 32K of PRG and 8K of CHR */
  Map0_Init();

  MapperInit = Map36_Init;
  MapperWrite = Map36_Write;
  MapperApu = Map36_Apu;
  MapperReadApu = Map36_ReadApu;

  Map36_RR = Map36_PP = Map36_Invert = Map36_Increment = 0;
  Map36_Write( 0x8000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 36 Write to APU Function                                  */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map36_Apu( WORD wAddr, BYTE byData )
{
  if ( ( wAddr & 0xe200 ) == 0x4200 )
    Map36_Chr8K( byData & 0x0f );

  if ( ( wAddr & 0xe100 ) == 0x4100 )
  {
    switch ( wAddr & 3 )
    {
      case 0:
        if ( Map36_Increment )
          ++Map36_RR;
        else
          Map36_RR = Map36_Invert ? ~Map36_PP : Map36_PP;
        Map36_RR &= 3;
        break;

      case 1: Map36_Invert = byData & 0x10;      break;
      case 2: Map36_PP = ( byData >> 4 ) & 3;    break;
      case 3: Map36_Increment = byData & 0x10;   break;
    }
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 36 Read from APU Function                                 */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL BYTE Map36_ReadApu( WORD wAddr )
{
  BYTE byData = wAddr >> 8;

  /* The register in bits 4-5, nothing drives the others */
  if ( ( wAddr & 0xe100 ) == 0x4100 )
    byData = ( byData & 0xcf ) | ( Map36_RR << 4 );
  return byData;
}

/*-------------------------------------------------------------------*/
/*  Mapper 36 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map36_Write( WORD wAddr, BYTE byData )
{
  Map28_Prg16K( 0, Map36_RR * 2 );
  Map28_Prg16K( 1, Map36_RR * 2 + 1 );
}
