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

/*-------------------------------------------------------------------*/
/*  An 8-bit frame buffer with a palette of 256 colours              */
/*-------------------------------------------------------------------*/

/* A screen that looks its pixels up in a palette of its own ( an older
   TI-Nspire CX's LCD controller can ) takes a scanline as it is: a byte a
   pixel, half of what a 16-bit screen is written, and no table between.

   The screen's palette holds PalTable NES_BANKS times over ( "banks" of
   NES_BANK_SIZE colours, the first at NES_BANK_FIRST ), and a line is
   stored with its bank's first index added to every pixel. A bank is
   written only while no frame that may still be seen has pixels of it:
   when the game changes its palette ( between frames or in the middle of
   one ), the lines from there on use another bank, one that already holds
   these colours if there is one. So a frame keeps its colours for as long
   as it is shown, and a palette changed half way down the picture is as
   on a 16-bit screen. Index 0 is black ( the border, a cleared buffer );
   the indexes from NES_GRAY_FIRST on are 16 greys for what the frontend
   writes over the picture.

   The frontend says which of its buffers a frame is drawn into
   ( NesVideo8_Begin: what that buffer held is no longer shown ) and
   writes the screen's palette when told ( NesVideo8_Colors, its own ).
   NesVideo8_Update clears PalDirty without bringing NesPair up to date,
   as NesVideo_Update does without telling the banks: a frontend that goes
   from one kind of screen to the other sets PalDirty to all ones ( and
   calls NesVideo8_Reset when the screen's palette may have been lost ). */
#define NES_BANK_SIZE   36                      /* PIX_BLACK + 1 are in use */
#define NES_BANK_FIRST  4
#define NES_BANKS       6
#define NES_GRAY_FIRST  240
#define NES_BUFFERS     3                       /* buffers a frontend may show frames from */

/* the bank of the lines from here on: its first index in each of the word's four bytes */
extern uint32_t NesBankAdd;
extern BYTE NesBankPending;
/* how often a bank had to be taken from a frame that may still be shown ( more palettes at once than banks ) */
extern uint32_t NesBankStolen;

/* the frontend's: nCount colours ( 5:6:5 ) of the screen's palette from index nFirst on */
void NesVideo8_Colors( int nFirst, const WORD *pwColors, int nCount );

/* the screen's palette holds nothing of ours any more ( its mode was left and entered again ) */
void NesVideo8_Reset();
/* a frame begins, drawn into buffer nBuffer ( 0 .. NES_BUFFERS - 1 ) */
void NesVideo8_Begin( int nBuffer );
/* the bank brought up to PalTable: before a line when PalDirty or NesBankPending is set */
void NesVideo8_Update();
static inline void NesVideo8_Sync() { if ( __builtin_expect( ( PalDirty | NesBankPending ) != 0, 0 ) ) NesVideo8_Update(); }

/* where a centred picture starts on a 320 pixel line: a multiple of 4 ( 292 pixels lie 2 to the left of centre ) */
static inline int NesVideo8_Left( int nWidth ) { return nWidth == NES_WIDTH_256 ? 32 : nWidth == NES_WIDTH_292 ? 12 : 0; }

/* pbyLine: the 256 pixels at any address, with 3 readable bytes ( of any value ) before and after them.
   pdwDst: the line's first byte in the frame buffer, a multiple of 4. */
void NesVideo8_Line( int nWidth, const BYTE *pbyLine, uint32_t *pdwDst );

#endif /* !NES_VIDEO_H_INCLUDED */
