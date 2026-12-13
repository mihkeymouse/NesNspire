/*===================================================================*/
/*                                                                   */
/*  InfoNES_RomFile.h : taking a .nes or .fds file in, for the       */
/*                      frontends' InfoNES_ReadRom()                 */
/*                                                                   */
/*===================================================================*/

#ifndef InfoNES_ROMFILE_H_INCLUDED
#define InfoNES_ROMFILE_H_INCLUDED

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "InfoNES.h"
#include "NES_Disk.h"

/*
 *  Takes a .fds file's contents in: a Disk System disk, with or without
 *  the 16 bytes "FDS\x1a" + number of sides before its sides of 65500
 *  bytes. NesHeader and ROM become what NES_Disk.h describes; the BIOS'
 *  8K are left empty for the mapper to fill.
 */
__attribute__(( unused )) static const char *InfoNES_ReadDiskImage( const BYTE *pbyImage, size_t nSize )
{
  size_t nSides = 0, nHave, nRom;

  if ( memcmp( pbyImage, "FDS\x1a", 4 ) == 0 )
  {
    if ( nSize < 16 )
      return "Disk image is cut short";
    nSides = pbyImage[ 4 ];
    pbyImage += 16;
    nSize -= 16;
  }
  nHave = nSize / DISK_SIDE_BYTES;
  if ( nSides == 0 )
    nSides = nHave;
  if ( nHave == 0 || nSides > nHave )
    return "Disk image is cut short";
  if ( nSides > DISK_MAX_SIDES )
    return "Disk image has too many sides";
  if ( memcmp( pbyImage, "\x01*NINTENDO-HVC*", 15 ) != 0 )
    return "Not a Disk System disk";

  nRom = ( 2 * nSides * DISK_SIDE_BYTES + 0x3fff ) / 0x4000 + 1;
  ROM = (BYTE *)calloc( nRom, 0x4000 );
  if ( !ROM )
    return "Not enough memory for the disk";
  memcpy( ROM, pbyImage, nSides * DISK_SIDE_BYTES );
  memcpy( ROM + nSides * DISK_SIDE_BYTES, pbyImage, nSides * DISK_SIDE_BYTES );

  memcpy( NesHeader.byID, "FDS\x1a", 4 );
  NesHeader.byRomSize = (BYTE)nRom;
  NesHeader.byInfo1 = 0x40;     /* mapper 20 */
  NesHeader.byInfo2 = 0x10;
  NesHeader.byReserve[ 0 ] = (BYTE)nSides;
  return NULL;
}

/*
 *  Takes a .nes file's contents ( all of the file, in memory ) into
 *  NesHeader, SRAM ( cleared; the trainer, if there is one, at 0x1000 ),
 *  ROM and VROM, which are copies: the image is the caller's to free.
 *
 *  A Disk System disk ( .fds ) is taken in by InfoNES_ReadDiskImage()
 *  above, with the same return values.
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

  /* A disk: by its first bytes, with the .fds header or without */
  if ( pbyImage != NULL &&
       ( ( nSize >= 4 && memcmp( pbyImage, "FDS\x1a", 4 ) == 0 ) ||
         ( nSize >= 15 && memcmp( pbyImage, "\x01*NINTENDO-HVC*", 15 ) == 0 ) ) )
    return InfoNES_ReadDiskImage( pbyImage, nSize );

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
