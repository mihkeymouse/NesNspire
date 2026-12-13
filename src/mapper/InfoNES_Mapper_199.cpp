/*===================================================================*/
/*                                                                   */
/*                 Mapper 199 (Waixing FS309)                        */
/*                                                                   */
/*===================================================================*/

/* An MMC3 with 8K of pattern RAM that is not switched ( the games leave
   the MMC3's pattern registers at anything ), program bank numbers of
   eight bits for 1 MB of ROM, and RAM from $5000 to $7FFF. Waixing's
   Chinese Genghis Khan, Square no Tom Sawyer, Destiny of an Emperor II.

   All of that but the RAM at $5000 is what Map4 does with a cartridge
   that has no pattern ROM; the RAM at $5000 is mapper 195's ( it is
   battery RAM on the real board, and not kept here ). */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 199                                            */
/*-------------------------------------------------------------------*/
MAP_SMALL void Map199_Init()
{
  Map4_Init();
  MapperInit = Map199_Init;
  Map195_Ram_Init();
}
