/* Made by tools/gen_video8.py: not to be changed by hand. */

NES_HOT_IN( video ) void NesVideo8_Line320_0( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;

  for ( int nTurn = 0; nTurn < 16; ++nTurn )
  {
    uint32_t w0 = pSrc[ 0 ], w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ];
    pdwDst[ 0 ] = ( ( w0 & 0x000000ff ) | ( w0 << 8 ) ) + dwAdd;
    pdwDst[ 1 ] = ( ( w0 >> 24 ) | ( ( w1 << 8 ) & 0x0000ff00 ) | ( w1 << 16 ) ) + dwAdd;
    pdwDst[ 2 ] = ( ( w1 >> 16 ) | ( ( w2 << 16 ) & 0x00ff0000 ) | ( w2 << 24 ) ) + dwAdd;
    pdwDst[ 3 ] = ( ( w2 >> 8 ) | ( w3 << 24 ) ) + dwAdd;
    pdwDst[ 4 ] = ( w3 ) + dwAdd;
    pSrc += 4;
    pdwDst += 5;
  }
}

NES_HOT_IN( video ) void NesVideo8_Line320_1( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;
  uint32_t w0 = pSrc[ 0 ];

  for ( int nTurn = 0; nTurn < 16; ++nTurn )
  {
    uint32_t w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ], w4 = pSrc[ 4 ];
    pdwDst[ 0 ] = ( ( ( w0 >> 8 ) & 0x000000ff ) | ( w0 & 0xffffff00 ) ) + dwAdd;
    pdwDst[ 1 ] = ( ( w1 & 0x0000ffff ) | ( ( w1 << 8 ) & 0xffff0000 ) ) + dwAdd;
    pdwDst[ 2 ] = ( ( w1 >> 24 ) | ( ( w2 << 8 ) & 0x00ffff00 ) | ( ( w2 << 16 ) & 0xff000000 ) ) + dwAdd;
    pdwDst[ 3 ] = ( ( w2 >> 16 ) | ( w3 << 16 ) ) + dwAdd;
    pdwDst[ 4 ] = ( ( w3 >> 8 ) | ( w4 << 24 ) ) + dwAdd;
    w0 = w4;
    pSrc += 4;
    pdwDst += 5;
  }
}

NES_HOT_IN( video ) void NesVideo8_Line320_2( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;
  uint32_t w0 = pSrc[ 0 ];

  for ( int nTurn = 0; nTurn < 16; ++nTurn )
  {
    uint32_t w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ], w4 = pSrc[ 4 ];
    pdwDst[ 0 ] = ( ( ( w0 >> 16 ) & 0x000000ff ) | ( ( w0 >> 8 ) & 0x00ffff00 ) | ( w1 << 24 ) ) + dwAdd;
    pdwDst[ 1 ] = ( ( ( w1 >> 8 ) & 0x0000ffff ) | ( w1 & 0xffff0000 ) ) + dwAdd;
    pdwDst[ 2 ] = ( ( w2 & 0x00ffffff ) | ( ( w2 << 8 ) & 0xff000000 ) ) + dwAdd;
    pdwDst[ 3 ] = ( ( w2 >> 24 ) | ( w3 << 8 ) ) + dwAdd;
    pdwDst[ 4 ] = ( ( w3 >> 16 ) | ( w4 << 16 ) ) + dwAdd;
    w0 = w4;
    pSrc += 4;
    pdwDst += 5;
  }
}

