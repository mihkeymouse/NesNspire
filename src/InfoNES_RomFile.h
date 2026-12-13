/*===================================================================*/
/*                                                                   */
/*  InfoNES_RomFile.h : taking a .nes file in, for the frontends'    */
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
 *  Takes a .nes file's contents ( all of the file, in memory ) into
 *  NesHeader, SRAM ( cleared; the trainer, if there is one, at 0x1000 ),
 *  ROM and VROM, which are copies: the image is the caller's to free.
 *
 *  Return values
 *     0    : Normally
 *     else : A message that says what is wrong with the file. NesHeader is
 *            then cleared and ROM and VROM are NULL: nothing of a file that
 *            is short, empty or not a cartridge this emulator can run is
 *            left for the core to trip over.
 */
__attribute__(( unused )) static const char *InfoNES_ReadRomImage( const BYTE *pbyImage, size_t nSize )
{
  const char *pszError = NULL;
  size_t nRom, nVRom, nAt = sizeof NesHeader;

  free( ROM );  ROM = NULL;
  free( VROM ); VROM = NULL;
  memset( SRAM, 0, SRAM_SIZE );
  memset( &NesHeader, 0, sizeof NesHeader );

  if ( pbyImage == NULL || nSize < sizeof NesHeader || memcmp( pbyImage, "NES\x1a", 4 ) != 0 )
    pszError = "Not a .nes file";
  else
  {
    memcpy( &NesHeader, pbyImage, sizeof NesHeader );
    if ( ( NesHeader.byInfo2 & 0x0c ) == 0x08 && NesHeader.byReserve[ 1 ] )
      pszError = "ROM too big (NES 2.0, 4MB or more)";
    else
    if ( NesHeader.byRomSize == 0 )
      pszError = "ROM has no program";
  }

  nRom  = (size_t)NesHeader.byRomSize * 0x4000;
  nVRom = (size_t)NesHeader.byVRomSize * 0x2000;

  /* The file has to hold all the header promises */
  if ( !pszError &&
       nSize < sizeof NesHeader + ( ( NesHeader.byInfo1 & 4 ) ? 512 : 0 ) + nRom + nVRom )
    pszError = "ROM file is cut short";

  /* Trainer */
  if ( !pszError && ( NesHeader.byInfo1 & 4 ) )
  {
    memcpy( &SRAM[ 0x1000 ], pbyImage + nAt, 512 );
    nAt += 512;
  }

  /* PRG ROM */
  if ( !pszError )
  {
    ROM = (BYTE *)malloc( nRom );
    if ( !ROM )
      pszError = "Not enough memory for the ROM";
    else
      memcpy( ROM, pbyImage + nAt, nRom );
    nAt += nRom;
  }

  /* CHR ROM */
  if ( !pszError && nVRom )
  {
    VROM = (BYTE *)malloc( nVRom );
    if ( !VROM )
      pszError = "Not enough memory for the ROM";
    else
      memcpy( VROM, pbyImage + nAt, nVRom );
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

/*
 *  The same from an open file ( read whole, then InfoNES_ReadRomImage() ).
 */
__attribute__(( unused )) static const char *InfoNES_ReadRomFile( FILE *fp )
{
  const char *pszError;
  BYTE *pbyImage = NULL;
  long lSize = -1;

  if ( fseek( fp, 0, SEEK_END ) == 0 )
    lSize = ftell( fp );
  if ( lSize < 0 || fseek( fp, 0, SEEK_SET ) != 0 )
    return InfoNES_ReadRomImage( NULL, 0 );
  if ( lSize > 0 )
  {
    pbyImage = (BYTE *)malloc( (size_t)lSize );
    if ( !pbyImage )
    {
      InfoNES_ReadRomImage( NULL, 0 );
      return "Not enough memory for the ROM";
    }
    lSize = (long)fread( pbyImage, 1, (size_t)lSize, fp );
  }
  pszError = InfoNES_ReadRomImage( pbyImage, (size_t)lSize );
  free( pbyImage );
  return pszError;
}

#endif /* !InfoNES_ROMFILE_H_INCLUDED */
