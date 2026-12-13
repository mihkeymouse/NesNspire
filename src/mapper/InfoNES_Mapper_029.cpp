/*===================================================================*/
/*                                                                   */
/*             Mapper 29 (Sealie Computing RET-CUFROM)               */
/*                                                                   */
/*===================================================================*/

/* A homebrew board ( Glider ): UNROM with 32K of pattern RAM in 8K
   banks. One register at $8000-$FFFF: bits 2-4 are the 16K bank at
   $8000, bits 0-1 the pattern RAM bank; the last 16K stays at $C000.
   8K of RAM at $6000. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 29                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map29_Init()
{
  Map0_Init();

  MapperInit = Map29_Init;
  MapperWrite = Map29_Write;

  ROMBANK2 = ROMLASTPAGE( 1 );
  ROMBANK3 = ROMLASTPAGE( 0 );
  Map29_Write( 0x8000, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 29 Write Function                                         */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map29_Write( WORD wAddr, BYTE byData )
{
  Map28_Prg16K( 0, ( byData >> 2 ) & 0x07 );
  Map28_Cram8K( byData );
}
