/*===================================================================*/
/*                                                                   */
/*                  Mapper 177 (Hengge Dianzi)                       */
/*                                                                   */
/*===================================================================*/

/* One register at $8000-$FFFF, no bus conflicts, 8K of pattern RAM:

     bits 0-4 : the 32K program bank
     bit 5    : name tables, 0 = side by side ( vertical mirroring ),
                1 = one above the other ( horizontal mirroring )
     bits 6-7 : the 8K bank of work RAM at $6000 ( see Map176_Ram_Page() )

   Not here: submapper 1 ( an educational computer whose bit 5 switches
   16K of pattern RAM by the name table address ) and the speech chip
   some cartridges have at $5000. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 177                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map177_Init()
{
  /* A cartridge without a mapper ( the first 32K ), then the register */
  Map0_Init();
  MapperInit = Map177_Init;
  MapperWrite = Map177_Write;
  Map176_Ram_Init();
}

/*-------------------------------------------------------------------*/
/*  Mapper 177 Write Function                                        */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map177_Write( WORD wAddr, BYTE byData )
{
  const DWORD dwPage = (DWORD)( byData & 0x1f ) << 2;

  ROMBANK0 = ROMPAGE( dwPage );
  ROMBANK1 = ROMPAGE( dwPage + 1 );
  ROMBANK2 = ROMPAGE( dwPage + 2 );
  ROMBANK3 = ROMPAGE( dwPage + 3 );

  InfoNES_Mirroring( ( byData & 0x20 ) ? 0 : 1 );
  SRAMBANK = Map176_Ram_Page( byData >> 6 );
}
