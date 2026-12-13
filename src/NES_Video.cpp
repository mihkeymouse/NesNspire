/*===================================================================*/
/*                                                                   */
/*  NES_Video.cpp : drawn scanlines into a 16-bit frame buffer       */
/*                                                                   */
/*===================================================================*/

#include <string.h>
#include "NES_Video.h"

/* The pair table's rows in use are 1K apart ( a row a colour of the second pixel ), 128 bytes each: all of them
   in two stretches of the data cache's 2K, which they fill by themselves. They are put where nothing else of
   every scanline lies: 728-855 and 1752-1879 ( the places of the rest: tools/check_hot_layout.py -d ). The
   8-bit screen's variables ( the end of this file ) lie before the table, from 308 on: the offset below is what
   leaves the table at 728, and tools/check_hot_layout.py -d shows whether it still does. */
NES_DATA_AT( 304 )

uint32_t NesPair[ NES_PAIRS ];

/* Two pixels of a line read at once */
typedef uint16_t __attribute__((may_alias)) PIXPAIR;

void NesVideo_Update()
{
  static BYTE bBlackDone;
  DWORD dwDirty = PalDirty;

  PalDirty = 0;
  if ( !bBlackDone )
  {
    // The first time: every pair
    bBlackDone = 1;
    dwDirty = 0xffffffff;
    NesPair[ PIX_BLACK | ( PIX_BLACK << 8 ) ] = PalTable[ PIX_BLACK ] | ( (uint32_t)PalTable[ PIX_BLACK ] << 16 );
  }

  // The pairs a changed colour is in
  for ( int nIdx = 0; nIdx < 32; ++nIdx )
  {
    if ( !( ( dwDirty >> nIdx ) & 1 ) )
      continue;
    uint32_t dwColor = PalTable[ nIdx ];
    for ( int nOther = 0; nOther <= PIX_BLACK; ++nOther )
    {
      uint32_t dwOther = PalTable[ nOther ];
      NesPair[ nIdx | ( nOther << 8 ) ] = dwColor | ( dwOther << 16 );
      NesPair[ nOther | ( nIdx << 8 ) ] = dwOther | ( dwColor << 16 );
    }
  }
}

/*-------------------------------------------------------------------*/
/*  Landscape                                                        */
/*-------------------------------------------------------------------*/

/* ( InfoNES.cpp says where and why. The widths in use by default, 320, and the calls that pick the width lie
     in the free stretches; the other widths 4K from them. ) */
NES_HOT_PIECE( video, 2624 )
NES_HOT_PIECE( video2, 2624 )
NES_HOT_PIECE( turn, 3264 )
NES_HOT_PIECE( turn2, 3264 )

NES_HOT_IN( video2 ) void NesVideo_Line256( const BYTE *pbyLine, uint32_t *pdwDst )
{
  const PIXPAIR *pSrc = (const PIXPAIR *)pbyLine;
  const uint32_t *pPair = NesPair;

  for ( int nIdx = 0; nIdx < 32; ++nIdx )
  {
    uint32_t dw0 = pPair[ pSrc[ 0 ] ], dw1 = pPair[ pSrc[ 1 ] ], dw2 = pPair[ pSrc[ 2 ] ], dw3 = pPair[ pSrc[ 3 ] ];
    pdwDst[ 0 ] = dw0;
    pdwDst[ 1 ] = dw1;
    pdwDst[ 2 ] = dw2;
    pdwDst[ 3 ] = dw3;
    pSrc += 4;
    pdwDst += 4;
  }
}

