/*===================================================================*/
/*                                                                   */
/*  NES_Disk.h : a Disk System game's disk ( a .fds file )           */
/*                                                                   */
/*===================================================================*/

#ifndef NES_DISK_H_INCLUDED
#define NES_DISK_H_INCLUDED

#include <string.h>
#include "InfoNES.h"

#define DISK_SIDE_BYTES   65500   /* one side in a .fds file: its blocks one after the other, no gaps, no CRCs */
#define DISK_MAX_SIDES    8

/*
 *  A disk game is in the machine as mapper 20 with a header of its own
 *  ( "FDS\x1a" where a cartridge has "NES\x1a", the number of sides in
 *  byReserve[ 0 ]: InfoNES_RomFile.h makes it ). Its ROM block holds, one
 *  after the other:
 *    the sides as the file has them, never written to ( what a state file
 *    and the save file of the disk are the difference to )
 *    the sides as they are now: what the drive reads and writes
 *    ( unused up to ) the last 8K: the BIOS, at $E000
 */
/* What a file's first bytes say: 0: no disk; a .fds file with its header:
   the number of sides the header gives; one without: -1 ( as many sides
   as the file is long ) */
static inline int NesDisk_PeekSides( const BYTE *pbyFirst, size_t nBytes )
{
  if ( nBytes >= 16 && memcmp( pbyFirst, "FDS\x1a", 4 ) == 0 )
    return pbyFirst[ 4 ] ? pbyFirst[ 4 ] : -1;
  if ( nBytes >= 15 && memcmp( pbyFirst, "\x01*NINTENDO-HVC*", 15 ) == 0 )
    return -1;
  return 0;
}

static inline int NesDisk_Sides()
{
  return memcmp( NesHeader.byID, "FDS\x1a", 4 ) == 0 ? NesHeader.byReserve[ 0 ] : 0;
}

static inline BYTE *NesDisk_Original( int nSide )
{
  return ROM + (size_t)nSide * DISK_SIDE_BYTES;
}

static inline BYTE *NesDisk_Data( int nSide )
{
  return ROM + (size_t)( NesDisk_Sides() + nSide ) * DISK_SIDE_BYTES;
}

static inline BYTE *NesDisk_Bios()
{
  return ROM + (size_t)NesHeader.byRomSize * 0x4000 - 0x2000;
}

/* The drive ( src/mapper/InfoNES_Mapper_020.cpp ) */

/* The side in the drive ( 0: the first ), -1: no disk */
int NesDisk_Side();

/* Puts a side in ( -1: takes the disk out ). A side put in while another
   is in is first taken out for a second of the game's time, as a hand
   would: a game that waits for the disk to leave sees it leave. */
void NesDisk_Insert( int nSide );

/* A game that asks the BIOS for a side that is not in the drive gets that
   side put in, if only one of the disk's sides is what it asks for ( on
   after every reset ) */
void NesDisk_AutoSide( int bOn );

/* The disk routine's error number that kept the game from starting, 0 if
   it started */
int NesDisk_BootError();

/* Calls a game made to addresses of the BIOS that are no routine of this
   emulator's ( they return at once ): how many, and where the last was */
unsigned NesDisk_UnknownCalls( unsigned *pwLastAt );

/* Whether the game wrote to the disk since it was loaded or since
   NesDisk_SetChanged( 0 ) */
int NesDisk_Changed();
void NesDisk_SetChanged( int bChanged );

/* The disk's changes in a file of their own ( src/NES_State.cpp ): the
   difference between the disk as it is and the .fds file, to a file
   ( removed if there is none ) and back. 0: done, -1: not ( on loading:
   no file, or not this disk's ) */
int NesDisk_SaveChanges( const char *pszPath );
int NesDisk_LoadChanges( const char *pszPath );

#endif /* !NES_DISK_H_INCLUDED */
