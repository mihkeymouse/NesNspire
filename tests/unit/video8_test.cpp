// unit-sources: src/NES_Video.cpp
// unit-flags: -Isrc
/* src/NES_Video.h, the 8-bit screen of an older CX: a scanline stored a byte a pixel at three widths, and the
   screen's palette kept in banks so that a frame still on the screen keeps its colours when the game changes
   the palette. The screen here is three buffers and a palette of 256 colours, as the calculator's. */
#include "unit.h"
#include <stdlib.h>
#include "InfoNES.h"
#include "NES_Video.h"

WORD PalTable[ 64 ];
DWORD PalDirty;

static WORD screen[ 256 ];        /* the LCD's palette */
static int colors_calls;          /* how often a bank was written */
static int last_first;

void NesVideo8_Colors( int nFirst, const WORD *pwColors, int nCount )
{
  ++colors_calls;
  last_first = nFirst;
  CHECK( nFirst >= NES_BANK_FIRST && nFirst + nCount <= NES_GRAY_FIRST );   /* never black at 0, never the greys */
  CHECK_EQ( nCount, PIX_BLACK + 1 );
  for ( int i = 0; i < nCount; ++i )
    screen[ nFirst + i ] = pwColors[ i ];
}

/* The scanline's pixel shown at x of a picture this wide ( NES_Video.cpp's rule in words: 320 is every 4 pixels
   as 5, the first of them twice; 292 every 7 as 8, the first twice, 18 times over, and the last 4 as they are ) */
static int src_of( int nWidth, int x )
{
  if ( nWidth == NES_WIDTH_256 ) return x;
  if ( nWidth == NES_WIDTH_320 ) return x / 5 * 4 + ( x % 5 ? x % 5 - 1 : 0 );
  return x < 288 ? x / 8 * 7 + ( x % 8 ? x % 8 - 1 : 0 ) : x - 36;
}

static unsigned seed = 12345;
static unsigned rnd() { seed = seed * 1103515245u + 12345u; return seed >> 16; }

/* A palette of its own for every n: 33 colours no other n has */
static void set_palette( int n )
{
  for ( int i = 0; i <= PIX_BLACK; ++i )
    PalTable[ i ] = (WORD)( n * 64 + i + 1 );
  PalDirty = 1;
}

/* Three buffers of 8 lines: the bytes stored and the colours they had when drawn */
#define LINES 8
static BYTE stored[ NES_BUFFERS ][ LINES ][ 256 ];
static WORD wanted[ NES_BUFFERS ][ LINES ][ 256 ];
static int drawn[ NES_BUFFERS ];

static void draw_line( int nBuffer, int nLine )
{
  static uint32_t padded[ ( 8 + 256 + 8 ) / 4 ];
  BYTE *line = (BYTE *)padded + 4;
  uint32_t row[ 256 / 4 ];
  for ( int x = 0; x < 256; ++x )
    line[ x ] = (BYTE)( rnd() % ( PIX_BLACK + 1 ) );
  NesVideo8_Sync();
  NesVideo8_Line( NES_WIDTH_256, line, row );
  memcpy( stored[ nBuffer ][ nLine ], row, 256 );
  for ( int x = 0; x < 256; ++x )
    wanted[ nBuffer ][ nLine ][ x ] = PalTable[ line[ x ] ];
}

/* How many pixels of a buffer's frame the screen's palette shows in another colour than they were drawn in */
static int wrong_in( int nBuffer )
{
  int nWrong = 0;
  if ( !drawn[ nBuffer ] )
    return 0;
  for ( int nLine = 0; nLine < LINES; ++nLine )
    for ( int x = 0; x < 256; ++x )
      nWrong += screen[ stored[ nBuffer ][ nLine ][ x ] ] != wanted[ nBuffer ][ nLine ][ x ];
  return nWrong;
}

