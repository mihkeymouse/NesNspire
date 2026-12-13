/*===================================================================*/
/*                                                                   */
/*               Mapper 38 (Bit Corp. UNL-PCI556)                    */
/*                                                                   */
/*===================================================================*/

/* Crime Busters: GNROM with the register at $7000-$7FFF. Bits 0-1 are
   the 32K PRG bank, bits 2-3 the 8K CHR bank. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 38                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map38_Init()
{
  Map0_Init();

  MapperInit = Map38_Init;
  MapperSram = Map38_Sram;

  Map38_Sram( 0x7000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 38 Write to SRAM Function                                 */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map38_Sram( WORD wAddr, BYTE byData )
{
  if ( wAddr & 0x1000 )
  {
    Map28_Prg16K( 0, ( byData & 3 ) * 2 );
    Map28_Prg16K( 1, ( byData & 3 ) * 2 + 1 );
    Map36_Chr8K( ( byData >> 2 ) & 3 );
  }
}