/* Every 4 pixels as 5, the first of them twice: 8 pixels are 5 words */
NES_HOT_IN( video ) void NesVideo_Line320( const BYTE *pbyLine, uint32_t *pdwDst )
{
  const PIXPAIR *pSrc = (const PIXPAIR *)pbyLine;
  const uint32_t *pPair = NesPair;

  for ( int nIdx = 0; nIdx < 32; ++nIdx )
  {
    uint32_t dw0 = pPair[ pSrc[ 0 ] ], dw1 = pPair[ pSrc[ 1 ] ], dw2 = pPair[ pSrc[ 2 ] ], dw3 = pPair[ pSrc[ 3 ] ];
    uint32_t dwFirst = dw0 << 16;
    pdwDst[ 0 ] = dwFirst | ( dwFirst >> 16 );       // 0 0
    pdwDst[ 1 ] = ( dw0 >> 16 ) | ( dw1 << 16 );     // 1 2
    pdwDst[ 2 ] = ( dw1 >> 16 ) | ( dw2 << 16 );     // 3 4
    pdwDst[ 3 ] = dw2;                               // 4 5
    pdwDst[ 4 ] = dw3;                               // 6 7
    pSrc += 4;
    pdwDst += 5;
  }
}

/* Every 7 pixels as 8, the first of them twice: 14 pixels are 8 words.
   18 times, and the last 4 pixels as they are: 292 pixels. */
NES_HOT_IN( video2 ) void NesVideo_Line292( const BYTE *pbyLine, uint32_t *pdwDst )
{
  const PIXPAIR *pSrc = (const PIXPAIR *)pbyLine;
  const uint32_t *pPair = NesPair;

  for ( int nIdx = 0; nIdx < 18; ++nIdx )
  {
    uint32_t dw0 = pPair[ pSrc[ 0 ] ], dw1 = pPair[ pSrc[ 1 ] ], dw2 = pPair[ pSrc[ 2 ] ], dw3 = pPair[ pSrc[ 3 ] ];
    uint32_t dwFirst = dw0 << 16;
    pdwDst[ 0 ] = dwFirst | ( dwFirst >> 16 );       // 0 0
    pdwDst[ 1 ] = ( dw0 >> 16 ) | ( dw1 << 16 );     // 1 2
    pdwDst[ 2 ] = ( dw1 >> 16 ) | ( dw2 << 16 );     // 3 4
    pdwDst[ 3 ] = ( dw2 >> 16 ) | ( dw3 << 16 );     // 5 6
    dwFirst = dw3 >> 16;
    pdwDst[ 4 ] = dwFirst | ( dwFirst << 16 );       // 7 7
    pdwDst[ 5 ] = pPair[ pSrc[ 4 ] ];                // 8 9
    pdwDst[ 6 ] = pPair[ pSrc[ 5 ] ];                // 10 11
    pdwDst[ 7 ] = pPair[ pSrc[ 6 ] ];                // 12 13
    pSrc += 7;
    pdwDst += 8;
  }
  pdwDst[ 0 ] = pPair[ pSrc[ 0 ] ];
  pdwDst[ 1 ] = pPair[ pSrc[ 1 ] ];
}

/* The same for a line at an odd address ( an odd fine scroll ): the pairs
   read are then pixels -1 and 0 ( the line has a valid pixel before it and
   after it ), 1 and 2, 3 and 4... */
NES_HOT_IN( video2 ) void NesVideo_Line256Odd( const BYTE *pbyLine, uint32_t *pdwDst )
{
  const PIXPAIR *pSrc = (const PIXPAIR *)( pbyLine - 1 );
  const uint32_t *pPair = NesPair;
  uint32_t dwLast = pPair[ pSrc[ 0 ] ];   // -1 0

  for ( int nIdx = 0; nIdx < 32; ++nIdx )
  {
    uint32_t dw1 = pPair[ pSrc[ 1 ] ], dw2 = pPair[ pSrc[ 2 ] ], dw3 = pPair[ pSrc[ 3 ] ], dw4 = pPair[ pSrc[ 4 ] ];
    pdwDst[ 0 ] = ( dwLast >> 16 ) | ( dw1 << 16 );  // 0 1
    pdwDst[ 1 ] = ( dw1 >> 16 ) | ( dw2 << 16 );     // 2 3
    pdwDst[ 2 ] = ( dw2 >> 16 ) | ( dw3 << 16 );     // 4 5
    pdwDst[ 3 ] = ( dw3 >> 16 ) | ( dw4 << 16 );     // 6 7
    dwLast = dw4;
    pSrc += 4;
    pdwDst += 4;
  }
}

