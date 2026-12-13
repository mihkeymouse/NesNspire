/*===================================================================*/
/*                                                                   */
/*            Mapper 157 (Bandai Datach Joint ROM System)            */
/*                                                                   */
/*===================================================================*/

/* Mapper 16's LZ93D50 in the Datach, the adapter with the barcode reader
   that the small Datach cartridges plug into. The pattern memory is 8K
   of RAM, not switched; the pattern bank registers only clock the EEPROM
   of the one game that has its own ( Battle Rush ). Program bank,
   mirroring and the interrupt counter are Map16's.

   Not emulated: the EEPROMs, as in Map16 ( bit 4 of a read at
   $6000-$7FFF stays 0: every byte of them reads 0 and nothing is kept ),
   and the barcode reader ( bit 3 stays 0: no card is ever passed
   through ). */

/* ( called where they are, not copied in: see InfoNES_Mapper_153.cpp ) */
void Map16_Init() __attribute__((noinline));
void Map16_Write( WORD wAddr, BYTE byData ) __attribute__((noinline));

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 157                                            */
/*-------------------------------------------------------------------*/
void Map157_Init()
{
  Map16_Init();
  MapperInit = Map157_Init;
  MapperWrite = Map157_Write;
  MapperSram = Map0_Sram;
}

/*-------------------------------------------------------------------*/
/*  Mapper 157 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map157_Write( WORD wAddr, BYTE byData )
{
  /* $x008-$x00D; $x000-$x007 would switch pattern banks in Map16 */
  if ( wAddr & 0x08 )
    Map16_Write( wAddr, byData );
}
