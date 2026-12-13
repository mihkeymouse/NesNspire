/*===================================================================*/
/*                                                                   */
/*                 Mapper 81 (NTDEC N715021)                         */
/*                                                                   */
/*===================================================================*/

/* Super Gun. The register is the address written to at $8000-$FFFF:
   A0-A1 the 8K CHR bank, A2-A3 the 16K PRG bank at $8000. The last 16K
   stays at $C000. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 81                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map81_Init()
{
  Map0_Init();

  MapperInit = Map81_Init;
  MapperWrite = Map81_Write;

  ROMBANK2 = ROMLASTPAGE( 1 );
  ROMBANK3 = ROMLASTPAGE( 0 );
  Map81_Write( 0x8000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 81 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map81_Write( WORD wAddr, BYTE byData )
{
  Map28_Prg16K( 0, ( wAddr >> 2 ) & 3 );
  Map36_Chr8K( wAddr & 3 );
}