NES_HOT_IN( video ) void NesVideo8_Line320_3( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;
  uint32_t w0 = pSrc[ 0 ];

  for ( int nTurn = 0; nTurn < 16; ++nTurn )
  {
    uint32_t w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ], w4 = pSrc[ 4 ];
    pdwDst[ 0 ] = ( ( w0 >> 24 ) | ( ( w0 >> 16 ) & 0x0000ff00 ) | ( w1 << 16 ) ) + dwAdd;
    pdwDst[ 1 ] = ( ( w1 >> 16 ) | ( ( w1 >> 8 ) & 0x00ff0000 ) | ( w2 << 24 ) ) + dwAdd;
    pdwDst[ 2 ] = ( ( w2 >> 8 ) | ( w2 & 0xff000000 ) ) + dwAdd;
    pdwDst[ 3 ] = ( w3 ) + dwAdd;
    pdwDst[ 4 ] = ( ( w3 >> 24 ) | ( w4 << 8 ) ) + dwAdd;
    w0 = w4;
    pSrc += 4;
    pdwDst += 5;
  }
}

NES_HOT_IN( video2 ) void NesVideo8_Line256_0( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;

  for ( int nTurn = 0; nTurn < 16; ++nTurn )
  {
    uint32_t w0 = pSrc[ 0 ], w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ];
    pdwDst[ 0 ] = ( w0 ) + dwAdd;
    pdwDst[ 1 ] = ( w1 ) + dwAdd;
    pdwDst[ 2 ] = ( w2 ) + dwAdd;
    pdwDst[ 3 ] = ( w3 ) + dwAdd;
    pSrc += 4;
    pdwDst += 4;
  }
}

NES_HOT_IN( video2 ) void NesVideo8_Line256_1( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;
  uint32_t w0 = pSrc[ 0 ];

  for ( int nTurn = 0; nTurn < 16; ++nTurn )
  {
    uint32_t w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ], w4 = pSrc[ 4 ];
    pdwDst[ 0 ] = ( ( w0 >> 8 ) | ( w1 << 24 ) ) + dwAdd;
    pdwDst[ 1 ] = ( ( w1 >> 8 ) | ( w2 << 24 ) ) + dwAdd;
    pdwDst[ 2 ] = ( ( w2 >> 8 ) | ( w3 << 24 ) ) + dwAdd;
    pdwDst[ 3 ] = ( ( w3 >> 8 ) | ( w4 << 24 ) ) + dwAdd;
    w0 = w4;
    pSrc += 4;
    pdwDst += 4;
  }
}

NES_HOT_IN( video2 ) void NesVideo8_Line256_2( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;
  uint32_t w0 = pSrc[ 0 ];

  for ( int nTurn = 0; nTurn < 16; ++nTurn )
  {
    uint32_t w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ], w4 = pSrc[ 4 ];
    pdwDst[ 0 ] = ( ( w0 >> 16 ) | ( w1 << 16 ) ) + dwAdd;
    pdwDst[ 1 ] = ( ( w1 >> 16 ) | ( w2 << 16 ) ) + dwAdd;
    pdwDst[ 2 ] = ( ( w2 >> 16 ) | ( w3 << 16 ) ) + dwAdd;
    pdwDst[ 3 ] = ( ( w3 >> 16 ) | ( w4 << 16 ) ) + dwAdd;
    w0 = w4;
    pSrc += 4;
    pdwDst += 4;
  }
}

NES_HOT_IN( video2 ) void NesVideo8_Line256_3( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;
  uint32_t w0 = pSrc[ 0 ];

  for ( int nTurn = 0; nTurn < 16; ++nTurn )
  {
    uint32_t w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ], w4 = pSrc[ 4 ];
    pdwDst[ 0 ] = ( ( w0 >> 24 ) | ( w1 << 8 ) ) + dwAdd;
    pdwDst[ 1 ] = ( ( w1 >> 24 ) | ( w2 << 8 ) ) + dwAdd;
    pdwDst[ 2 ] = ( ( w2 >> 24 ) | ( w3 << 8 ) ) + dwAdd;
    pdwDst[ 3 ] = ( ( w3 >> 24 ) | ( w4 << 8 ) ) + dwAdd;
    w0 = w4;
    pSrc += 4;
    pdwDst += 4;
  }
}

