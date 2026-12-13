/*===================================================================*/
/*                                                                   */
/*                Mapper 55 (BTL-MARIO1-MALEE2)                      */
/*                                                                   */
/*===================================================================*/

/* Bootlegs of Super Mario Bros. with cheats built in ( Fly Merio
   Bros., Super Mario Bros. Malee 2 ): NROM with 2K more of PRG ROM at
   $6000-$6FFF and 2K of RAM at $7000-$7FFF, each seen twice. No register.
   The extra ROM follows the 32K in the file.

   The core reads $6000-$7FFF from one 8K bank: the cartridge RAM array
   is that bank, with the extra ROM copied into its lower half. */

/* The byte of the extra ROM that is seen at wAddr */
#define Map55_ROM( wAddr )  ( ROMPAGE( 4 )[ ( wAddr ) & 0x7ff ] )

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 55                                             */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map55_Init()
{
  /* The first 32K of PRG and the 8K of CHR */
  Map0_Init();

  MapperInit = Map55_Init;
  MapperSram = Map55_Sram;

  for ( int nAddr = 0; nAddr < 0x1000; ++nAddr )
    SRAM[ nAddr ] = Map55_ROM( nAddr );
}

/*-------------------------------------------------------------------*/
/*  Mapper 55 Write to SRAM Function                                 */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map55_Sram( WORD wAddr, BYTE byData )
{
  /* The core has written the byte to SRAM[] already */
  wAddr &= 0x1fff;
  if ( wAddr < 0x1000 )
    SRAM[ wAddr ] = Map55_ROM( wAddr );   /* it is ROM */
  else
    SRAM[ wAddr ^ 0x0800 ] = byData;      /* the RAM's other place */
}