NES_HOT_IN( video ) void NesVideo_Line320Odd( const BYTE *pbyLine, uint32_t *pdwDst )
{
  const PIXPAIR *pSrc = (const PIXPAIR *)( pbyLine - 1 );
  const uint32_t *pPair = NesPair;
  uint32_t dwLast = pPair[ pSrc[ 0 ] ];   // -1 0

  for ( int nIdx = 0; nIdx < 32; ++nIdx )
  {
    uint32_t dw1 = pPair[ pSrc[ 1 ] ], dw2 = pPair[ pSrc[ 2 ] ], dw3 = pPair[ pSrc[ 3 ] ], dw4 = pPair[ pSrc[ 4 ] ];
    uint32_t dwFirst = dwLast >> 16;
    pdwDst[ 0 ] = dwFirst | ( dwFirst << 16 );       // 0 0
    pdwDst[ 1 ] = dw1;                               // 1 2
    pdwDst[ 2 ] = dw2;                               // 3 4
    pdwDst[ 3 ] = ( dw2 >> 16 ) | ( dw3 << 16 );     // 4 5
    pdwDst[ 4 ] = ( dw3 >> 16 ) | ( dw4 << 16 );     // 6 7
    dwLast = dw4;
    pSrc += 4;
    pdwDst += 5;
  }
}

NES_HOT_IN( video2 ) void NesVideo_Line292Odd( const BYTE *pbyLine, uint32_t *pdwDst )
{
  const PIXPAIR *pSrc = (const PIXPAIR *)( pbyLine - 1 );
  const uint32_t *pPair = NesPair;
  uint32_t dwLast = pPair[ pSrc[ 0 ] ];   // -1 0

  for ( int nIdx = 0; nIdx < 18; ++nIdx )
  {
    uint32_t dw1 = pPair[ pSrc[ 1 ] ], dw2 = pPair[ pSrc[ 2 ] ], dw3 = pPair[ pSrc[ 3 ] ], dw4 = pPair[ pSrc[ 4 ] ];
    uint32_t dw5 = pPair[ pSrc[ 5 ] ], dw6 = pPair[ pSrc[ 6 ] ], dw7 = pPair[ pSrc[ 7 ] ];
    uint32_t dwFirst = dwLast >> 16;
    pdwDst[ 0 ] = dwFirst | ( dwFirst << 16 );       // 0 0
    pdwDst[ 1 ] = dw1;                               // 1 2
    pdwDst[ 2 ] = dw2;                               // 3 4
    pdwDst[ 3 ] = dw3;                               // 5 6
    dwFirst = dw4 << 16;
    pdwDst[ 4 ] = dwFirst | ( dwFirst >> 16 );       // 7 7
    pdwDst[ 5 ] = ( dw4 >> 16 ) | ( dw5 << 16 );     // 8 9
    pdwDst[ 6 ] = ( dw5 >> 16 ) | ( dw6 << 16 );     // 10 11
    pdwDst[ 7 ] = ( dw6 >> 16 ) | ( dw7 << 16 );     // 12 13
    dwLast = dw7;
    pSrc += 7;
    pdwDst += 8;
  }
  {
    uint32_t dw1 = pPair[ pSrc[ 1 ] ], dw2 = pPair[ pSrc[ 2 ] ];
    pdwDst[ 0 ] = ( dwLast >> 16 ) | ( dw1 << 16 );  // 252 253
    pdwDst[ 1 ] = ( dw1 >> 16 ) | ( dw2 << 16 );     // 254 255
  }
}

NES_HOT_IN( video ) void NesVideo_Line( int nWidth, const BYTE *pbyLine, uint32_t *pdwDst )
{
  if ( (uintptr_t)pbyLine & 1 )
  {
    if ( nWidth == NES_WIDTH_320 )
      NesVideo_Line320Odd( pbyLine, pdwDst );
    else
    if ( nWidth == NES_WIDTH_292 )
      NesVideo_Line292Odd( pbyLine, pdwDst );
    else
      NesVideo_Line256Odd( pbyLine, pdwDst );
    return;
  }
  if ( nWidth == NES_WIDTH_320 )
    NesVideo_Line320( pbyLine, pdwDst );
  else
  if ( nWidth == NES_WIDTH_292 )
    NesVideo_Line292( pbyLine, pdwDst );
  else
    NesVideo_Line256( pbyLine, pdwDst );
}