NES_HOT_IN( video2 ) void NesVideo8_Line292_0( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;

  for ( int nTurn = 0; nTurn < 9; ++nTurn )
  {
    uint32_t w0 = pSrc[ 0 ], w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ], w4 = pSrc[ 4 ], w5 = pSrc[ 5 ], w6 = pSrc[ 6 ];
    pdwDst[ 0 ] = ( ( w0 & 0x000000ff ) | ( w0 << 8 ) ) + dwAdd;
    pdwDst[ 1 ] = ( ( w0 >> 24 ) | ( w1 << 8 ) ) + dwAdd;
    pdwDst[ 2 ] = ( ( w1 >> 24 ) | ( ( w1 >> 16 ) & 0x0000ff00 ) | ( w2 << 16 ) ) + dwAdd;
    pdwDst[ 3 ] = ( ( w2 >> 16 ) | ( w3 << 16 ) ) + dwAdd;
    pdwDst[ 4 ] = ( ( ( w3 >> 16 ) & 0x000000ff ) | ( ( w3 >> 8 ) & 0x00ffff00 ) | ( w4 << 24 ) ) + dwAdd;
    pdwDst[ 5 ] = ( ( w4 >> 8 ) | ( w5 << 24 ) ) + dwAdd;
    pdwDst[ 6 ] = ( ( ( w5 >> 8 ) & 0x000000ff ) | ( w5 & 0xffffff00 ) ) + dwAdd;
    pdwDst[ 7 ] = ( w6 ) + dwAdd;
    pSrc += 7;
    pdwDst += 8;
  }
  uint32_t w0 = pSrc[ 0 ];
  pdwDst[ 0 ] = ( w0 ) + dwAdd;
}

NES_HOT_IN( video2 ) void NesVideo8_Line292_1( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;
  uint32_t w0 = pSrc[ 0 ];

  for ( int nTurn = 0; nTurn < 9; ++nTurn )
  {
    uint32_t w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ], w4 = pSrc[ 4 ], w5 = pSrc[ 5 ], w6 = pSrc[ 6 ], w7 = pSrc[ 7 ];
    pdwDst[ 0 ] = ( ( ( w0 >> 8 ) & 0x000000ff ) | ( w0 & 0xffffff00 ) ) + dwAdd;
    pdwDst[ 1 ] = ( w1 ) + dwAdd;
    pdwDst[ 2 ] = ( ( w2 & 0x000000ff ) | ( w2 << 8 ) ) + dwAdd;
    pdwDst[ 3 ] = ( ( w2 >> 24 ) | ( w3 << 8 ) ) + dwAdd;
    pdwDst[ 4 ] = ( ( w3 >> 24 ) | ( ( w3 >> 16 ) & 0x0000ff00 ) | ( w4 << 16 ) ) + dwAdd;
    pdwDst[ 5 ] = ( ( w4 >> 16 ) | ( w5 << 16 ) ) + dwAdd;
    pdwDst[ 6 ] = ( ( ( w5 >> 16 ) & 0x000000ff ) | ( ( w5 >> 8 ) & 0x00ffff00 ) | ( w6 << 24 ) ) + dwAdd;
    pdwDst[ 7 ] = ( ( w6 >> 8 ) | ( w7 << 24 ) ) + dwAdd;
    w0 = w7;
    pSrc += 7;
    pdwDst += 8;
  }
  uint32_t w1 = pSrc[ 1 ];
  pdwDst[ 0 ] = ( ( w0 >> 8 ) | ( w1 << 24 ) ) + dwAdd;
}

