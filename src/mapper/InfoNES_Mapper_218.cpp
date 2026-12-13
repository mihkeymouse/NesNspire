/*===================================================================*/
/*                                                                   */
/*                   Mapper 218 (Magic Floor)                        */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* A cartridge with a program ROM and nothing else: the console's 2K of
   name table RAM is the pattern memory as well. Which of its two pages
   an address gets is one PPU address line, wired on the board and told
   by the header: A10 ( "vertical mirroring" ), A11 ( "horizontal" ), or
   with the four-screen bit A12 or A13.
   The game draws its tiles by writing name table bytes, which the core
   does not take for a change of pattern data: the two pages are marked
   as written to before every frame. */

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 218                                            */
/*-------------------------------------------------------------------*/
void Map218_Init()
{
  const int nLine = ROM_FourScr ? ( ROM_Mirroring ? 13 : 12 ) : ( ROM_Mirroring ? 10 : 11 );

  Map0_Init();
  MapperInit = Map218_Init;
  MapperVSync = Map218_VSync;

  /* $0000-$2FFF, 1K at a time */
  for ( int nPage = 0; nPage < 12; ++nPage )
    PPUBANK[ nPage ] = VRAMPAGE( ( ( nPage << 10 ) >> nLine ) & 1 );
  InfoNES_SetupChr();
}

/*-------------------------------------------------------------------*/
/*  Mapper 218 V-Sync Function                                       */
/*-------------------------------------------------------------------*/
void Map218_VSync()
{
  for ( int nPage = 0; nPage < 2; ++nPage )
  {
    struct ChrRamPage_tag *pPage = &ChrRamPage[ CHR_RAM_PLACE( VRAMPAGE( nPage ) ) ];
    pPage->dwDirty[ 0 ] = pPage->dwDirty[ 1 ] = 0xffffffff;
  }
  ChrBufUpdate = 0xff;
}

#pragma GCC pop_options
