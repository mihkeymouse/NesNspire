/*===================================================================*/
/*                                                                   */
/*  InfoNES_RomFile.h : reading a .nes file, for the frontends'      */
/*                      InfoNES_ReadRom()                            */
/*                                                                   */
/*===================================================================*/

#ifndef InfoNES_ROMFILE_H_INCLUDED
#define InfoNES_ROMFILE_H_INCLUDED

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "InfoNES.h"

/*
 *  Reads an open .nes file into NesHeader, SRAM ( cleared; the trainer, if
 *  there is one, at 0x1000 ), ROM and VROM.
 *
 *  Return values
 *     0    : Normally
 *     else : A message that says what is wrong with the file. NesHeader is
 *            then cleared and ROM and VROM are NULL: nothing of a file that
 *            is short, empty or not a cartridge this emulator can run is
 *            left for the core to trip over.
 */
static const char *InfoNES_ReadRomFile( FILE *fp )
{
  const char *pszError = NULL;
  long lSize, lNeed;
  size_t nRom, nVRom;

  free( ROM );  ROM = NULL;
  free( VROM ); VROM = NULL;
  memset( SRAM, 0, SRAM_SIZE );

  if ( fread( &NesHeader, sizeof NesHeader, 1, fp ) != 1 ||
       memcmp( NesHeader.byID, "NES\x1a", 4 ) != 0 )
    pszError = "Not a .nes file";
  else
  if ( ( NesHeader.byInfo2 & 0x0c ) == 0x08 && NesHeader.byReserve[ 1 ] )
    pszError = "ROM too big (NES 2.0, 4MB or more)";
  else
  if ( NesHeader.byRomSize == 0 )
    pszError = "ROM has no program";

  nRom  = (size_t)NesHeader.byRomSize * 0x4000;
  nVRom = (size_t)NesHeader.byVRomSize * 0x2000;

  /* The file has to hold all the header promises */
  if ( !pszError )
  {
    lNeed = (long)sizeof NesHeader + ( ( NesHeader.byInfo1 & 4 ) ? 512 : 0 ) + (long)nRom + (long)nVRom;
    if ( fseek( fp, 0, SEEK_END ) != 0 || ( lSize = ftell( fp ) ) < lNeed ||
         fseek( fp, (long)sizeof NesHeader, SEEK_SET ) != 0 )
      pszError = "ROM file is cut short";
  }

  /* Trainer */
  if ( !pszError && ( NesHeader.byInfo1 & 4 ) && fread( &SRAM[ 0x1000 ], 512, 1, fp ) != 1 )
    pszError = "ROM file is cut short";

  /* PRG ROM */
  if ( !pszError )
  {
    ROM = (BYTE *)malloc( nRom );
    if ( !ROM )
      pszError = "Not enough memory for the ROM";
    else
    if ( fread( ROM, 1, nRom, fp ) != nRom )
      pszError = "ROM file is cut short";
  }

  /* CHR ROM */
  if ( !pszError && nVRom )
  {
    VROM = (BYTE *)malloc( nVRom );
    if ( !VROM )
      pszError = "Not enough memory for the ROM";
    else
    if ( fread( VROM, 1, nVRom, fp ) != nVRom )
      pszError = "ROM file is cut short";
  }

  if ( pszError )
  {
    free( ROM );  ROM = NULL;
    free( VROM ); VROM = NULL;
    memset( &NesHeader, 0, sizeof NesHeader );
    memset( SRAM, 0, SRAM_SIZE );
  }
  return pszError;
}

#endif /* !InfoNES_ROMFILE_H_INCLUDED */