NES_HOT_IN( video2 ) void NesVideo8_Line292_2( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;
  uint32_t w0 = pSrc[ 0 ];

  for ( int nTurn = 0; nTurn < 9; ++nTurn )
  {
    uint32_t w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ], w4 = pSrc[ 4 ], w5 = pSrc[ 5 ], w6 = pSrc[ 6 ], w7 = pSrc[ 7 ];
    pdwDst[ 0 ] = ( ( ( w0 >> 16 ) & 0x000000ff ) | ( ( w0 >> 8 ) & 0x00ffff00 ) | ( w1 << 24 ) ) + dwAdd;
    pdwDst[ 1 ] = ( ( w1 >> 8 ) | ( w2 << 24 ) ) + dwAdd;
    pdwDst[ 2 ] = ( ( ( w2 >> 8 ) & 0x000000ff ) | ( w2 & 0xffffff00 ) ) + dwAdd;
    pdwDst[ 3 ] = ( w3 ) + dwAdd;
    pdwDst[ 4 ] = ( ( w4 & 0x000000ff ) | ( w4 << 8 ) ) + dwAdd;
    pdwDst[ 5 ] = ( ( w4 >> 24 ) | ( w5 << 8 ) ) + dwAdd;
    pdwDst[ 6 ] = ( ( w5 >> 24 ) | ( ( w5 >> 16 ) & 0x0000ff00 ) | ( w6 << 16 ) ) + dwAdd;
    pdwDst[ 7 ] = ( ( w6 >> 16 ) | ( w7 << 16 ) ) + dwAdd;
    w0 = w7;
    pSrc += 7;
    pdwDst += 8;
  }
  uint32_t w1 = pSrc[ 1 ];
  pdwDst[ 0 ] = ( ( w0 >> 16 ) | ( w1 << 16 ) ) + dwAdd;
}

NES_HOT_IN( video2 ) void NesVideo8_Line292_3( const PIXWORD *pSrc, uint32_t *pdwDst )
{
  const uint32_t dwAdd = NesBankAdd;
  uint32_t w0 = pSrc[ 0 ];

  for ( int nTurn = 0; nTurn < 9; ++nTurn )
  {
    uint32_t w1 = pSrc[ 1 ], w2 = pSrc[ 2 ], w3 = pSrc[ 3 ], w4 = pSrc[ 4 ], w5 = pSrc[ 5 ], w6 = pSrc[ 6 ], w7 = pSrc[ 7 ];
    pdwDst[ 0 ] = ( ( w0 >> 24 ) | ( ( w0 >> 16 ) & 0x0000ff00 ) | ( w1 << 16 ) ) + dwAdd;
    pdwDst[ 1 ] = ( ( w1 >> 16 ) | ( w2 << 16 ) ) + dwAdd;
    pdwDst[ 2 ] = ( ( ( w2 >> 16 ) & 0x000000ff ) | ( ( w2 >> 8 ) & 0x00ffff00 ) | ( w3 << 24 ) ) + dwAdd;
    pdwDst[ 3 ] = ( ( w3 >> 8 ) | ( w4 << 24 ) ) + dwAdd;
    pdwDst[ 4 ] = ( ( ( w4 >> 8 ) & 0x000000ff ) | ( w4 & 0xffffff00 ) ) + dwAdd;
    pdwDst[ 5 ] = ( w5 ) + dwAdd;
    pdwDst[ 6 ] = ( ( w6 & 0x000000ff ) | ( w6 << 8 ) ) + dwAdd;
    pdwDst[ 7 ] = ( ( w6 >> 24 ) | ( w7 << 8 ) ) + dwAdd;
    w0 = w7;
    pSrc += 7;
    pdwDst += 8;
  }
  uint32_t w1 = pSrc[ 1 ];
  pdwDst[ 0 ] = ( ( w0 >> 24 ) | ( w1 << 8 ) ) + dwAdd;
}

typedef void NESVIDEO8LINE( const PIXWORD *pSrc, uint32_t *pdwDst );
static NESVIDEO8LINE * const apfnLine8[ NES_WIDTHS ][ 4 ] =
{
  { NesVideo8_Line256_0, NesVideo8_Line256_1, NesVideo8_Line256_2, NesVideo8_Line256_3 },
  { NesVideo8_Line292_0, NesVideo8_Line292_1, NesVideo8_Line292_2, NesVideo8_Line292_3 },
  { NesVideo8_Line320_0, NesVideo8_Line320_1, NesVideo8_Line320_2, NesVideo8_Line320_3 },
};