/*-------------------------------------------------------------------*/
/*  Portrait                                                         */
/*-------------------------------------------------------------------*/

/* The word of a column: the lower scanline's pixel first */
#define TURN_WORD( nX )  pPair[ pbyLower[ nX ] | ( pbyUpper[ nX ] << 8 ) ]

NES_HOT_IN( turn2 ) void NesVideo_Turn256( const BYTE *pbyUpper, const BYTE *pbyLower, uint32_t *pdwDst )
{
  const uint32_t *pPair = NesPair;

  for ( int nX = 0; nX < 256; nX += 4 )
  {
    pdwDst[ 0 * NES_TURN_STEP ] = TURN_WORD( nX );
    pdwDst[ 1 * NES_TURN_STEP ] = TURN_WORD( nX + 1 );
    pdwDst[ 2 * NES_TURN_STEP ] = TURN_WORD( nX + 2 );
    pdwDst[ 3 * NES_TURN_STEP ] = TURN_WORD( nX + 3 );
    pdwDst += 4 * NES_TURN_STEP;
  }
}

/* The same columns twice as the lines above have them */
NES_HOT_IN( turn ) void NesVideo_Turn320( const BYTE *pbyUpper, const BYTE *pbyLower, uint32_t *pdwDst )
{
  const uint32_t *pPair = NesPair;

  for ( int nX = 0; nX < 256; nX += 4 )
  {
    uint32_t dwFirst = TURN_WORD( nX );
    pdwDst[ 0 * NES_TURN_STEP ] = dwFirst;
    pdwDst[ 1 * NES_TURN_STEP ] = dwFirst;
    pdwDst[ 2 * NES_TURN_STEP ] = TURN_WORD( nX + 1 );
    pdwDst[ 3 * NES_TURN_STEP ] = TURN_WORD( nX + 2 );
    pdwDst[ 4 * NES_TURN_STEP ] = TURN_WORD( nX + 3 );
    pdwDst += 5 * NES_TURN_STEP;
  }
}

NES_HOT_IN( turn2 ) void NesVideo_Turn292( const BYTE *pbyUpper, const BYTE *pbyLower, uint32_t *pdwDst )
{
  const uint32_t *pPair = NesPair;
  int nX = 0;

  for ( ; nX < 252; nX += 7 )
  {
    uint32_t dwFirst = TURN_WORD( nX );
    pdwDst[ 0 * NES_TURN_STEP ] = dwFirst;
    pdwDst[ 1 * NES_TURN_STEP ] = dwFirst;
    pdwDst[ 2 * NES_TURN_STEP ] = TURN_WORD( nX + 1 );
    pdwDst[ 3 * NES_TURN_STEP ] = TURN_WORD( nX + 2 );
    pdwDst[ 4 * NES_TURN_STEP ] = TURN_WORD( nX + 3 );
    pdwDst[ 5 * NES_TURN_STEP ] = TURN_WORD( nX + 4 );
    pdwDst[ 6 * NES_TURN_STEP ] = TURN_WORD( nX + 5 );
    pdwDst[ 7 * NES_TURN_STEP ] = TURN_WORD( nX + 6 );
    pdwDst += 8 * NES_TURN_STEP;
  }
  for ( ; nX < 256; ++nX )
  {
    pdwDst[ 0 ] = TURN_WORD( nX );
    pdwDst += NES_TURN_STEP;
  }
}

NES_HOT_IN( turn ) void NesVideo_Turn( int nWidth, const BYTE *pbyUpper, const BYTE *pbyLower, uint32_t *pdwDst )
{
  if ( nWidth == NES_WIDTH_320 )
    NesVideo_Turn320( pbyUpper, pbyLower, pdwDst );
  else
  if ( nWidth == NES_WIDTH_292 )
    NesVideo_Turn292( pbyUpper, pbyLower, pdwDst );
  else
    NesVideo_Turn256( pbyUpper, pbyLower, pdwDst );
}