int main()
{
  /* ---- A line at each width, at each place its first pixel can have in a word, with bytes around it that
     are not pixels: every byte stored shows the pixel's colour, and nothing is written beside the picture ---- */
  NesVideo8_Reset();
  NesVideo8_Begin( 0 );
  set_palette( 1 );
  NesVideo8_Sync();
  CHECK_EQ( colors_calls, 1 );
  CHECK_EQ( NesBankAdd, (uint32_t)last_first * 0x01010101u );
  CHECK_EQ( PalDirty, 0 );
  for ( int nWidth = 0; nWidth < NES_WIDTHS; ++nWidth )
    for ( int nAt = 0; nAt < 4; ++nAt )
      for ( int nRound = 0; nRound < 20; ++nRound )
      {
        static uint32_t padded[ ( 8 + 256 + 8 ) / 4 + 1 ];
        static uint32_t out[ 4 + 320 / 4 + 4 ];
        BYTE *line = (BYTE *)padded + 8 + nAt;
        const int w = NesVideo_Width( nWidth ), left = NesVideo8_Left( nWidth );
        int nBad = 0;
        for ( size_t i = 0; i < sizeof padded; ++i )
          ( (BYTE *)padded )[ i ] = (BYTE)rnd();          /* any bytes before and after the line */
        for ( int x = 0; x < 256; ++x )
          line[ x ] = (BYTE)( rnd() % ( PIX_BLACK + 1 ) );
        memset( out, 0xC3, sizeof out );
        NesVideo8_Line( nWidth, line, out + 4 + left / 4 );
        const BYTE *got = (const BYTE *)( out + 4 );
        for ( int x = -16; x < 320 + 16; ++x )
          if ( x < left || x >= left + w ? got[ x ] != 0xC3 : screen[ got[ x ] ] != PalTable[ line[ src_of( nWidth, x - left ) ] ] )
            ++nBad;
        CHECK_EQ( nBad, 0 );
      }

  /* ---- The banks ---- */
  /* The same palette frame after frame: its bank is written once. */
  NesVideo8_Reset();
  colors_calls = 0;
  memset( drawn, 0, sizeof drawn );
  set_palette( 2 );
  for ( int nFrame = 0; nFrame < 9; ++nFrame )
  {
    NesVideo8_Begin( nFrame % NES_BUFFERS );
    PalDirty = 1;   /* the game wrote the same colours again */
    for ( int nLine = 0; nLine < LINES; ++nLine )
      draw_line( nFrame % NES_BUFFERS, nLine );
    drawn[ nFrame % NES_BUFFERS ] = 1;
  }
  CHECK_EQ( colors_calls, 1 );
  CHECK_EQ( NesBankStolen, 0 );

  /* A new palette every frame, and twice more in the middle of each: three palettes a frame, nine in the three
     buffers at any time would not fit six banks, two a frame does. First two a frame: no frame on the screen
     ever shows a wrong colour, and no bank is taken from one. */
  NesVideo8_Reset();
  memset( drawn, 0, sizeof drawn );
  {
    int nPalette = 10, nWrong = 0;
    for ( int nFrame = 0; nFrame < 300; ++nFrame )
    {
      const int nBuffer = nFrame % NES_BUFFERS;
      NesVideo8_Begin( nBuffer );
      drawn[ nBuffer ] = 0;
      for ( int nLine = 0; nLine < LINES; ++nLine )
      {
        if ( nLine == 0 || nLine == 5 )
          set_palette( nPalette++ % 900 );
        draw_line( nBuffer, nLine );
        /* the two frames before are still on the screen or about to be */
        nWrong += wrong_in( ( nBuffer + 1 ) % NES_BUFFERS ) + wrong_in( ( nBuffer + 2 ) % NES_BUFFERS );
      }
      drawn[ nBuffer ] = 1;
      nWrong += wrong_in( nBuffer );
    }
    CHECK_EQ( nWrong, 0 );
    CHECK_EQ( NesBankStolen, 0 );
  }

  /* A palette that comes back within a frame ( a status bar's, every frame ) takes no new bank. */
  NesVideo8_Reset();
  colors_calls = 0;
  memset( drawn, 0, sizeof drawn );
  for ( int nFrame = 0; nFrame < 30; ++nFrame )
  {
    NesVideo8_Begin( nFrame % NES_BUFFERS );
    for ( int nLine = 0; nLine < LINES; ++nLine )
    {
      set_palette( nLine < 2 ? 3 : nLine < 6 ? 4 : 3 );
      draw_line( nFrame % NES_BUFFERS, nLine );
    }
    drawn[ nFrame % NES_BUFFERS ] = 1;
  }
  CHECK_EQ( colors_calls, 2 );
  CHECK_EQ( NesBankStolen, 0 );

  /* More palettes in one frame than there are banks: banks are taken ( counted ), the frame being drawn
     never loses the bank its newest lines use, so the lines after the last change are right. */
  NesVideo8_Reset();
  memset( drawn, 0, sizeof drawn );
  {
    const uint32_t dwBefore = NesBankStolen;
    NesVideo8_Begin( 0 );
    for ( int nLine = 0; nLine < LINES; ++nLine )
    {
      set_palette( 100 + nLine );   /* 8 palettes, 6 banks */
      draw_line( 0, nLine );
    }
    drawn[ 0 ] = 1;
    CHECK( NesBankStolen > dwBefore );
    int nWrong = 0;
    for ( int x = 0; x < 256; ++x )
      nWrong += screen[ stored[ 0 ][ LINES - 1 ][ x ] ] != wanted[ 0 ][ LINES - 1 ][ x ];
    CHECK_EQ( nWrong, 0 );
  }

  /* After the screen was another program's ( the menu's 16-bit picture ): everything is written again. */
  NesVideo8_Reset();
  colors_calls = 0;
  memset( screen, 0, sizeof screen );
  NesVideo8_Begin( 1 );
  set_palette( 2 );
  memset( drawn, 0, sizeof drawn );
  for ( int nLine = 0; nLine < LINES; ++nLine )
    draw_line( 1, nLine );
  drawn[ 1 ] = 1;
  CHECK_EQ( colors_calls, 1 );
  CHECK_EQ( wrong_in( 1 ), 0 );

  return unit_done();
}
