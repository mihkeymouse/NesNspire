/*===================================================================*/
/*                                                                   */
/*  NES_State.h : the machine's state to a file and back             */
/*                                                                   */
/*===================================================================*/

/* A state file holds the time it was made, a small picture and the whole
   machine: the CPU, the PPU, the memories, and every variable of the
   cassette's mapper ( all of InfoNES_Mapper.cpp's, found between two
   marks: see the Makefile ). Runs of equal bytes are packed, so a file
   is some tens of kilobytes. A file loads only into the cassette it was
   made from, and only whole: one that is cut short or damaged is found
   out before anything of the running game is touched.                */

#ifndef NES_STATE_H_INCLUDED
#define NES_STATE_H_INCLUDED

#include <stdint.h>

#define NES_STATE_THUMB_W 96
#define NES_STATE_THUMB_H 64

/* pwThumb: NES_STATE_THUMB_W x NES_STATE_THUMB_H 16-bit pixels, or NULL
   ( a black one is kept ). 0: written. */
int NesState_Save( const char *pszPath, const uint16_t *pwThumb, uint32_t dwTime );

/* 0: loaded. -1: no such file, not a state of this cassette, or damaged;
   the game is as it was. */
int NesState_Load( const char *pszPath );

/* The time and picture of a state file ( either may be NULL ). 0: it is
   one, whole, of this version; of which cassette is not looked at. */
int NesState_Info( const char *pszPath, uint32_t *pdwTime, uint16_t *pwThumb );

#endif /* !NES_STATE_H_INCLUDED */
