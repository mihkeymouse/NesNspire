/*===================================================================*/
/*                                                                   */
/*            Mapper 39 (Subor Study & Game 32-in-1)                 */
/*                                                                   */
/*===================================================================*/

/* What mapper 241 is: 32K PRG banks, a write anywhere at $8000-$FFFF is
   the bank number, 8K of RAM at $6000. Map241 here takes the write at
   $8000 only, so it is handed every one as that. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 39                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map39_Init()
{
  Map241_Init();

  MapperInit = Map39_Init;
  MapperWrite = Map39_Write;
}

/*-------------------------------------------------------------------*/
/*  Mapper 39 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map39_Write( WORD wAddr, BYTE byData )
{
  Map241_Write( 0x8000, byData );
}
