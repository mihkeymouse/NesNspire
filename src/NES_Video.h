/*===================================================================*/
/*                                                                   */
/*  NES_Video.h : drawn scanlines into a 16-bit frame buffer         */
/*                                                                   */
/*===================================================================*/

/* What a frontend with a 5:6:5 ( or any 16-bit ) frame buffer does with the
   lines InfoNES_LineOut gets: two pixels at a time through NesPair, a
   table of every pair of PalTable's colours as the 32-bit word to store.
   The frame buffer is only written, a whole word at a time.

   Three widths: the 256 pixels as they are, 292 ( the picture's shape on
   a television: every 7 pixels as 8 ) and 320 ( every 4 as 5 ).

   Two layouts of the buffer:
   - landscape, lines of 320 pixels: NesVideo_Line* store a scanline's
     words from pdwDst on ( 128, 146 or 160 of them ).
   - portrait, 320 lines of 240 pixels, screen pixel ( x, y ) at pixel
     239 - y of line x ( the TI-Nspire CX II's ): NesVideo_Turn* take two
     scanlines, y ( even ) and y + 1, and store one word of each screen
     column, the first at pdwDst, the next 120 words on.               */

#ifndef NES_VIDEO_H_INCLUDED
#define NES_VIDEO_H_INCLUDED

#include <stdint.h>
#include "InfoNES.h"

/* [ a | b << 8 ] : PalTable[ a ] | PalTable[ b ] << 16, for a, b up to PIX_BLACK */
#define NES_PAIRS ( ( PIX_BLACK << 8 ) + PIX_BLACK + 1 )
extern uint32_t NesPair[ NES_PAIRS ];

/* NesPair brought up to PalTable: before the lines of a frame, and before
   a line when PalDirty is set */
void NesVideo_Update();
static inline void NesVideo_Sync() { if ( __builtin_expect( PalDirty != 0, 0 ) ) NesVideo_Update(); }

/* The widths: pixels across, and where a centred picture starts on a 320 pixel line */
enum { NES_WIDTH_256, NES_WIDTH_292, NES_WIDTH_320, NES_WIDTHS };
static inline int NesVideo_Width( int nWidth ) { return nWidth == NES_WIDTH_256 ? 256 : nWidth == NES_WIDTH_292 ? 292 : 320; }
static inline int NesVideo_Left( int nWidth )  { return ( 320 - NesVideo_Width( nWidth ) ) / 2; }

/* pbyLine: the 256 pixels, at an even address. pdwDst: a multiple of 4. */
void NesVideo_Line256( const BYTE *pbyLine, uint32_t *pdwDst );
void NesVideo_Line292( const BYTE *pbyLine, uint32_t *pdwDst );
void NesVideo_Line320( const BYTE *pbyLine, uint32_t *pdwDst );
void NesVideo_Line( int nWidth, const BYTE *pbyLine, uint32_t *pdwDst );

/* pbyUpper, pbyLower: scanlines y and y + 1. pdwDst: the word of the
   picture's first column that holds them ( pixels 238 - y and 239 - y of
   its line ). */
#define NES_TURN_STEP 120
void NesVideo_Turn256( const BYTE *pbyUpper, const BYTE *pbyLower, uint32_t *pdwDst );
void NesVideo_Turn292( const BYTE *pbyUpper, const BYTE *pbyLower, uint32_t *pdwDst );
void NesVideo_Turn320( const BYTE *pbyUpper, const BYTE *pbyLower, uint32_t *pdwDst );
void NesVideo_Turn( int nWidth, const BYTE *pbyUpper, const BYTE *pbyLower, uint32_t *pdwDst );

#endif /* !NES_VIDEO_H_INCLUDED */