/*-------------------------------------------------------------------*/
/*  An 8-bit frame buffer ( NES_Video.h )                            */
/*-------------------------------------------------------------------*/

uint32_t NesBankAdd;
BYTE NesBankPending;
uint32_t NesBankStolen;

static WORD awBankColor[ NES_BANKS ][ PIX_BLACK + 1 ];   /* what each bank holds */
static BYTE abyBankValid[ NES_BANKS ];
static BYTE abyBufferBanks[ NES_BUFFERS ];               /* the banks each buffer's frame has pixels of */
static BYTE byBankNow;                                   /* the lines' bank now + 1, 0: none yet */
static BYTE byBuffer;                                    /* the buffer drawn into */

void NesVideo8_Reset()
{
  memset( abyBankValid, 0, sizeof abyBankValid );
  memset( abyBufferBanks, 0, sizeof abyBufferBanks );
  byBankNow = 0;
  NesBankPending = 1;
}

void NesVideo8_Begin( int nBuffer )
{
  byBuffer = (BYTE)nBuffer;
  abyBufferBanks[ nBuffer ] = 0;
  NesBankPending = 1;
}

static inline int BankIs( int nIdx )
{
  return abyBankValid[ nIdx ] && memcmp( awBankColor[ nIdx ], PalTable, sizeof awBankColor[ 0 ] ) == 0;
}

void NesVideo8_Update()
{
  int nIdx, nNew = -1, nBank = (int)byBankNow - 1;

  // ( NesPair is not brought up to date: NES_Video.h )
  PalDirty = 0;
  NesBankPending = 0;

  if ( nBank >= 0 && BankIs( nBank ) )
    nNew = nBank;
  for ( nIdx = 0; nNew < 0 && nIdx < NES_BANKS; ++nIdx )
    if ( BankIs( nIdx ) )
      nNew = nIdx;

  if ( nNew < 0 )
  {
    // A bank no frame has pixels of; else one this frame has none of ( another frame's colours go wrong
    // until it leaves the screen ); else the lines' own
    BYTE byUsed = 0;
    for ( nIdx = 0; nIdx < NES_BUFFERS; ++nIdx )
      byUsed |= abyBufferBanks[ nIdx ];
    for ( nIdx = 0; nNew < 0 && nIdx < NES_BANKS; ++nIdx )
      if ( !( ( byUsed >> nIdx ) & 1 ) )
        nNew = nIdx;
    if ( nNew < 0 )
    {
      ++NesBankStolen;
      for ( nIdx = 0; nNew < 0 && nIdx < NES_BANKS; ++nIdx )
        if ( !( ( abyBufferBanks[ byBuffer ] >> nIdx ) & 1 ) )
          nNew = nIdx;
      if ( nNew < 0 )
        nNew = nBank < 0 ? 0 : nBank;
    }
    memcpy( awBankColor[ nNew ], PalTable, sizeof awBankColor[ 0 ] );
    abyBankValid[ nNew ] = 1;
    NesVideo8_Colors( NES_BANK_FIRST + nNew * NES_BANK_SIZE, awBankColor[ nNew ], PIX_BLACK + 1 );
  }

  byBankNow = (BYTE)( nNew + 1 );
  abyBufferBanks[ byBuffer ] |= (BYTE)( 1 << nNew );
  NesBankAdd = (uint32_t)( NES_BANK_FIRST + nNew * NES_BANK_SIZE ) * 0x01010101u;
}

/* The lines: whole words read at the multiples of 4 around the pixels, the bank added, and the words to store
   put together from them: as they are or with a pixel twice, and for each place the first pixel can have in
   its word ( tools/gen_video8.py writes them ). On an older CX they run in place of the 16-bit lines above, so
   they lie at those lines' places. */
typedef uint32_t __attribute__((may_alias)) PIXWORD;

#include "NES_Video8.inc"

NES_HOT_IN( video ) void NesVideo8_Line( int nWidth, const BYTE *pbyLine, uint32_t *pdwDst )
{
  apfnLine8[ nWidth ][ (uintptr_t)pbyLine & 3 ]( (const PIXWORD *)( (uintptr_t)pbyLine & ~(uintptr_t)3 ), pdwDst );
}
