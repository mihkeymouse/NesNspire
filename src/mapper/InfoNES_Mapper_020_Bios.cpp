/*===================================================================*/
/*                                                                   */
/*   Mapper 20: the Disk System's BIOS, as this emulator's own       */
/*   routines ( no BIOS file is read, none is needed )               */
/*                                                                   */
/*===================================================================*/

/*
 *  The 8K at $E000 are built by Map20_BiosBuild(). A game calls the
 *  BIOS' routines at their known addresses; at each of them stands
 *    JSR $FAFA
 *  and at $FAFA the one piece of 6502 code they share: it pushes P, A, X
 *  and Y, writes the stack pointer to FDS_TRAP, which brings the CPU's
 *  registers here ( Map20_Trap() ) through the stack, whichever CPU core
 *  runs; the routine is done here, in C, on the machine's memory; then the
 *  stub takes the stack pointer to go on with from FDS_TRAP_S, pulls Y,
 *  X, A and P and returns with RTS.
 *
 *  What cannot be done at once is 6502 code of this file's own, at the
 *  BIOS' addresses: the interrupt vectors and their dispatch through
 *  $0100 and $0101 to the game's vectors at $DFF6-$DFFF, the waiting for
 *  an interrupt, the two delay loops, the reset.
 *
 *  Every other address of the 8K holds JSR $FAFA too ( and the single
 *  byte NOP $FA, so that the middle of one leads into the next ): a call
 *  to an address that is no routine here is counted in Map20_Unknown and
 *  returns like a subroutine that does nothing.
 *
 *  The disk routines work on the drive of InfoNES_Mapper_020.cpp at once:
 *  the head is moved and read with the same functions the drive's own
 *  registers use, and the registers are left as the routines leave them.
 */

/* The registers of a routine being done */
struct BiosCpu
{
  BYTE a, x, y, p, s;
};

/*-------------------------------------------------------------------*/
/*  The machine's memory, as a program has it                        */
/*-------------------------------------------------------------------*/
static BYTE Bios_Rd( unsigned wAddr )
{
  wAddr &= 0xffff;
  if ( wAddr < 0x2000 )
    return RAM[ wAddr & 0x7ff ];
  if ( wAddr >= 0x8000 )
    return ROMBANK[ ( wAddr >> 13 ) & 3 ][ wAddr & 0x1fff ];
  if ( wAddr >= 0x6000 )
    return SRAM[ wAddr & 0x1fff ];
  return K6502_BusRead( (WORD)wAddr );
}

static void Bios_Wr( unsigned wAddr, BYTE byData )
{
  wAddr &= 0xffff;
  if ( wAddr < 0x2000 )
    RAM[ wAddr & 0x7ff ] = byData;
  else
  if ( wAddr >= 0xe000 )
    ;
  else
  if ( wAddr >= 0x8000 )
    DRAM[ wAddr - 0x8000 ] = byData;
  else
  if ( wAddr >= 0x6000 )
    SRAM[ wAddr & 0x1fff ] = byData;
  else
    K6502_BusWrite( (WORD)wAddr, byData );
}

/* The 16 bit pointer in the zero page at byZp */
static unsigned Bios_Ptr( BYTE byZp )
{
  return RAM[ byZp ] | ( RAM[ (BYTE)( byZp + 1 ) ] << 8 );
}

#define STK( n )   RAM[ 0x100 + (BYTE)( n ) ]

static void Bios_Push( struct BiosCpu *c, BYTE byData )
{
  STK( c->s ) = byData;
  --c->s;
}

static BYTE Bios_Pull( struct BiosCpu *c )
{
  ++c->s;
  return STK( c->s );
}

/* To go on at wAddr when the routine returns */
static void Bios_Goto( struct BiosCpu *c, unsigned wAddr )
{
  Bios_Push( c, (BYTE)( ( wAddr - 1 ) >> 8 ) );
  Bios_Push( c, (BYTE)( wAddr - 1 ) );
}

/*-------------------------------------------------------------------*/
/*  The flags, as the 6502's instructions leave them                 */
/*-------------------------------------------------------------------*/
static BYTE Bios_Nz( struct BiosCpu *c, BYTE by )
{
  c->p = ( c->p & ~( FLAG_N | FLAG_Z ) ) | ( by & FLAG_N ) | ( by ? 0 : FLAG_Z );
  return by;
}

static void Bios_SetC( struct BiosCpu *c, int bSet )
{
  c->p = bSet ? ( c->p | FLAG_C ) : ( c->p & ~FLAG_C );
}

static BYTE Bios_Adc( struct BiosCpu *c, BYTE byA, BYTE byM )
{
  unsigned n = byA + byM + ( c->p & FLAG_C );

  c->p &= ~( FLAG_C | FLAG_V );
  if ( n > 0xff )
    c->p |= FLAG_C;
  if ( ~( byA ^ byM ) & ( byA ^ n ) & 0x80 )
    c->p |= FLAG_V;
  return Bios_Nz( c, (BYTE)n );
}

static void Bios_Cmp( struct BiosCpu *c, BYTE byA, BYTE byM )
{
  Bios_SetC( c, byA >= byM );
  Bios_Nz( c, (BYTE)( byA - byM ) );
}

static BYTE Bios_Asl( struct BiosCpu *c, BYTE by )
{
  Bios_SetC( c, by & 0x80 );
  return Bios_Nz( c, (BYTE)( by << 1 ) );
}

static BYTE Bios_Lsr( struct BiosCpu *c, BYTE by )
{
  Bios_SetC( c, by & 1 );
  return Bios_Nz( c, by >> 1 );
}

static BYTE Bios_Rol( struct BiosCpu *c, BYTE by )
{
  BYTE byRet = (BYTE)( ( by << 1 ) | ( c->p & FLAG_C ) );
  Bios_SetC( c, by & 0x80 );
  return Bios_Nz( c, byRet );
}

static BYTE Bios_Ror( struct BiosCpu *c, BYTE by )
{
  BYTE byRet = (BYTE)( ( by >> 1 ) | ( ( c->p & FLAG_C ) << 7 ) );
  Bios_SetC( c, by & 1 );
  return Bios_Nz( c, byRet );
}

/*===================================================================*/
/*  The screen and the picture memory                                */
/*===================================================================*/

/* $E161 DisPFObj, $E16B EnPFObj, $E171 DisObj, $E178 EnObj, $E17E DisPF,
   $E185 EnPF: bits of $2001 through its copy at $FE */
static void Bios_Mask( struct BiosCpu *c, BYTE byAnd, BYTE byOr )
{
  c->a = Bios_Nz( c, ( RAM[ 0xfe ] & byAnd ) | byOr );
  RAM[ 0xfe ] = c->a;
  Bios_Wr( 0x2001, c->a );
}

static void Bios_DisPFObj( struct BiosCpu *c ) { Bios_Mask( c, 0xe7, 0x00 ); }
static void Bios_EnPFObj( struct BiosCpu *c )  { Bios_Mask( c, 0xff, 0x18 ); }
static void Bios_DisObj( struct BiosCpu *c )   { Bios_Mask( c, 0xef, 0x00 ); }
static void Bios_EnObj( struct BiosCpu *c )    { Bios_Mask( c, 0xff, 0x10 ); }
static void Bios_DisPF( struct BiosCpu *c )    { Bios_Mask( c, 0xf7, 0x00 ); }
static void Bios_EnPF( struct BiosCpu *c )     { Bios_Mask( c, 0xff, 0x08 ); }

/* $E1B2 VINTWait: A and $0100 are kept on the stack ( the stub made room
   for them ), $0100 = 0 has the next NMI come to Bios_VintNmi(), the NMI
   is switched on and the stub waits for it */
#define BIOS_VINT_WAIT   0xe1b7

static void Bios_VintWait( struct BiosCpu *c )
{
  STK( c->s + 2 ) = c->a;
  STK( c->s + 1 ) = RAM[ 0x100 ];
  RAM[ 0x100 ] = 0;
  c->a = Bios_Nz( c, RAM[ 0xff ] | 0x80 );
  RAM[ 0xff ] = c->a;
  Bios_Wr( 0x2000, c->a );
  Bios_Goto( c, BIOS_VINT_WAIT );
}

/* The NMI that ends it: NMI off again, $2002 read, the NMI's three bytes
   dropped, $0100 and A back, and to VINTWait's caller */
static void Bios_VintNmi( struct BiosCpu *c )
{
  RAM[ 0xff ] &= 0x7f;
  Bios_Wr( 0x2000, RAM[ 0xff ] );
  Bios_Rd( 0x2002 );
  c->s += 3;
  RAM[ 0x100 ] = Bios_Pull( c );
  c->a = Bios_Nz( c, Bios_Pull( c ) );
}

/* $E844 FetchDirectPtr: the two bytes after the JSR of the caller's
   caller to $00/$01, and that return address past them. bySp is the
   stack pointer in the routine that asks. */
static void Bios_FetchPtr( struct BiosCpu *c, BYTE bySp )
{
  unsigned wAt;

  RAM[ 5 ] = STK( bySp + 3 );
  RAM[ 6 ] = STK( bySp + 4 );
  wAt = Bios_Ptr( 5 );
  RAM[ 0 ] = Bios_Rd( wAt + 1 );
  RAM[ 1 ] = Bios_Rd( wAt + 2 );
  Bios_SetC( c, 0 );
  STK( bySp + 3 ) = Bios_Adc( c, 2, RAM[ 5 ] );
  c->a = Bios_Adc( c, 0, RAM[ 6 ] );
  STK( bySp + 4 ) = c->a;
  c->x = bySp;
  c->y = 2;
}

static void Bios_FetchDirectPtr( struct BiosCpu *c ) { Bios_FetchPtr( c, c->s ); }

/* The end of a picture memory string at $3Fxx: the address back to 0, as
   a palette write leaves the picture otherwise */
static void Bios_PalEnd( struct BiosCpu *c, BYTE byHigh )
{
  Bios_Cmp( c, byHigh, 0x3f );
  if ( byHigh == 0x3f )
  {
    Bios_Wr( 0x2006, 0x3f );
    Bios_Wr( 0x2006, 0 );
    Bios_Wr( 0x2006, 0 );
    Bios_Wr( 0x2006, 0 );
  }
}

/* $E7BB VRAMStructWrite: the structures at the pointer after the JSR to
   the picture memory. A structure: address high, low, a byte with the
   count ( bit 7: down the screen, bit 6: one byte repeated ), the bytes;
   $4C: go on at the address that follows, and come back at $60; a byte
   from $80 on ends it. */
#define BIOS_STRUCT_MAX   2048   /* ( a structure that calls itself would never end ) */

static void Bios_VramStructWrite( struct BiosCpu *c )
{
  Bios_FetchPtr( c, c->s - 2 );

  for ( int nLeft = BIOS_STRUCT_MAX; ; --nLeft )
  {
    BYTE byHigh, byLen;

    c->x = Bios_Rd( 0x2002 );
    c->y = 0;
    c->a = Bios_Nz( c, Bios_Rd( Bios_Ptr( 0 ) ) );
    if ( ( c->a & 0x80 ) || nLeft == 0 )
      return;

    if ( c->a == 0x60 )
    {
      /* Back to the structure that called */
      Bios_Cmp( c, c->a, 0x60 );
      RAM[ 1 ] = Bios_Pull( c );
      RAM[ 0 ] = Bios_Pull( c );
      c->y = 2;
    }
    else
    if ( c->a == 0x4c )
    {
      Bios_Cmp( c, c->a, 0x4c );
      Bios_Push( c, RAM[ 0 ] );
      Bios_Push( c, RAM[ 1 ] );
      c->x = Bios_Rd( Bios_Ptr( 0 ) + 1 );
      RAM[ 1 ] = Bios_Rd( Bios_Ptr( 0 ) + 2 );
      RAM[ 0 ] = c->x;
      continue;
    }
    else
    {
      byHigh = c->a;
      Bios_Wr( 0x2006, byHigh );
      Bios_Wr( 0x2006, Bios_Rd( Bios_Ptr( 0 ) + 1 ) );
      byLen = Bios_Rd( Bios_Ptr( 0 ) + 2 );
      RAM[ 0xff ] = ( byLen & 0x80 ) ? ( RAM[ 0xff ] | 0x04 ) : ( ( RAM[ 0xff ] | 0x04 ) & 0xfb );
      Bios_Wr( 0x2000, RAM[ 0xff ] );
      c->x = byLen & 0x3f;
      c->y = 2;
      if ( byLen & 0x40 )
      {
        /* One byte, count times ( 0: 64 ) */
        c->y = 3;
        do
          Bios_Wr( 0x2007, Bios_Rd( Bios_Ptr( 0 ) + c->y ) );
        while ( --c->x & 0x3f );
      }
      else
        do
          Bios_Wr( 0x2007, Bios_Rd( Bios_Ptr( 0 ) + ++c->y ) );
        while ( --c->x & 0x3f );
      c->x = 0;
      Bios_PalEnd( c, byHigh );
    }

    /* On to what follows the bytes just used */
    Bios_SetC( c, 1 );
    RAM[ 0 ] = Bios_Adc( c, c->y, RAM[ 0 ] );
    RAM[ 1 ] = Bios_Adc( c, 0, RAM[ 1 ] );
  }
}

/* $E86A WriteVRAMBuffer: the strings a game put in the buffer at $0302
   ( address high, low, count, bytes; a byte from $80 on ends them ) to
   the picture memory, and the buffer empty */
static void Bios_WriteVramBuffer( struct BiosCpu *c )
{
  RAM[ 0xff ] &= 0xfb;
  Bios_Wr( 0x2000, RAM[ 0xff ] );
  c->x = Bios_Rd( 0x2002 );
  c->y = 0;

  for ( int nLeft = BIOS_STRUCT_MAX; ; --nLeft )
  {
    BYTE byHigh = RAM[ 0x302 + c->y ];

    if ( ( byHigh & 0x80 ) || nLeft == 0 )
    {
      RAM[ 0x302 ] = byHigh;
      RAM[ 0x301 ] = 0;
      c->a = Bios_Nz( c, 0 );
      return;
    }
    Bios_Wr( 0x2006, byHigh );
    ++c->y;
    Bios_Wr( 0x2006, RAM[ 0x302 + c->y ] );
    ++c->y;
    c->x = RAM[ 0x302 + c->y ];
    do
    {
      ++c->y;
      Bios_Wr( 0x2007, RAM[ 0x302 + c->y ] );
    }
    while ( --c->x );
    Bios_PalEnd( c, byHigh );
    ++c->y;
  }
}

/* $E8B3 ReadVRAMBuffer: Y times from $0300+X on: an address high and
   low, and the byte of the picture memory there put behind them */
static void Bios_ReadVramBuffer( struct BiosCpu *c )
{
  Bios_Rd( 0x2002 );
  do
  {
    Bios_Wr( 0x2006, RAM[ 0x300 + c->x++ ] );
    Bios_Wr( 0x2006, RAM[ 0x300 + c->x++ ] );
    Bios_Rd( 0x2007 );
    c->a = Bios_Rd( 0x2007 );
    RAM[ 0x300 + c->x++ ] = c->a;
  }
  while ( --c->y );
  Bios_Nz( c, 0 );
}

/* The next place in the buffer at $0302 for the two routines below. No
   room ( $0300 has the buffer's size ): the buffer as it was before, and
   0 returned: the routine ends with A = 1. */
static int Bios_BufferNext( struct BiosCpu *c )
{
  ++c->x;
  Bios_Cmp( c, c->x, RAM[ 0x300 ] );
  if ( c->x < RAM[ 0x300 ] )
    return 1;
  c->x = RAM[ 0x301 ];
  RAM[ 0x302 + c->x ] = 0xff;
  c->a = Bios_Nz( c, 1 );
  return 0;
}

/* $E8D2 PrepareVRAMString ( A, X: the picture memory address, Y: the
   count, the bytes at the pointer after the JSR ) and $E8E1
   PrepareVRAMStrings ( the first byte at the pointer: rows and bytes a
   row, the rows 32 apart ): into the buffer at $0302 */
static void Bios_PrepareVram( struct BiosCpu *c, int bRows )
{
  RAM[ 3 ] = c->a;
  RAM[ 2 ] = c->x;
  if ( !bRows )
    RAM[ 4 ] = c->y;
  Bios_FetchPtr( c, c->s - 2 );
  if ( bRows )
  {
    BYTE by = Bios_Rd( Bios_Ptr( 0 ) );
    c->y = 0;
    RAM[ 4 ] = by & 0x0f;
    for ( int n = 0; n < 4; ++n )
      by = Bios_Lsr( c, by );
    RAM[ 5 ] = by;
  }
  else
  {
    c->y = 0xff;
    RAM[ 5 ] = Bios_Nz( c, 1 );
  }

  c->x = RAM[ 0x301 ];
  do
  {
    RAM[ 0x302 + c->x ] = RAM[ 3 ];
    if ( !Bios_BufferNext( c ) )
      return;
    RAM[ 0x302 + c->x ] = RAM[ 2 ];
    if ( !Bios_BufferNext( c ) )
      return;
    RAM[ 6 ] = RAM[ 4 ];
    RAM[ 0x302 + c->x ] = RAM[ 4 ];
    do
    {
      if ( !Bios_BufferNext( c ) )
        return;
      ++c->y;
      RAM[ 0x302 + c->x ] = Bios_Rd( Bios_Ptr( 0 ) + c->y );
    }
    while ( --RAM[ 6 ] );
    if ( !Bios_BufferNext( c ) )
      return;
    RAM[ 0x301 ] = c->x;
    Bios_SetC( c, 0 );
    RAM[ 2 ] = Bios_Adc( c, 0x20, RAM[ 2 ] );
    RAM[ 3 ] = Bios_Adc( c, 0, RAM[ 3 ] );
  }
  while ( Bios_Nz( c, --RAM[ 5 ] ) );
  c->a = Bios_Nz( c, 0xff );
  RAM[ 0x302 + c->x ] = c->a;
}

static void Bios_PrepareVramString( struct BiosCpu *c )  { Bios_PrepareVram( c, 0 ); }
static void Bios_PrepareVramStrings( struct BiosCpu *c ) { Bios_PrepareVram( c, 1 ); }

/* $E94F GetVRAMBufferByte: the Y-th entry of three bytes from $0300+X
   on. If it has the address $00/$01: its byte in A, carry clear. If not:
   the address is put there ( for the next ReadVRAMBuffer ), carry set. */
static void Bios_GetVramBufferByte( struct BiosCpu *c )
{
  c->a = c->x - 3;
  do
  {
    Bios_SetC( c, 0 );
    c->a = Bios_Adc( c, c->a, 3 );
  }
  while ( --c->y );
  c->x = c->y = c->a;
  c->a = RAM[ 0x300 + c->x ];
  Bios_Cmp( c, c->a, RAM[ 0 ] );
  if ( c->a == RAM[ 0 ] )
  {
    ++c->x;
    c->a = RAM[ 0x300 + c->x ];
    Bios_Cmp( c, c->a, RAM[ 1 ] );
    if ( c->a == RAM[ 1 ] )
    {
      ++c->x;
      c->a = Bios_Nz( c, RAM[ 0x300 + c->x ] );
      Bios_SetC( c, 0 );
      return;
    }
  }
  RAM[ 0x300 + c->y ] = RAM[ 0 ];
  ++c->y;
  c->a = Bios_Nz( c, RAM[ 1 ] );
  RAM[ 0x300 + c->y ] = c->a;
  Bios_SetC( c, 1 );
}

/* $E97D Pixel2NamConv: the name table address ( $00 high, $01 low ) of
   the pixel at $03 across, $02 down */
static void Bios_Pixel2Nam( struct BiosCpu *c )
{
  RAM[ 0 ] = 0x20 | ( RAM[ 2 ] >> 6 );
  RAM[ 1 ] = (BYTE)( RAM[ 2 ] << 2 ) & 0xe0;
  Bios_SetC( c, RAM[ 3 ] & 0x04 );
  c->a = Bios_Nz( c, ( RAM[ 3 ] >> 3 ) | RAM[ 1 ] );
  RAM[ 1 ] = c->a;
}

/* $E997 Nam2PixelConv: and back */
static void Bios_Nam2Pixel( struct BiosCpu *c )
{
  RAM[ 3 ] = (BYTE)( RAM[ 1 ] << 3 );
  Bios_SetC( c, RAM[ 1 ] & 0x02 );
  c->a = Bios_Nz( c, (BYTE)( ( RAM[ 0 ] << 6 ) | ( RAM[ 1 ] >> 2 ) ) & 0xf8 );
  RAM[ 2 ] = c->a;
}

/* $E9B1 Random: the Y bytes in the zero page from X on are a shift
   register; bit 1 of its first two bytes, different or not, goes in at
   the top */
static void Bios_Random( struct BiosCpu *c )
{
  RAM[ 0 ] = RAM[ c->x ] & 2;
  c->a = ( RAM[ (BYTE)( c->x + 1 ) ] & 2 ) ^ RAM[ 0 ];
  Bios_SetC( c, c->a );
  do
  {
    RAM[ c->x ] = Bios_Ror( c, RAM[ c->x ] );
    ++c->x;
  }
  while ( --c->y );
  Bios_Nz( c, 0 );
}

/* $E9C8 SpriteDMA: the sprites from $0200 */
static void Bios_SpriteDma( struct BiosCpu *c )
{
  Bios_Wr( 0x2003, 0 );
  c->a = Bios_Nz( c, 2 );
  Bios_Wr( 0x4014, 2 );
}

/* $E9D3 CounterLogic: the counters of a game in the zero page. The one
   at X counts 9 to 0 again and again; each time it wraps, those up to Y
   are counted down too, otherwise only those up to A; none below 0. */
static void Bios_CounterLogic( struct BiosCpu *c )
{
  RAM[ 0 ] = c->x;
  if ( --RAM[ c->x ] & 0x80 )
  {
    RAM[ c->x ] = 9;
    c->a = c->y;
  }
  c->x = c->a;
  do
  {
    c->a = RAM[ c->x ];
    if ( c->a )
      --RAM[ c->x ];
    --c->x;
  }
  while ( c->x != RAM[ 0 ] );
  Bios_Cmp( c, c->x, RAM[ 0 ] );
}

/*===================================================================*/
/*  The pads                                                         */
/*===================================================================*/

/* $E9EB ReadPads: both pads' eight buttons to $F5 and $F6, what the
   expansion port has for them to $00 and $01 */
static void Bios_ReadPads( struct BiosCpu *c )
{
  Bios_Wr( 0x4016, RAM[ 0xfb ] + 1 );
  Bios_Wr( 0x4016, RAM[ 0xfb ] );
  for ( int n = 0; n < 8; ++n )
  {
    BYTE by = Bios_Rd( 0x4016 );
    RAM[ 0xf5 ] = (BYTE)( ( RAM[ 0xf5 ] << 1 ) | ( by & 1 ) );
    RAM[ 0x00 ] = (BYTE)( ( RAM[ 0x00 ] << 1 ) | ( ( by >> 1 ) & 1 ) );
    by = Bios_Rd( 0x4017 );
    RAM[ 0xf6 ] = (BYTE)( ( RAM[ 0xf6 ] << 1 ) | ( by & 1 ) );
    Bios_SetC( c, RAM[ 0x01 ] & 0x80 );
    RAM[ 0x01 ] = (BYTE)( ( RAM[ 0x01 ] << 1 ) | ( ( by >> 1 ) & 1 ) );
    c->a = by >> 2;
  }
  c->x = Bios_Nz( c, 0 );
}

/* $EA0D OrPads: the expansion port's pads count as the built in ones */
static void Bios_OrPads( struct BiosCpu *c )
{
  RAM[ 0xf5 ] |= RAM[ 0x00 ];
  c->a = Bios_Nz( c, RAM[ 0x01 ] | RAM[ 0xf6 ] );
  RAM[ 0xf6 ] = c->a;
}

/* The buttons newly down to $F5.., what is held to byHeld.. */
static void Bios_PadsDown( struct BiosCpu *c, int nPads, BYTE byHeld )
{
  for ( int n = nPads - 1; n >= 0; --n )
  {
    c->y = RAM[ 0xf5 + n ];
    c->a = ( c->y ^ RAM[ byHeld + n ] ) & c->y;
    RAM[ 0xf5 + n ] = c->a;
    RAM[ byHeld + n ] = c->y;
  }
  c->x = Bios_Nz( c, 0xff );
}

/* The pads read until two readings agree ( the sound chip's sample
   channel could disturb one on the machine itself ) */
#define BIOS_PAD_TRIES   32

static void Bios_PadsVerify( struct BiosCpu *c, int bOr )
{
  for ( int nLeft = BIOS_PAD_TRIES; nLeft; --nLeft )
  {
    BYTE by1 = RAM[ 0xf5 ], by2 = RAM[ 0xf6 ];
    Bios_ReadPads( c );
    if ( bOr )
      Bios_OrPads( c );
    Bios_Cmp( c, by1, RAM[ 0xf5 ] );
    if ( by2 == RAM[ 0xf6 ] && by1 == RAM[ 0xf5 ] )
      break;
  }
}

/* $EA1A ReadDownPads, $EA1F ReadOrDownPads, $EA36 ReadDownVerifyPads,
   $EA4C ReadOrDownVerifyPads, $EA68 ReadDownExpPads */
static void Bios_ReadDownPads( struct BiosCpu *c )
{
  Bios_ReadPads( c );
  Bios_PadsDown( c, 2, 0xf7 );
}

static void Bios_ReadOrDownPads( struct BiosCpu *c )
{
  Bios_ReadPads( c );
  Bios_OrPads( c );
  Bios_PadsDown( c, 2, 0xf7 );
}

static void Bios_ReadDownVerifyPads( struct BiosCpu *c )
{
  Bios_ReadPads( c );
  Bios_PadsVerify( c, 0 );
  Bios_PadsDown( c, 2, 0xf7 );
}

static void Bios_ReadOrDownVerifyPads( struct BiosCpu *c )
{
  Bios_ReadPads( c );
  Bios_OrPads( c );
  Bios_PadsVerify( c, 1 );
  Bios_PadsDown( c, 2, 0xf7 );
}

static void Bios_ReadDownExpPads( struct BiosCpu *c )
{
  Bios_ReadPads( c );
  RAM[ 0xf7 ] = RAM[ 0x00 ];
  RAM[ 0xf8 ] = RAM[ 0x01 ];
  Bios_PadsDown( c, 4, 0xf1 );
}

/* $EB13 ReadKeyboard: the nine rows of the keyboard at the expansion
   port to $00-$08, A = $FF; A = 0 if there is none ( the first row's
   first half reads as nothing ) */
static void Bios_ReadKeyboard( struct BiosCpu *c )
{
  RAM[ 0xfb ] &= 0xf8;
  Bios_Wr( 0x4016, RAM[ 0xfb ] | 0x05 );
  for ( c->x = 8; !( c->x & 0x80 ); --c->x )
  {
    BYTE by;

    Bios_Wr( 0x4016, RAM[ 0xfb ] | 0x04 );
    c->y = RAM[ 0xfb ];
    by = Bios_Rd( 0x4017 );
    Bios_SetC( c, by & 1 );
    c->a = Bios_Nz( c, ( by >> 1 ) & 0x0f );
    if ( c->a == 0 )
    {
      Bios_Wr( 0x4016, c->y );
      return;
    }
    RAM[ c->x ] = c->a;
    Bios_Wr( 0x4016, RAM[ 0xfb ] | 0x06 );
    c->y = 0;
    by = Bios_Rd( 0x4017 );
    Bios_SetC( c, by & 0x20 );
    RAM[ c->x ] = ( (BYTE)( by << 3 ) & 0xf0 ) | RAM[ c->x ];
    RAM[ c->x ] ^= 0xff;
  }
  c->y = RAM[ 0xfb ];
  c->a = Bios_Nz( c, 0xff );
  Bios_Wr( 0x4016, c->y );
}

/*===================================================================*/
/*  Filling and the rest                                             */
/*===================================================================*/

/* $EA84 VRAMFill: A below $20: Y times 256 bytes of X from the picture
   memory address A * 256 on ( the patterns ). From $20 on: the name table
   there filled with X and its attributes with Y. */
static void Bios_VramFill( struct BiosCpu *c )
{
  unsigned nCount;

  RAM[ 0 ] = c->a;
  RAM[ 1 ] = c->x;
  RAM[ 2 ] = c->y;
  Bios_Rd( 0x2002 );
  RAM[ 0xff ] &= 0xfb;
  Bios_Wr( 0x2000, RAM[ 0xff ] );
  Bios_Wr( 0x2006, RAM[ 0 ] );
  Bios_Wr( 0x2006, 0 );
  nCount = ( RAM[ 0 ] >= 0x20 ) ? 4 : RAM[ 2 ] ? RAM[ 2 ] : 256;
  for ( nCount *= 256; nCount; --nCount )
    Bios_Wr( 0x2007, RAM[ 1 ] );
  c->y = RAM[ 2 ];
  c->a = RAM[ 0 ];
  Bios_Cmp( c, c->a, 0x20 );
  if ( c->a >= 0x20 )
  {
    c->a = Bios_Adc( c, c->a, 2 );
    Bios_Wr( 0x2006, c->a );
    c->a = 0xc0;
    Bios_Wr( 0x2006, 0xc0 );
    for ( int n = 0; n < 0x40; ++n )
      Bios_Wr( 0x2007, c->y );
  }
  c->x = Bios_Nz( c, RAM[ 1 ] );
}

/* $EAD2 MemFill: the pages X to Y of memory filled with A, the last one
   first, each from its top down after its first byte */
static void Bios_MemFill( struct BiosCpu *c )
{
  RAM[ 1 ] = c->y;
  Bios_SetC( c, 0 );
  c->x = Bios_Adc( c, c->x, (BYTE)~RAM[ 1 ] );
  c->y = 0;
  RAM[ 0 ] = 0;
  do
  {
    do
    {
      Bios_Wr( Bios_Ptr( 0 ) + c->y, c->a );
      --c->y;
    }
    while ( c->y );
    --RAM[ 1 ];
    ++c->x;
  }
  while ( c->x );
  Bios_Nz( c, 0 );
}

/* $EAEA SetScroll: the scroll from $FD and $FC, $2000 from $FF */
static void Bios_SetScroll( struct BiosCpu *c )
{
  Bios_Rd( 0x2002 );
  Bios_Wr( 0x2005, RAM[ 0xfd ] );
  Bios_Wr( 0x2005, RAM[ 0xfc ] );
  c->a = Bios_Nz( c, RAM[ 0xff ] );
  Bios_Wr( 0x2000, c->a );
}

/* $EAFD JumpEngine: on to the A-th address of the table that follows the
   JSR; the JSR's return address is gone */
static void Bios_JumpEngine( struct BiosCpu *c )
{
  unsigned wTable;

  c->y = Bios_Asl( c, c->a ) + 1;
  RAM[ 0 ] = Bios_Pull( c );
  RAM[ 1 ] = Bios_Pull( c );
  wTable = Bios_Ptr( 0 );
  c->x = Bios_Rd( wTable + c->y );
  ++c->y;
  c->a = Bios_Nz( c, Bios_Rd( wTable + c->y ) );
  RAM[ 1 ] = c->a;
  RAM[ 0 ] = c->x;
  Bios_Goto( c, Bios_Ptr( 0 ) );
}

/* Eight bytes of pattern data for Bios_LoadTileset(): from memory to the
   picture memory or back, or eight times one byte */
static void Bios_TilePlane( struct BiosCpu *c, int bFill )
{
  for ( int n = 0; n < 8; ++n )
  {
    if ( bFill )
    {
      if ( c->p & FLAG_C )
        Bios_Rd( 0x2007 );
      else
        Bios_Wr( 0x2007, RAM[ 3 ] );
    }
    else
    {
      if ( c->p & FLAG_C )
        Bios_Wr( Bios_Ptr( 0 ) + c->y, Bios_Rd( 0x2007 ) );
      else
        Bios_Wr( 0x2007, Bios_Rd( Bios_Ptr( 0 ) + c->y ) );
      ++c->y;
    }
  }
}

/* $EBAF LoadTileset: X tiles between memory ( the pointer after the JSR )
   and the pattern tables at Y * 256 + ( A & $F0 ). The low bits of A: bit
   0 the byte for a plane that is not in memory ( 0 or $FF ), bit 1 from
   the picture memory to memory, bits 2 and 3: 0 both planes in memory, 1
   only the first, 2 only the second, 3 one for both ( the first turned
   over by bit 0 ) */
static void Bios_LoadTileset( struct BiosCpu *c )
{
  BYTE byMode, byStep;

  RAM[ 4 ] = c->a;
  RAM[ 2 ] = c->x;
  RAM[ 3 ] = c->y;
  Bios_FetchPtr( c, c->s - 2 );
  Bios_Rd( 0x2002 );
  RAM[ 0xff ] &= 0xfb;
  Bios_Wr( 0x2000, RAM[ 0xff ] );
  Bios_Wr( 0x2006, RAM[ 3 ] );
  Bios_Wr( 0x2006, RAM[ 4 ] & 0xf0 );
  RAM[ 3 ] = ( RAM[ 4 ] & 1 ) ? 0xff : 0x00;
  Bios_SetC( c, RAM[ 4 ] & 2 );
  if ( RAM[ 4 ] & 2 )
    c->x = Bios_Rd( 0x2007 );
  byMode = ( RAM[ 4 ] >> 2 ) & 3;

  do
  {
    c->y = 0;
    byStep = 8;
    switch ( byMode )
    {
      case 0:
        Bios_TilePlane( c, 0 );
        Bios_TilePlane( c, 0 );
        byStep = 16;
        break;
      case 1:
        Bios_TilePlane( c, 0 );
        Bios_TilePlane( c, 1 );
        break;
      case 2:
        Bios_TilePlane( c, 1 );
        Bios_TilePlane( c, 0 );
        break;
      case 3:
        for ( int n = 0; n < 8; ++n )
          Bios_Wr( 0x2007, RAM[ 3 ] ^ Bios_Rd( Bios_Ptr( 0 ) + n ) );
        Bios_TilePlane( c, 0 );
        break;
    }
    /* ( the flags are kept over this addition ) */
    {
      unsigned wPtr = Bios_Ptr( 0 ) + byStep;
      RAM[ 0 ] = (BYTE)wPtr;
      RAM[ 1 ] = (BYTE)( wPtr >> 8 );
    }
  }
  while ( --RAM[ 2 ] );
  c->a = RAM[ 1 ];
  c->x = c->y = 0;
  Bios_Nz( c, 0 );
}

/* BIT: N and V from the memory's byte, Z from what it has in common with A */
static void Bios_Bit( struct BiosCpu *c, BYTE byMem )
{
  c->p = ( c->p & ~( FLAG_N | FLAG_V | FLAG_Z ) ) | ( byMem & ( FLAG_N | FLAG_V ) ) | ( ( c->a & byMem ) ? 0 : FLAG_Z );
}

/*
 *  $EC22: an object of several sprites put into the sprite buffer at
 *  $0200. The pointer $00 has its description:
 *    0  0: shown, bit 7: hidden ( down at line $F4 ), else: nothing done
 *    1  the line, 3 the column of its top left corner
 *    5  the number of the picture: this times the object's sprites is
 *       added to
 *    6, 7  ( high, low ) where its tile numbers are; high 0: the tiles are
 *       counted up from low instead
 *    8  bit 0: upside down, bit 4: mirrored; 9: the sprites' other
 *       attribute bits ( of $23 )
 *    10 sprites down ( high four bits ) and across ( low four bits )
 *    11 where in the buffer
 *  The sprites go down the columns; the tiles are numbered along the
 *  rows, from the other end when the object is turned. $02 to $0C are
 *  used.
 */
static void Bios_UploadObject( struct BiosCpu *c )
{
  unsigned wObj = Bios_Ptr( 0 );
  BYTE by;

  c->y = 0x0b;
  RAM[ 2 ] = Bios_Rd( wObj + 0x0b );
  RAM[ 3 ] = 2;
  c->y = 0x0a;
  by = Bios_Rd( wObj + 0x0a );
  c->a = by;
  for ( int n = 0; n < 4; ++n )
    c->a = Bios_Lsr( c, c->a );
  if ( c->a == 0 )
    return;
  RAM[ 4 ] = RAM[ 0x0c ] = c->a;
  c->a = Bios_Nz( c, by & 0x0f );
  if ( c->a == 0 )
    return;
  RAM[ 5 ] = c->a;
  c->y = 1;
  c->x = c->a = Bios_Rd( wObj + 1 );
  c->y = 0;
  c->a = Bios_Nz( c, Bios_Rd( wObj ) );
  if ( c->a )
  {
    if ( !( c->a & 0x80 ) )
      return;
    c->x = Bios_Nz( c, 0xf4 );
  }
  RAM[ 8 ] = c->x;

  c->y = 8;
  c->a = Bios_Lsr( c, Bios_Rd( wObj + 8 ) );
  c->a = Bios_Nz( c, c->a & 0x08 );
  if ( c->a )
    c->a = 0x80;
  c->a = Bios_Ror( c, c->a );
  RAM[ 9 ] = c->a;
  c->y = 9;
  c->a = ( Bios_Rd( wObj + 9 ) & 0x23 ) | RAM[ 9 ];
  RAM[ 9 ] = c->a;
  c->y = 3;
  RAM[ 0x0a ] = Bios_Rd( wObj + 3 );
  RAM[ 7 ] = RAM[ 5 ];
  c->y = 0;
  RAM[ 0x0b ] = 0;

  /* The lines, the attributes and the columns */
  do
  {
    RAM[ 6 ] = RAM[ 4 ];
    c->x = RAM[ 8 ];
    do
    {
      c->a = c->x;
      Bios_Wr( Bios_Ptr( 2 ) + c->y, c->a );
      Bios_Cmp( c, c->a, 0xf4 );
      if ( c->a != 0xf4 )
      {
        Bios_SetC( c, 0 );
        c->a = Bios_Adc( c, c->a, 8 );
        c->x = c->a;
      }
      c->y += 2;
      c->a = RAM[ 9 ];
      Bios_Wr( Bios_Ptr( 2 ) + c->y, c->a );
      ++c->y;
      c->a = RAM[ 0x0a ];
      Bios_Wr( Bios_Ptr( 2 ) + c->y, c->a );
      ++c->y;
      ++RAM[ 0x0b ];
      Bios_Nz( c, --RAM[ 6 ] );
    }
    while ( RAM[ 6 ] );
    Bios_SetC( c, 0 );
    c->a = Bios_Adc( c, RAM[ 0x0a ], 8 );
    RAM[ 0x0a ] = c->a;
    Bios_Nz( c, --RAM[ 7 ] );
  }
  while ( RAM[ 7 ] );

  /* Where this picture's tile numbers are */
  c->y = 7;
  RAM[ 7 ] = Bios_Rd( wObj + 7 );
  c->y = 6;
  RAM[ 8 ] = Bios_Rd( wObj + 6 );
  RAM[ 0x0a ] = 0;
  c->x = RAM[ 0x0b ];
  c->y = 5;
  do
  {
    Bios_SetC( c, 0 );
    RAM[ 7 ] = Bios_Adc( c, Bios_Rd( wObj + 5 ), RAM[ 7 ] );
    c->a = Bios_Adc( c, 0, RAM[ 8 ] );
    RAM[ 8 ] = c->a;
    Bios_Nz( c, --c->x );
  }
  while ( c->x );
  Bios_Nz( c, ++RAM[ 2 ] );
  c->y = 0;
  c->a = Bios_Nz( c, RAM[ 8 ] );
  if ( c->a == 0 )
  {
    Bios_Nz( c, --RAM[ 0x0a ] );
    c->y = Bios_Nz( c, RAM[ 7 ] );
  }

  /* The tiles */
  Bios_Bit( c, RAM[ 9 ] );
#define BIOS_OBJ_TILE() \
  { \
    c->a = Bios_Nz( c, Bios_Rd( Bios_Ptr( 7 ) + c->y ) ); \
    Bios_Bit( c, RAM[ 0x0a ] ); \
    if ( RAM[ 0x0a ] & 0x80 ) \
      c->a = Bios_Nz( c, c->y ); \
    Bios_Wr( Bios_Ptr( 2 ), c->a ); \
  }
#define BIOS_OBJ_NEXT() \
  { \
    Bios_SetC( c, 0 ); \
    c->a = Bios_Adc( c, 4, RAM[ 2 ] ); \
    RAM[ 2 ] = c->a; \
  }
  if ( c->p & FLAG_V )
  {
    /* Mirrored: from the last tile back, if it is upside down too */
    Bios_SetC( c, 0 );
    c->a = Bios_Adc( c, c->y, RAM[ 0x0b ] );
    c->y = c->a;
    Bios_Nz( c, --c->y );
    Bios_Bit( c, RAM[ 9 ] );
    if ( !( c->p & FLAG_N ) )
    {
      c->a = Bios_Nz( c, 0xff ^ RAM[ 0x0c ] );
      RAM[ 0x0c ] = c->a;
      Bios_Nz( c, ++RAM[ 0x0c ] );
      goto rows;
    }
  }
  else
  if ( c->p & FLAG_N )
    goto rows;

  /* One after the other, forwards or ( upside down and mirrored ) back */
  do
  {
    BIOS_OBJ_TILE()
    Bios_Nz( c, --c->y );
    Bios_Bit( c, RAM[ 9 ] );
    if ( !( c->p & FLAG_N ) )
    {
      ++c->y;
      Bios_Nz( c, ++c->y );
    }
    BIOS_OBJ_NEXT()
    Bios_Nz( c, --RAM[ 0x0b ] );
  }
  while ( RAM[ 0x0b ] );
  return;

  /* A column at a time, each from its other end */
rows:
  do
  {
    Bios_SetC( c, 0 );
    c->a = Bios_Adc( c, c->y, RAM[ 0x0c ] );
    c->y = c->a;
    c->a = Bios_Nz( c, RAM[ 4 ] );
    RAM[ 6 ] = c->a;
    do
    {
      Bios_Nz( c, --c->y );
      Bios_Bit( c, RAM[ 9 ] );
      if ( !( c->p & FLAG_N ) )
      {
        ++c->y;
        Bios_Nz( c, ++c->y );
      }
      BIOS_OBJ_TILE()
      BIOS_OBJ_NEXT()
      Bios_Nz( c, --RAM[ 6 ] );
    }
    while ( RAM[ 6 ] );
    Bios_SetC( c, 0 );
    c->a = Bios_Adc( c, c->y, RAM[ 0x0c ] );
    c->y = c->a;
    Bios_Nz( c, --RAM[ 5 ] );
  }
  while ( RAM[ 5 ] );
#undef BIOS_OBJ_TILE
#undef BIOS_OBJ_NEXT
}

/*===================================================================*/
/*  The disk                                                         */
/*===================================================================*/

/*
 *  The routines below move the head themselves and at once. While they
 *  have it ( Map20_Native ), time does not move it; a game that goes on
 *  with the drive's registers itself gets it back at its first write to
 *  $4025. Each returns 0 or the error's number, as the game gets it in A.
 */

/* The motor off, the error's number ( 0: none ) in A and X, interrupts
   allowed again: how every disk routine ends */
static void Bios_DiskEnd( struct BiosCpu *c, BYTE byErr )
{
  RAM[ 0xfa ] = ( RAM[ 0xfa ] & 0x09 ) | 0x26;
  Bios_Wr( 0x4025, RAM[ 0xfa ] );
  c->a = c->x = Bios_Nz( c, byErr );
  c->p &= ~FLAG_I;
}

/* An error in a routine a game called itself: back to the stack as $04
   has it ( the place a game's loader kept there, as the BIOS' own
   routines do ), and from there with the error */
static void Bios_Fail( struct BiosCpu *c, BYTE byErr )
{
  c->s = RAM[ 4 ];
  Bios_DiskEnd( c, byErr );
}

/* $E7A3 XferByte: a byte from the disk in A and X, or A to the disk. The
   BIOS waits for the drive's interrupt here, and its handler returns
   past the waiting. */
static void Bios_Xfer( struct BiosCpu *c )
{
  BYTE byData = 0;

  Map20_Native = 1;
  if ( Map20_Ctrl & 0x04 )
  {
    if ( !Map20_GapEnd )
    {
      /* On to the next block's first byte */
      if ( Map20_BlkLen && Map20_Pos > 0 )
        Map20_NextBlock();
      if ( Map20_BlkLen )
        Map20_Pos = 0;
      Map20_GapEnd = 1;
    }
    byData = Map20_HeadByte();
    Map20_RdData = byData;
  }
  else
  {
    if ( Map20_WrState == 1 )
    {
      if ( c->a == 0x80 )
        Map20_WrState = 2;
    }
    else
    if ( Map20_WrState == 2 )
      Map20_WriteByte( c->a );
    byData = Map20_RdData;
    Bios_Wr( 0x4024, c->a );
  }
  Map20_WrData = c->a;
  Map20_Flags &= ~FDS_F_BYTE;
  c->a = c->x = Bios_Nz( c, byData );
  c->p |= FLAG_V | FLAG_I;
}

/* $E794 Xfer1stByte: the same with the interrupt switched on first */
static void Bios_Xfer1st( struct BiosCpu *c )
{
  RAM[ 0x101 ] = 0x40;
  RAM[ 0xfa ] |= 0x80;
  Bios_Wr( 0x4025, RAM[ 0xfa ] );
  Bios_Xfer( c );
}

/* $E7AD: the file size at $0C/$0D one less; 0 when it was 0 */
static int Bios_DecSize( struct BiosCpu *c )
{
  Bios_SetC( c, 1 );
  RAM[ 0x0c ] = Bios_Adc( c, RAM[ 0x0c ], 0xfe );
  c->a = Bios_Adc( c, RAM[ 0x0d ], 0xff );
  RAM[ 0x0d ] = c->a;
  return c->p & FLAG_C;
}

/* $E7A7: the address at $0A/$0B one on, then the above */
static int Bios_IncDec( struct BiosCpu *c )
{
  if ( ++RAM[ 0x0a ] == 0 )
    ++RAM[ 0x0b ];
  return Bios_DecSize( c );
}

/* $E74C: back to reading with no interrupt; error 1 if the disk is gone */
static int Bios_BlockTail( struct BiosCpu *c )
{
  RAM[ 0xfa ] = ( RAM[ 0xfa ] & 0x2f ) | 0x04;
  Bios_Wr( 0x4025, RAM[ 0xfa ] );
  c->x = 1;
  c->a = Bios_Lsr( c, Bios_Rd( 0x4032 ) );
  return ( c->p & FLAG_C ) ? 1 : 0;
}

/* $E706 EndOfBlockRead: the two CRC bytes. Error $28: the head was at
   its end before the block was. ( $27, a wrong CRC, cannot be: a .fds
   file has none. ) */
static int Bios_EndOfBlockRead( struct BiosCpu *c )
{
  Bios_Xfer( c );
  c->x = 0x28;
  c->a = Bios_Nz( c, Bios_Rd( 0x4030 ) & 0x40 );
  if ( c->a )
    return 0x28;
  RAM[ 0xfa ] |= 0x10;
  Bios_Wr( 0x4025, RAM[ 0xfa ] );
  Bios_Xfer( c );
  Bios_Rd( 0x4030 );
  return Bios_BlockTail( c );
}

/* $E729 EndOfBlkWrite: the CRC written. Error $29: no room on the side
   for the block, $30: the drive stopped. */
static int Bios_EndOfBlockWrite( struct BiosCpu *c )
{
  /* ( The byte this transfer gives the drive is not written: the CRC is,
       in its place ) */
  Bios_Wr( 0x4024, c->a );
  c->a = c->x = Bios_Nz( c, Map20_RdData );
  c->p |= FLAG_V | FLAG_I;
  c->x = 0x29;
  c->a = Bios_Nz( c, Bios_Rd( 0x4030 ) & 0x40 );
  if ( c->a )
    return 0x29;
  RAM[ 0xfa ] |= 0x10;
  Bios_Wr( 0x4025, RAM[ 0xfa ] );
  c->x = 0x30;
  c->a = Bios_Nz( c, Bios_Rd( 0x4032 ) & 0x02 );
  if ( c->a )
    return 0x30;
  return Bios_BlockTail( c );
}

/* $E68F CheckBlockType: on to the next block, which has to be of the
   kind in A. Error $21 + A if not. */
static int Bios_CheckBlockType( struct BiosCpu *c, BYTE byType )
{
  RAM[ 7 ] = byType;
  Bios_SetC( c, 0 );
  c->y = Bios_Adc( c, byType, 0x21 );
  RAM[ 0xfa ] |= 0x40;
  Bios_Wr( 0x4025, RAM[ 0xfa ] );
  Bios_Xfer1st( c );
  c->x = c->y;
  Bios_Cmp( c, c->a, RAM[ 7 ] );
  return ( c->a == RAM[ 7 ] ) ? 0 : c->x;
}

/* $E6B0 WriteBlockType: a new block of the kind in A begun where the head
   is: gap, the mark, the kind */
static void Bios_WriteBlockType( struct BiosCpu *c, BYTE byType )
{
  RAM[ 7 ] = byType;
  c->a = RAM[ 0xfa ] & 0x2b;
  Bios_Wr( 0x4025, c->a );
  c->y = 0;
  Bios_Wr( 0x4024, 0 );
  RAM[ 0xfa ] = c->a | 0x40;
  Bios_Wr( 0x4025, RAM[ 0xfa ] );
  c->a = 0x80;
  Bios_Xfer1st( c );
  c->a = RAM[ 7 ];
  Bios_Xfer( c );
}

/* $E685: the motor off; $EE17: on, from the side's start */
static void Bios_MotorStop( struct BiosCpu *c )
{
  c->a = Bios_Nz( c, ( RAM[ 0xfa ] & 0x08 ) | 0x26 );
  Bios_Wr( 0x4025, c->a );
}

static void Bios_MotorStart( struct BiosCpu *c )
{
  Bios_Wr( 0x4025, c->a | 0x01 );
  c->a = Bios_Nz( c, ( c->a | 0x01 ) & 0xfd );
  RAM[ 0xfa ] = c->a;
  Bios_Wr( 0x4025, c->a );
}

/* $E64D: the drive started and the head at the side's start. Error 2: no
   power, 1: no disk. */
static int Bios_WaitReady( struct BiosCpu *c )
{
  BYTE by;

  Bios_MotorStop( c );
  Bios_MotorStart( c );
  c->y = 0;
  RAM[ 0xf9 ] |= 0x80;
  Bios_Wr( 0x4026, RAM[ 0xf9 ] );
  c->x = 2;
  c->a = Bios_Rol( c, RAM[ 0xf9 ] ^ Bios_Rd( 0x4033 ) );
  if ( c->p & FLAG_C )
    return 2;
  Bios_MotorStop( c );
  Bios_MotorStart( c );
  c->x = 1;
  by = Bios_Rd( 0x4032 );
  c->a = Bios_Lsr( c, by );
  if ( c->p & FLAG_C )
    return 1;
  Map20_HeadStart();
  Map20_Native = 1;
  c->a = Bios_Lsr( c, Bios_Rd( 0x4032 ) >> 1 );
  return 0;
}

/* $E6E3 StartXfer: the drive started and the first block's
   "*NINTENDO-HVC*" read. Error $21 or $22: this is no such disk. */
static int Bios_StartXfer( struct BiosCpu *c )
{
  static const char szMark[] = "*NINTENDO-HVC*";
  int nErr = Bios_WaitReady( c );

  if ( !nErr )
    nErr = Bios_CheckBlockType( c, 1 );
  for ( int n = 0; n < 14 && !nErr; ++n )
  {
    c->y = (BYTE)( 13 - n );
    Bios_Xfer( c );
    c->x = 0x21;
    Bios_Cmp( c, c->a, (BYTE)szMark[ n ] );
    if ( c->a != (BYTE)szMark[ n ] )
      nErr = 0x21;
  }
  if ( !nErr )
    c->y = Bios_Nz( c, 0xff );
  return nErr;
}

/* $E445 CheckDiskHeader: the disk's ten bytes that say which disk and
   side it is against the ten at the pointer $00 ( $FF there: any ).
   Errors 4 to 9 and $10 name the byte that differs. The byte that says
   which files are loaded at power on goes to $08. */
static int Bios_CheckDiskHeaderOnce( struct BiosCpu *c )
{
  int nErr = Bios_StartXfer( c );

  if ( nErr )
    return nErr;
  RAM[ 8 ] = 4;
  for ( c->y = 0; c->y != 10; )
  {
    BYTE byWant = Bios_Rd( Bios_Ptr( 0 ) + c->y );

    Bios_Xfer( c );
    Bios_Cmp( c, c->a, byWant );
    if ( c->a != byWant )
    {
      c->x = ( RAM[ 8 ] == 0x0a ) ? 0x10 : RAM[ 8 ];
      c->a = byWant;
      Bios_Cmp( c, c->a, 0xff );
      if ( byWant != 0xff )
        return c->x;
    }
    ++c->y;
    if ( c->y == 1 || c->y >= 5 )
      ++RAM[ 8 ];
  }
  Bios_Xfer( c );
  RAM[ 8 ] = c->a;
  for ( int n = 0; n < 30; ++n )
    Bios_Xfer( c );
  c->y = 0;
  return Bios_EndOfBlockRead( c );
}

/* The game asked for a disk and side that is not the one in the drive.
   If exactly one other side of the .fds file is what it asked for ( the
   ten bytes at wWant, $FF: any ), that side is put in: the game's player
   would do nothing else. Returns 1 if a side was put in. */
static int Bios_OtherSide( unsigned wWant )
{
  BYTE abyWant[ 10 ];
  int nFound = -1;

  if ( !Map20_AutoSide )
    return 0;
  for ( int n = 0; n < 10; ++n )
  {
    unsigned wAt = ( wWant + n ) & 0xffff;

    if ( wAt >= 0x2000 && wAt < 0x6000 )
      return 0;                           /* ( no memory: nothing to go by ) */
    abyWant[ n ] = Bios_Rd( wAt );
  }
  for ( int nSide = 0; nSide < NesDisk_Sides(); ++nSide )
  {
    const BYTE *pby = NesDisk_Data( nSide );
    int n = 0;

    if ( nSide == Map20_Side || pby[ 0 ] != 1 )
      continue;
    while ( n < 10 && ( abyWant[ n ] == 0xff || abyWant[ n ] == pby[ 15 + n ] ) )
      ++n;
    if ( n < 10 )
      continue;
    if ( nFound >= 0 )
      return 0;                           /* ( more than one: not this code's to choose ) */
    nFound = nSide;
  }
  if ( nFound < 0 )
    return 0;
  Map20_Change = 0;
  Map20_SetSide( (BYTE)nFound );
  return 1;
}

static int Bios_CheckDiskHeader( struct BiosCpu *c )
{
  int nErr = Bios_CheckDiskHeaderOnce( c );

  if ( nErr >= 4 && nErr <= 0x10 && Bios_OtherSide( Bios_Ptr( 0 ) ) )
    nErr = Bios_CheckDiskHeaderOnce( c );
  return nErr;
}

/* $E484 GetNumFiles: the number of files on the side to $06 */
static int Bios_GetNumFiles( struct BiosCpu *c )
{
  int nErr = Bios_CheckBlockType( c, 2 );

  if ( nErr )
    return nErr;
  Bios_Xfer( c );
  RAM[ 6 ] = c->a;
  return Bios_EndOfBlockRead( c );
}

/* $E492 SetNumFiles: A written as the number of files */
static int Bios_SetNumFiles( struct BiosCpu *c, BYTE byCount )
{
  Bios_WriteBlockType( c, 2 );
  c->a = byCount;
  Bios_Xfer( c );
  return Bios_EndOfBlockWrite( c );
}

/* $E4A0 FileMatchTest: with the head at a file's header: is its ID in
   the list at the pointer $02 ( up to 20, $FF ends it )? If the list
   starts with $FF, the files up to the ID in $08 are meant. $09 = 0 and
   $0E one more if so, $09 = $FF if not. */
static void Bios_FileMatchTest( struct BiosCpu *c )
{
  int bMatch;

  Bios_Xfer( c );
  Bios_Xfer( c );
  for ( int n = 0; n < 8; ++n )     /* the name */
    if ( Map20_Ready )
      Map20_RdData = Map20_HeadByte();
  RAM[ 0x101 ] = 0;
  c->p &= ~FLAG_I;

  c->y = 0;
  c->a = Bios_Rd( Bios_Ptr( 2 ) );
  Bios_Cmp( c, c->a, 0xff );
  if ( c->a == 0xff )
  {
    Bios_Cmp( c, c->x, RAM[ 8 ] );
    bMatch = c->x <= RAM[ 8 ];
  }
  else
    for ( ; ; )
    {
      BYTE by = Bios_Rd( Bios_Ptr( 2 ) + c->y );
      Bios_Cmp( c, c->x, by );
      bMatch = ( c->x == by );
      if ( bMatch )
        break;
      ++c->y;
      Bios_Cmp( c, c->y, 0x14 );
      if ( c->y == 0x14 )
        break;
      by = Bios_Rd( Bios_Ptr( 2 ) + c->y );
      Bios_Cmp( c, by, 0xff );
      if ( by == 0xff )
        break;
    }
  if ( bMatch )
    ++RAM[ 0x0e ];
  RAM[ 9 ] = bMatch ? 0x00 : 0xff;
  c->a = Bios_Nz( c, 0 );
}

/* $E4F9 LoadData: the rest of a file's header ( where to, how many, what
   kind ) and its bytes, to memory or to the picture memory, or nowhere
   if $09 is not 0. Nothing is stored below $0200 either. $E506 is the
   same from the kind on, with the address and size at $0A-$0D. */
static int Bios_LoadData( struct BiosCpu *c, int bHeader )
{
  BYTE byKind;
  int nErr;

  if ( bHeader )
    for ( c->y = 0; c->y != 4; ++c->y )
    {
      Bios_Xfer1st( c );
      RAM[ 0x0a + c->y ] = c->a;
    }
  Bios_DecSize( c );
  Bios_Xfer( c );
  byKind = c->a;
  if ( ( nErr = Bios_EndOfBlockRead( c ) ) != 0 || ( nErr = Bios_CheckBlockType( c, 4 ) ) != 0 )
    return nErr;
  c->y = RAM[ 9 ];
  c->a = Bios_Nz( c, byKind );

  if ( byKind == 0 )
  {
    Bios_SetC( c, 0 );
    Bios_Adc( c, RAM[ 0x0a ], RAM[ 0x0c ] );
    c->a = Bios_Adc( c, RAM[ 0x0b ], RAM[ 0x0d ] );
    if ( c->p & FLAG_C )
      c->y = 0xff;
    else
    {
      c->a = RAM[ 0x0b ];
      Bios_Cmp( c, c->a, 0x20 );
      if ( c->a < 0x20 )
      {
        c->a &= 0x07;
        Bios_Cmp( c, c->a, 2 );
        if ( c->a < 2 )
          c->y = 0xff;
      }
    }
    do
    {
      Bios_Xfer( c );
      Bios_Cmp( c, c->y, 0 );
      if ( c->y == 0 )
      {
        Bios_Wr( Bios_Ptr( 0x0a ), c->a );
        if ( Bios_Nz( c, ++RAM[ 0x0a ] ) == 0 )
          Bios_Nz( c, ++RAM[ 0x0b ] );
      }
    }
    while ( Bios_DecSize( c ) );
  }
  else
  {
    Bios_Cmp( c, c->y, 0 );
    if ( c->y == 0 )
    {
      RAM[ 0xfe ] &= 0xe7;
      Bios_Wr( 0x2001, RAM[ 0xfe ] );
      Bios_Rd( 0x2002 );
      Bios_Wr( 0x2006, RAM[ 0x0b ] );
      Bios_Wr( 0x2006, RAM[ 0x0a ] );
    }
    do
    {
      Bios_Xfer( c );
      Bios_Cmp( c, c->y, 0 );
      if ( c->y == 0 )
        Bios_Wr( 0x2007, c->a );
    }
    while ( Bios_DecSize( c ) );
  }

  c->a = Bios_Nz( c, RAM[ 9 ] );
  if ( RAM[ 9 ] == 0 )
    return Bios_EndOfBlockRead( c );
  Bios_Xfer( c );
  Bios_Xfer( c );
  return Bios_BlockTail( c );
}

/* $E4DA SkipFiles: over as many files as $06 says */
static int Bios_SkipFiles( struct BiosCpu *c )
{
  int nErr;

  c->a = Bios_Nz( c, RAM[ 6 ] );
  RAM[ 8 ] = c->a;
  while ( RAM[ 8 ] )
  {
    if ( ( nErr = Bios_CheckBlockType( c, 3 ) ) != 0 )
      return nErr;
    for ( int n = 0; n < 10; ++n )
      Bios_Xfer( c );
    c->y = 0;
    RAM[ 9 ] = 0xff;
    if ( ( nErr = Bios_LoadData( c, 1 ) ) != 0 )
      return nErr;
    Bios_Nz( c, --RAM[ 8 ] );
  }
  return 0;
}

/* $E583: the size and where the bytes are from the file header a game
   gave ( the pointer $02 ) to $0A-$0D; the picture memory made ready if
   they are there */
static void Bios_SaveSetup( struct BiosCpu *c )
{
  unsigned wHeader = Bios_Ptr( 2 );

  RAM[ 0x0c ] = Bios_Rd( wHeader + 11 );
  RAM[ 0x0d ] = Bios_Rd( wHeader + 12 );
  RAM[ 0x0a ] = Bios_Rd( wHeader + 14 );
  RAM[ 0x0b ] = Bios_Rd( wHeader + 15 );
  c->y = 0x10;
  if ( Bios_Rd( wHeader + 16 ) )
  {
    Bios_DisPFObj( c );
    Bios_Rd( 0x2002 );
    Bios_Wr( 0x2006, RAM[ 0x0b ] );
    Bios_Wr( 0x2006, RAM[ 0x0a ] );
    Bios_Rd( 0x2007 );
  }
  Bios_DecSize( c );
}

/* $E5B5 SaveData: a file written from the header at the pointer $02 ( its
   ID, name, address, size, kind, then where the bytes are and whether
   that is the picture memory ) as file number $06, with the head behind
   the block before it and a $03 block begun; or, with A not 0, compared
   with what the disk has. Error $26: it differs. */
static int Bios_SaveData( struct BiosCpu *c, BYTE byVerify )
{
  int nErr, bPpu;
  BYTE by;

  RAM[ 9 ] = byVerify;
  c->a = RAM[ 6 ];
  Bios_Xfer( c );
  if ( byVerify )
  {
    c->x = 0x26;
    Bios_Cmp( c, c->a, RAM[ 6 ] );
    if ( c->a != RAM[ 6 ] )
      return 0x26;
  }
  for ( c->y = 0; c->y != 0x0e; ++c->y )
  {
    by = Bios_Rd( Bios_Ptr( 2 ) + c->y );
    c->a = by;
    Bios_Xfer( c );
    if ( byVerify )
    {
      c->x = 0x26;
      Bios_Cmp( c, c->a, by );
      if ( c->a != by )
        return 0x26;
    }
  }

  if ( byVerify )
  {
    if ( ( nErr = Bios_EndOfBlockRead( c ) ) != 0 )
      return nErr;
    Bios_SaveSetup( c );
    if ( ( nErr = Bios_CheckBlockType( c, 4 ) ) != 0 )
      return nErr;
  }
  else
  {
    if ( ( nErr = Bios_EndOfBlockWrite( c ) ) != 0 )
      return nErr;
    Bios_SaveSetup( c );
    Bios_WriteBlockType( c, 4 );
  }

  bPpu = Bios_Rd( Bios_Ptr( 2 ) + 0x10 ) != 0;
  c->y = bPpu ? 0x10 : 0x00;
  do
  {
    if ( byVerify )
    {
      Bios_Xfer( c );
      c->x = 0x26;
      by = bPpu ? Bios_Rd( 0x2007 ) : Bios_Rd( Bios_Ptr( 0x0a ) );
      Bios_Cmp( c, c->a, by );
      if ( c->a != by )
        return 0x26;
    }
    else
    {
      c->a = bPpu ? Bios_Rd( 0x2007 ) : Bios_Rd( Bios_Ptr( 0x0a ) );
      Bios_Xfer( c );
    }
  }
  while ( bPpu ? Bios_DecSize( c ) : Bios_IncDec( c ) );

  c->x = RAM[ 9 ];
  return byVerify ? Bios_EndOfBlockRead( c ) : Bios_EndOfBlockWrite( c );
}

/* $E3E7 ( C set: for reading ) and $E3EA ( for writing ): how every file
   routine starts. The stack pointer goes to $04 for a later error, A to
   $02, and the pointer behind the JSR of the caller's caller ( the game's
   JSR to the file routine ) to $00, a second one to $02 if A is $FF; that
   JSR's return address past them. Then the drive is looked at: no disk
   is error 1, one that may not be written error 3 for a writing
   routine: 0 is returned, and the file routine is over. bySp is the stack
   pointer in this routine. */
static int Bios_GetParams( struct BiosCpu *c, BYTE bySp, int bRead )
{
  unsigned wAt;
  BYTE by;

  Bios_SetC( c, bRead );
  RAM[ 4 ] = bySp - 1;
  RAM[ 2 ] = c->a;
  RAM[ 5 ] = STK( bySp + 3 );
  RAM[ 6 ] = STK( bySp + 4 );
  wAt = Bios_Ptr( 5 );
  RAM[ 0 ] = Bios_Rd( wAt + 1 );
  RAM[ 1 ] = Bios_Rd( wAt + 2 );
  c->y = 2;
  if ( c->a == 0xff )
  {
    RAM[ 2 ] = Bios_Rd( wAt + 3 );
    RAM[ 3 ] = Bios_Rd( wAt + 4 );
    c->y = 4;
  }
  wAt += c->y;
  STK( bySp + 3 ) = (BYTE)wAt;
  STK( bySp + 4 ) = (BYTE)( wAt >> 8 );

  c->x = 1;
  by = Bios_Rd( 0x4032 );
  c->a = Bios_Nz( c, by & 0x01 );
  if ( c->a == 0 )
  {
    if ( bRead )
      return 1;
    c->x = 3;
    c->a = Bios_Nz( c, by & 0x04 );
    if ( c->a == 0 )
      return 1;
  }
  c->y = RAM[ 0x0e ];
  c->a = Bios_Nz( c, c->x );
  c->p &= ~FLAG_I;
  return 0;
}

/* What every file routine does with its tries: nTries times until one
   has no error, the motor off after each */
static void Bios_Tries( struct BiosCpu *c, int ( *pTry )( struct BiosCpu * ), int nTries )
{
  for ( RAM[ 5 ] = (BYTE)nTries; ; )
  {
    Bios_DiskEnd( c, (BYTE)pTry( c ) );
    if ( c->x == 0 )
      break;
    Bios_Nz( c, --RAM[ 5 ] );
    if ( RAM[ 5 ] == 0 )
      break;
  }
}

/* $E1F8 LoadFiles: the files named by the list at the second pointer
   after the JSR, from the disk the first one names. A: 0 or the error,
   Y: how many were loaded. */
static int Bios_LoadFilesLoop( struct BiosCpu *c, int bBoot )
{
  int nErr;

  if ( ( nErr = Bios_CheckDiskHeader( c ) ) != 0 || ( nErr = Bios_GetNumFiles( c ) ) != 0 )
    return nErr;
  c->a = Bios_Nz( c, RAM[ 6 ] );
  while ( RAM[ 6 ] )
  {
    if ( ( nErr = Bios_CheckBlockType( c, 3 ) ) != 0 )
      return nErr;
    Bios_FileMatchTest( c );
    if ( ( nErr = Bios_LoadData( c, 1 ) ) != 0 )
      return nErr;
    /* At power on: a file that was loaded to $2000 and switched the NMI
       on has the game take over at the next picture's end, before the
       next file's bytes come */
    if ( bBoot && ( PPU_R0 & R0_NMI_VB ) )
      return 0;
    Bios_Nz( c, --RAM[ 6 ] );
  }
  return 0;
}

static int Bios_LoadFilesTry( struct BiosCpu *c ) { return Bios_LoadFilesLoop( c, 0 ); }
static int Bios_BootFilesTry( struct BiosCpu *c ) { return Bios_LoadFilesLoop( c, 1 ); }

static void Bios_LoadFiles( struct BiosCpu *c )
{
  BYTE byIrq;

  RAM[ 0x0e ] = 0;
  c->a = Bios_Nz( c, 0xff );
  if ( !Bios_GetParams( c, c->s - 2, 1 ) )
    return;
  byIrq = RAM[ 0x101 ];
  Bios_Tries( c, Bios_LoadFilesTry, 2 );
  RAM[ 0x101 ] = byIrq;
  c->y = RAM[ 0x0e ];
  c->a = Bios_Nz( c, c->x );
}

/* The number of files written as $06 says */
static int Bios_SetCountTry( struct BiosCpu *c )
{
  int nErr = Bios_CheckDiskHeader( c );

  if ( nErr )
    return nErr;
  return Bios_SetNumFiles( c, RAM[ 6 ] );
}

/* $E239 WriteFile: the file whose header is at the second pointer after
   the JSR written as file number A ( the files from that number on are
   gone ), or behind the last one if A is $FF ( $E237 AppendFile ). It is
   read back and compared; only then does the number of files count it. */
static int Bios_WriteFileTry( struct BiosCpu *c )
{
  int nErr = Bios_CheckDiskHeader( c );

  if ( nErr )
    return nErr;
  c->a = RAM[ 0x0e ];
  Bios_Cmp( c, c->a, 0xff );
  if ( c->a == 0xff )
    nErr = Bios_GetNumFiles( c );
  else
  {
    RAM[ 6 ] = c->a;
    nErr = Bios_SetNumFiles( c, c->a );
  }
  if ( nErr || ( nErr = Bios_SkipFiles( c ) ) != 0 )
    return nErr;
  Bios_WriteBlockType( c, 3 );
  return Bios_SaveData( c, 0 );
}

static int Bios_VerifyFileTry( struct BiosCpu *c )
{
  int nErr;

  if ( ( nErr = Bios_CheckDiskHeader( c ) ) != 0 ||
       ( nErr = Bios_SetNumFiles( c, RAM[ 6 ] + 1 ) ) != 0 ||
       ( nErr = Bios_SkipFiles( c ) ) != 0 ||
       ( nErr = Bios_CheckBlockType( c, 3 ) ) != 0 )
    return nErr;
  return Bios_SaveData( c, 0xff );
}

static void Bios_WriteFile( struct BiosCpu *c )
{
  BYTE byIrq;

  RAM[ 0x0e ] = c->a;
  c->a = Bios_Nz( c, 0xff );
  if ( !Bios_GetParams( c, c->s - 2, 0 ) )
    return;
  byIrq = RAM[ 0x101 ];
  Bios_Tries( c, Bios_WriteFileTry, 2 );
  if ( c->x == 0 )
  {
    Bios_Tries( c, Bios_VerifyFileTry, 2 );
    if ( c->x != 0 )
    {
      /* Not as written: the number of files as before */
      RAM[ 5 ] = c->x;
      Bios_DiskEnd( c, (BYTE)Bios_SetCountTry( c ) );
      c->x = RAM[ 5 ];
    }
  }
  RAM[ 0x101 ] = byIrq;
  c->a = Bios_Nz( c, c->x );
}

/* $E301 SetFileCount1 ( A + 1 ) and $E305 SetFileCount ( A ): written as
   the number of files */
static void Bios_SetFileCount( struct BiosCpu *c, BYTE byMore )
{
  BYTE byIrq;

  RAM[ 7 ] = byMore;
  if ( !Bios_GetParams( c, c->s - 2, 0 ) )
    return;
  byIrq = RAM[ 0x101 ];
  Bios_SetC( c, 0 );
  RAM[ 6 ] = Bios_Adc( c, RAM[ 2 ], RAM[ 7 ] );
  Bios_Tries( c, Bios_SetCountTry, 2 );
  RAM[ 0x101 ] = byIrq;
  c->a = Bios_Nz( c, c->x );
}

static void Bios_SetFileCount1( struct BiosCpu *c ) { Bios_SetFileCount( c, 1 ); }
static void Bios_SetFileCount0( struct BiosCpu *c ) { Bios_SetFileCount( c, 0 ); }

/* $E2B7 CheckFileCount: the number of files made A; $E2BB
   AdjustFileCount: A less. Error $31 if the disk has fewer than A. */
static int Bios_GetCountTry( struct BiosCpu *c )
{
  int nErr = Bios_CheckDiskHeader( c );

  if ( nErr )
    return nErr;
  return Bios_GetNumFiles( c );
}

static void Bios_FileCount( struct BiosCpu *c, BYTE bySet )
{
  BYTE byIrq;

  RAM[ 9 ] = bySet;
  if ( !Bios_GetParams( c, c->s - 2, 0 ) )
    return;
  byIrq = RAM[ 0x101 ];
  Bios_Tries( c, Bios_GetCountTry, 2 );
  if ( c->x == 0 )
  {
    Bios_SetC( c, 1 );
    c->a = Bios_Adc( c, RAM[ 6 ], (BYTE)~RAM[ 2 ] );
    if ( RAM[ 9 ] )
      c->a = RAM[ 2 ];
    c->x = 0x31;
    if ( c->p & FLAG_C )
    {
      RAM[ 6 ] = c->a;
      Bios_Tries( c, Bios_SetCountTry, 2 );
    }
  }
  RAM[ 0x101 ] = byIrq;
  c->a = Bios_Nz( c, c->x );
}

static void Bios_CheckFileCount( struct BiosCpu *c )  { Bios_FileCount( c, 0xff ); }
static void Bios_AdjustFileCount( struct BiosCpu *c ) { Bios_FileCount( c, 0x00 ); }

/* $E32A GetDiskInfo: to the pointer after the JSR: the disk's ten bytes,
   the number of files, each file's ID and name, and what the files take
   on the disk ( 261 bytes and its size each ), high byte first */
static void Bios_InfoByte( struct BiosCpu *c )
{
  Bios_Wr( Bios_Ptr( 0x0a ) + c->y, c->a );
}

static void Bios_InfoOn( struct BiosCpu *c )
{
  Bios_SetC( c, 0 );
  RAM[ 0x0a ] = Bios_Adc( c, c->y, RAM[ 0x0a ] );
  c->a = Bios_Adc( c, 0, RAM[ 0x0b ] );
  RAM[ 0x0b ] = c->a;
}

static int Bios_DiskInfoTry( struct BiosCpu *c )
{
  int nErr = Bios_StartXfer( c );

  if ( nErr )
    return nErr;
  RAM[ 0x0a ] = RAM[ 0 ];
  RAM[ 0x0b ] = RAM[ 1 ];
  RAM[ 2 ] = RAM[ 3 ] = 0;
  for ( c->y = 0; c->y != 10; ++c->y )
  {
    Bios_Xfer( c );
    Bios_InfoByte( c );
  }
  Bios_InfoOn( c );
  for ( int n = 0; n < 31; ++n )
    Bios_Xfer( c );
  if ( ( nErr = Bios_EndOfBlockRead( c ) ) != 0 || ( nErr = Bios_GetNumFiles( c ) ) != 0 )
    return nErr;
  c->y = 0;
  c->a = Bios_Nz( c, RAM[ 6 ] );
  Bios_InfoByte( c );
  while ( RAM[ 6 ] )
  {
    if ( ( nErr = Bios_CheckBlockType( c, 3 ) ) != 0 )
      return nErr;
    Bios_Xfer( c );
    Bios_Xfer( c );
    for ( c->y = 1; ; )
    {
      Bios_InfoByte( c );
      if ( c->y == 9 )
        break;
      ++c->y;
      Bios_Xfer( c );
    }
    Bios_InfoOn( c );
    Bios_Xfer( c );
    Bios_Xfer( c );
    Bios_SetC( c, 0 );
    RAM[ 2 ] = Bios_Adc( c, 0x05, RAM[ 2 ] );
    RAM[ 3 ] = Bios_Adc( c, 0x01, RAM[ 3 ] );
    Bios_Xfer( c );
    RAM[ 0x0c ] = c->a;
    Bios_Xfer( c );
    RAM[ 0x0d ] = c->a;
    Bios_SetC( c, 0 );
    RAM[ 2 ] = Bios_Adc( c, RAM[ 0x0c ], RAM[ 2 ] );
    RAM[ 3 ] = Bios_Adc( c, RAM[ 0x0d ], RAM[ 3 ] );
    RAM[ 9 ] = 0xff;
    if ( ( nErr = Bios_LoadData( c, 0 ) ) != 0 )
      return nErr;
    Bios_Nz( c, --RAM[ 6 ] );
  }
  c->y = 1;
  c->a = RAM[ 3 ];
  Bios_InfoByte( c );
  c->y = 2;
  c->a = RAM[ 2 ];
  Bios_InfoByte( c );
  return 0;
}

static void Bios_GetDiskInfo( struct BiosCpu *c )
{
  BYTE byIrq;

  c->a = Bios_Nz( c, 0 );
  if ( !Bios_GetParams( c, c->s - 2, 1 ) )
    return;
  byIrq = RAM[ 0x101 ];
  Bios_Tries( c, Bios_DiskInfoTry, 2 );
  RAM[ 0x101 ] = byIrq;
  c->a = Bios_Nz( c, c->x );
}

/*
 *  The disk routines' pieces, for a game that calls them itself. The ones
 *  that go on with a byte of the disk need the drive running, as it is
 *  after WaitReady: if its motor was only just started, the head is put
 *  on the disk at once; if it is off or there is no disk, no byte ever
 *  comes and the BIOS waits for one for ever. So does this.
 */
#define BIOS_IRQ_WAIT   0xfb11

static void Bios_Done( struct BiosCpu *c, int nErr )
{
  if ( nErr )
    Bios_Fail( c, (BYTE)nErr );
}

/* Waiting for the drive's interrupt as 6502 code: what comes of it is
   the interrupt handler's business ( $E1C7, and $0101 says whose ) */
static void Bios_WaitIrq( struct BiosCpu *c )
{
  Map20_Native = 0;
  c->p &= ~FLAG_I;
  Bios_Goto( c, BIOS_IRQ_WAIT );
}

static int Bios_NoDrive( struct BiosCpu *c )
{
  if ( Map20_Ready || ( Map20_Flags & FDS_F_END ) )
    return 0;
  if ( ( Map20_Ctrl & 3 ) == 1 && Map20_Side != 0xff )
  {
    Map20_HeadStart();
    return 0;
  }
  Bios_WaitIrq( c );
  return 1;
}

static void Bios_GetParamsRead( struct BiosCpu *c )
{
  if ( !Bios_GetParams( c, c->s, 1 ) )
    c->s += 2;
}

static void Bios_GetParamsWrite( struct BiosCpu *c )
{
  if ( !Bios_GetParams( c, c->s, 0 ) )
    c->s += 2;
}

static void Bios_EntXfer( struct BiosCpu *c )
{
  /* A byte for the BIOS' own handler: at once. With another handler the
     game waits here until that returns past the waiting. */
  if ( ( RAM[ 0x101 ] & 0xc0 ) != 0x40 )
    Bios_WaitIrq( c );
  else
  if ( !Bios_NoDrive( c ) )
    Bios_Xfer( c );
}

static void Bios_EntXfer1st( struct BiosCpu *c )
{
  RAM[ 0x101 ] = 0x40;
  RAM[ 0xfa ] |= 0x80;
  Bios_Wr( 0x4025, RAM[ 0xfa ] );
  if ( !Bios_NoDrive( c ) )
    Bios_Xfer( c );
}

#define BIOS_PIECE( name, call ) \
  static void name( struct BiosCpu *c ) { if ( !Bios_NoDrive( c ) ) Bios_Done( c, call ); }

BIOS_PIECE( Bios_EntGetNumFiles, Bios_GetNumFiles( c ) )
BIOS_PIECE( Bios_EntSetNumFiles, Bios_SetNumFiles( c, c->a ) )
BIOS_PIECE( Bios_EntSkipFiles, Bios_SkipFiles( c ) )
BIOS_PIECE( Bios_EntLoadData, Bios_LoadData( c, 1 ) )
BIOS_PIECE( Bios_EntLoadData2, Bios_LoadData( c, 0 ) )
BIOS_PIECE( Bios_EntSaveData, Bios_SaveData( c, c->a ) )
BIOS_PIECE( Bios_EntCheckBlockType, Bios_CheckBlockType( c, c->a ) )
BIOS_PIECE( Bios_EntEndOfBlockRead, Bios_EndOfBlockRead( c ) )
BIOS_PIECE( Bios_EntEndOfBlockWrite, Bios_EndOfBlockWrite( c ) )

static void Bios_EntFileMatchTest( struct BiosCpu *c )
{
  if ( !Bios_NoDrive( c ) )
    Bios_FileMatchTest( c );
}

static void Bios_EntWriteBlockType( struct BiosCpu *c )
{
  if ( !Bios_NoDrive( c ) )
    Bios_WriteBlockType( c, c->a );
}

static void Bios_EntCheckDiskHeader( struct BiosCpu *c ) { Bios_Done( c, Bios_CheckDiskHeader( c ) ); }
static void Bios_EntWaitReady( struct BiosCpu *c )       { Bios_Done( c, Bios_WaitReady( c ) ); }
static void Bios_EntStartXfer( struct BiosCpu *c )       { Bios_Done( c, Bios_StartXfer( c ) ); }
static void Bios_EntXferDone( struct BiosCpu *c )        { Bios_DiskEnd( c, 0 ); }
static void Bios_EntError( struct BiosCpu *c )           { Bios_Fail( c, c->x ); }
static void Bios_EntIncDec( struct BiosCpu *c )          { Bios_IncDec( c ); }
static void Bios_EntDecSize( struct BiosCpu *c )         { Bios_DecSize( c ); }

/*===================================================================*/
/*  Reset                                                            */
/*===================================================================*/

#define BIOS_START      0xee2c    /* CLI, JMP ( $DFFC ) */
#define BIOS_NO_GAME    0xee30    /* Bios_BootWait() again and again */
#define BIOS_SPIN       0xee36    /* JMP to itself */
#define BIOS_BOOT_ID    0xeff5    /* any disk's first side: what is loaded at power on */

/*
 *  The BIOS' letters: 41 of 8 rows each, at $E001 for the games that take
 *  them from there, and in the second pattern table after power on.
 *  0-9, A-Z, a space, a comma, a full stop, a quotation mark and the
 *  copyright sign. The shapes are this emulator's own: those of the
 *  public domain font the frontend has ( src/ndless/font8x8.h ), the last
 *  one drawn for this.
 */
#define BIOS_GLYPHS     41

static const BYTE g_abyBiosFont[ BIOS_GLYPHS * 8 ] =
{
  0x7c, 0xc6, 0xce, 0xde, 0xf6, 0xe6, 0x7c, 0x00,
  0x30, 0x70, 0x30, 0x30, 0x30, 0x30, 0xfc, 0x00,
  0x78, 0xcc, 0x0c, 0x38, 0x60, 0xcc, 0xfc, 0x00,
  0x78, 0xcc, 0x0c, 0x38, 0x0c, 0xcc, 0x78, 0x00,
  0x1c, 0x3c, 0x6c, 0xcc, 0xfe, 0x0c, 0x1e, 0x00,
  0xfc, 0xc0, 0xf8, 0x0c, 0x0c, 0xcc, 0x78, 0x00,
  0x38, 0x60, 0xc0, 0xf8, 0xcc, 0xcc, 0x78, 0x00,
  0xfc, 0xcc, 0x0c, 0x18, 0x30, 0x30, 0x30, 0x00,
  0x78, 0xcc, 0xcc, 0x78, 0xcc, 0xcc, 0x78, 0x00,
  0x78, 0xcc, 0xcc, 0x7c, 0x0c, 0x18, 0x70, 0x00,
  0x30, 0x78, 0xcc, 0xcc, 0xfc, 0xcc, 0xcc, 0x00,
  0xfc, 0x66, 0x66, 0x7c, 0x66, 0x66, 0xfc, 0x00,
  0x3c, 0x66, 0xc0, 0xc0, 0xc0, 0x66, 0x3c, 0x00,
  0xf8, 0x6c, 0x66, 0x66, 0x66, 0x6c, 0xf8, 0x00,
  0xfe, 0x62, 0x68, 0x78, 0x68, 0x62, 0xfe, 0x00,
  0xfe, 0x62, 0x68, 0x78, 0x68, 0x60, 0xf0, 0x00,
  0x3c, 0x66, 0xc0, 0xc0, 0xce, 0x66, 0x3e, 0x00,
  0xcc, 0xcc, 0xcc, 0xfc, 0xcc, 0xcc, 0xcc, 0x00,
  0x78, 0x30, 0x30, 0x30, 0x30, 0x30, 0x78, 0x00,
  0x1e, 0x0c, 0x0c, 0x0c, 0xcc, 0xcc, 0x78, 0x00,
  0xe6, 0x66, 0x6c, 0x78, 0x6c, 0x66, 0xe6, 0x00,
  0xf0, 0x60, 0x60, 0x60, 0x62, 0x66, 0xfe, 0x00,
  0xc6, 0xee, 0xfe, 0xfe, 0xd6, 0xc6, 0xc6, 0x00,
  0xc6, 0xe6, 0xf6, 0xde, 0xce, 0xc6, 0xc6, 0x00,
  0x38, 0x6c, 0xc6, 0xc6, 0xc6, 0x6c, 0x38, 0x00,
  0xfc, 0x66, 0x66, 0x7c, 0x60, 0x60, 0xf0, 0x00,
  0x78, 0xcc, 0xcc, 0xcc, 0xdc, 0x78, 0x1c, 0x00,
  0xfc, 0x66, 0x66, 0x7c, 0x6c, 0x66, 0xe6, 0x00,
  0x78, 0xcc, 0xe0, 0x70, 0x1c, 0xcc, 0x78, 0x00,
  0xfc, 0xb4, 0x30, 0x30, 0x30, 0x30, 0x78, 0x00,
  0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xfc, 0x00,
  0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0x78, 0x30, 0x00,
  0xc6, 0xc6, 0xc6, 0xd6, 0xfe, 0xee, 0xc6, 0x00,
  0xc6, 0xc6, 0x6c, 0x38, 0x38, 0x6c, 0xc6, 0x00,
  0xcc, 0xcc, 0xcc, 0x78, 0x30, 0x30, 0x78, 0x00,
  0xfe, 0xc6, 0x8c, 0x18, 0x32, 0x66, 0xfe, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x30, 0x60,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x30, 0x00,
  0x6c, 0x6c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x3c, 0x42, 0x99, 0xa1, 0xa1, 0x99, 0x42, 0x3c,
};

/* The zero page as a real BIOS leaves it for a game it started after
   power on with the disk in the drive: what its screen with the moving
   picture and its look at the disk's first file had there ( address,
   count, bytes; 0 ends ). $0E, the number of files loaded, and $18-$1F,
   the last letter's rows turned over, are put in apart. */
static const BYTE g_abyBiosLeft[] =
{
  0x00, 14, 0x20, 0x00, 0x00, 0x00, 0x80, 0xae, 0xf4, 0xc2, 0x90, 0x2b, 0x12, 0x00, 0xff, 0xff,
  0x10, 8,  0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
  0x21, 4,  0x34, 0x10, 0x00, 0xd0,
  0x40, 8,  0x0f, 0x30, 0x21, 0x01, 0x0f, 0x10, 0x00, 0x16,
  0x60, 9,  0x70, 0x48, 0xa8, 0x39, 0x69, 0x1b, 0xc9, 0xfe, 0x60,
  0x80, 1,  0x09,
  0xa1, 1,  0x24,
  0xb1, 1,  0x0a,
  0xc0, 2,  0x80, 0xb8,
  0xc8, 3,  0x10, 0x00, 0x32,
  0xce, 1,  0x01,
  0xd0, 4,  0x80, 0xb8, 0x00, 0xf0,
  0xd9, 3,  0x01, 0x32, 0x18,
  0xde, 1,  0xff,
  0, 0
};

/* The colours it leaves */
static const BYTE g_abyBiosColours[ 32 ] =
{
  0x0f, 0x20, 0x0f, 0x0f, 0x0f, 0x0f, 0x0f, 0x0f, 0x0f, 0x30, 0x21, 0x01, 0x0f, 0x10, 0x00, 0x16,
  0x0f, 0x27, 0x16, 0x01, 0x0f, 0x27, 0x30, 0x1a, 0x0f, 0x0f, 0x01, 0x0f, 0x0f, 0x0f, 0x0f, 0x0f
};

/*
 *  The machine as the BIOS' reset code leaves it, the files the disk
 *  names for power on loaded, and into the game through its reset vector
 *  at $DFFC. A game that had been running ( $0102 and $0103 say so: a jump
 *  through the reset vector, not power on ) is entered again as it is.
 *
 *  A real BIOS shows a picture while it waits for the disk, shows the
 *  text of the disk's first file and compares it with its own before it
 *  starts the game: none of that is done ( any disk starts ), but memory
 *  and the PPU are left as it leaves them where a game could tell: the
 *  zero page, the colours, the letters in the second pattern table, the
 *  screen off, the registers.
 */
static void Bios_Boot( struct BiosCpu *c )
{
  int nErr;
  const BYTE *pby;

  RAM[ 0xff ] = 0x10;
  Bios_Wr( 0x2000, 0x10 );
  RAM[ 0xfe ] = 0x06;
  Bios_Wr( 0x2001, 0x06 );
  Bios_Wr( 0x4022, 0x00 );
  Bios_Wr( 0x4023, 0x00 );
  Bios_Wr( 0x4023, 0x83 );
  RAM[ 0xfd ] = RAM[ 0xfc ] = RAM[ 0xfb ] = 0;
  Bios_Wr( 0x4016, 0x00 );
  RAM[ 0xfa ] = 0x2e;
  Bios_Wr( 0x4025, 0x2e );
  RAM[ 0xf9 ] = 0xff;
  Bios_Wr( 0x4026, 0xff );
  Bios_Wr( 0x4010, 0x00 );
  Bios_Wr( 0x4017, 0xc0 );
  Bios_Wr( 0x4015, 0x0f );
  Bios_Wr( 0x4080, 0x80 );
  Bios_Wr( 0x408a, 0xe8 );
  c->s = 0xff;
  c->x = 0xff;
  RAM[ 0x100 ] = 0xc0;
  RAM[ 0x101 ] = 0x80;
  Map20_BootError = 0;

  if ( RAM[ 0x102 ] == 0x35 && ( RAM[ 0x103 ] == 0x53 || RAM[ 0x103 ] == 0xac ) )
  {
    RAM[ 0x103 ] = 0x53;
    Bios_SetScroll( c );
    c->p = ( c->p & ~FLAG_I ) | FLAG_C;
    Bios_Goto( c, BIOS_START );
    return;
  }

  InfoNES_MemorySet( &RAM[ 1 ], 0, 0xf8 );
  RAM[ 0x300 ] = 0x7d;
  RAM[ 0x301 ] = 0x00;
  RAM[ 0x302 ] = 0xff;

  /* The files: any disk's first side, the IDs up to the one its header
     names */
  RAM[ 0 ] = RAM[ 2 ] = (BYTE)BIOS_BOOT_ID;
  RAM[ 1 ] = RAM[ 3 ] = (BYTE)( BIOS_BOOT_ID >> 8 );
  RAM[ 4 ] = 0xfa;
  RAM[ 0x0e ] = 0;
  if ( Map20_Side == 0xff )
    nErr = 1;
  else
  {
    Bios_Tries( c, Bios_BootFilesTry, 2 );
    nErr = c->x;
  }

  if ( nErr )
  {
    /* No game. A real BIOS says so and waits for another disk. */
    RAM[ 0x101 ] = 0x80;
    Map20_BootError = (BYTE)nErr;
    c->p |= FLAG_I;
    Bios_Goto( c, BIOS_NO_GAME );
    return;
  }

  if ( PPU_R0 & R0_NMI_VB )
  {
    /* The game takes the machine over from its NMI vector ( $DFFA, as
       $0100 says ): the BIOS is in the middle of its loading, the drive
       running and the next byte's interrupt switched on */
    RAM[ 0xfa ] = 0xed;
    Bios_Wr( 0x4025, 0xed );
    RAM[ 0x101 ] = 0x40;
    Map20_Native = 0;
    c->s = 0xf6;
    c->a = 0;
    c->x = PPU_R0;
    c->y = 0;
    c->p = FLAG_N | FLAG_V | FLAG_Z | FLAG_I | FLAG_R;
    Bios_Goto( c, BIOS_SPIN );
    return;
  }

  RAM[ 0x101 ] = 0x80;
  RAM[ 0x102 ] = 0x35;
  RAM[ 0x103 ] = 0xac;
  for ( pby = g_abyBiosLeft; pby[ 1 ]; pby += 2 + pby[ 1 ] )
    InfoNES_MemoryCopy( &RAM[ pby[ 0 ] ], pby + 2, pby[ 1 ] );
  for ( int n = 0; n < 8; ++n )
    RAM[ 0x18 + n ] = (BYTE)~g_abyBiosFont[ ( BIOS_GLYPHS - 1 ) * 8 + n ];
  RAM[ 0xfa ] = 0x2f;
  Bios_Wr( 0x4025, 0x2f );

  /* The colours; the letters: the shape in colour 1 on colour 3 */
  Bios_Rd( 0x2002 );
  Bios_Wr( 0x2006, 0x3f );
  Bios_Wr( 0x2006, 0x00 );
  for ( int n = 0; n < 32; ++n )
    Bios_Wr( 0x2007, g_abyBiosColours[ n ] );
  Bios_Wr( 0x2006, 0x10 );
  Bios_Wr( 0x2006, 0x00 );
  for ( int n = 0; n < BIOS_GLYPHS * 16; ++n )
    Bios_Wr( 0x2007, ( n & 8 ) ? (BYTE)~g_abyBiosFont[ ( n >> 4 ) * 8 + ( n & 7 ) ] : 0xff );

  Bios_SetScroll( c );
  c->x = 0x00;
  c->y = 0xff;
  c->p &= ~( FLAG_I | FLAG_N | FLAG_V | FLAG_Z | FLAG_C );
  Bios_Goto( c, BIOS_START );
}

/* No game was started: when a side is put in the drive, the BIOS tries
   again from the start */
static void Bios_BootWait( struct BiosCpu *c )
{
  if ( Map20_BootRetry && Map20_Side != 0xff )
  {
    Map20_BootRetry = 0;
    Bios_Boot( c );
  }
}

/*===================================================================*/
/*  The 8K at $E000                                                  */
/*===================================================================*/

/* The 6502 code: address ( high, low ), length, bytes; 0 ends it */
static const BYTE g_abyBiosCode[] =
{
  /* $FAFA: where every routine's JSR leads: the registers to the stack,
     the stack pointer to Map20_Trap(), the one to go on with back from
     it, the registers from the stack, and back */
  0xfa, 0xfa, 21,
    0x08,                   /* PHP */
    0x48,                   /* PHA */
    0x8a, 0x48,             /* TXA, PHA */
    0x98, 0x48,             /* TYA, PHA */
    0xba,                   /* TSX */
    0x8e, 0x2e, 0x40,       /* STX FDS_TRAP */
    0xae, 0x3e, 0x40,       /* LDX FDS_TRAP_S */
    0x9a,                   /* TXS */
    0x68, 0xa8,             /* PLA, TAY */
    0x68, 0xaa,             /* PLA, TAX */
    0x68,                   /* PLA */
    0x28,                   /* PLP */
    0x60,                   /* RTS */

  /* $FB11: waiting for an interrupt of the drive ( Bios_Xfer() ) */
  0xfb, 0x11, 3,
    0x4c, 0x11, 0xfb,       /* JMP to itself */

  /* $E149 Delay131: 131 clocks with the JSR; A kept */
  0xe1, 0x49, 10,
    0x48,                   /* PHA */
    0xa9, 0x16,             /* LDA #22 */
    0x38,                   /* SEC */
    0xe9, 0x01,             /* SBC #1 */
    0xb0, 0xfc,             /* BCS: 22 times round */
    0x68,                   /* PLA */
    0x60,                   /* RTS */

  /* $E153 Delayms: 1790 clocks for each of Y ( 0: 256 ), and 5 */
  0xe1, 0x53, 14,
    0xc5, 0x00,             /* CMP $00  ( 3 clocks ) */
    0xa2, 0xfe,             /* LDX #254 */
    0xea,                   /* NOP */
    0xca,                   /* DEX */
    0xd0, 0xfc,             /* BNE: 254 times 7 clocks, less 1 */
    0xc5, 0x00,             /* CMP $00 */
    0x88,                   /* DEY */
    0xd0, 0xf3,             /* BNE */
    0x60,                   /* RTS */

  /* $E18B: NMI. $0100 says whose: bit 7 and 6 both set the game's third
     vector, 10 its second, 01 its first, 00 Bios_VintNmi() */
  0xe1, 0x8b, 21,
    0x2c, 0x00, 0x01,       /* BIT $0100 */
    0x10, 0x08,             /* BPL */
    0x50, 0x03,             /* BVC */
    0x6c, 0xfa, 0xdf,       /* JMP ( $DFFA ) */
    0x6c, 0xf8, 0xdf,       /* JMP ( $DFF8 ) */
    0x50, 0x03,             /* BVC */
    0x6c, 0xf6, 0xdf,       /* JMP ( $DFF6 ) */
    0x20, 0xfa, 0xfa,       /* $E19D: Bios_VintNmi() */

  /* $E1B2 VINTWait: room on the stack for what Bios_VintWait() keeps
     there, then waiting for the NMI */
  0xe1, 0xb2, 8,
    0x48, 0x48,             /* PHA, PHA */
    0x20, 0xfa, 0xfa,       /* $E1B4: Bios_VintWait() */
    0x4c, 0xb7, 0xe1,       /* $E1B7: JMP to itself */

  /* $E1C7: IRQ. $0101 says whose: bit 7 and 6 both set the game's
     vector; 01 a byte of the disk for the code that waits for it ( into
     X and A, A before to the disk, the interrupt's three bytes dropped:
     it returns past the waiting ); 00 one of the bytes to skip that
     $0101 counts; 10 taken back and a wait */
  0xe1, 0xc7, 32,
    0x2c, 0x01, 0x01,       /* BIT $0101 */
    0x30, 0x1e,             /* BMI */
    0x50, 0x0b,             /* BVC */
    0xae, 0x31, 0x40,       /* $E1CE: LDX $4031 */
    0x8d, 0x24, 0x40,       /* STA $4024 */
    0x68, 0x68, 0x68,       /* PLA, PLA, PLA */
    0x8a,                   /* TXA */
    0x60,                   /* RTS */
    0x48,                   /* $E1D9: PHA */
    0xad, 0x01, 0x01,       /* LDA $0101 */
    0xf0, 0x06,             /* BEQ */
    0xce, 0x01, 0x01,       /* DEC $0101 */
    0xad, 0x31, 0x40,       /* LDA $4031 */
    0x68,                   /* PLA */
    0x40,                   /* RTI */
  0xe1, 0xea, 14,
    0x50, 0x03,             /* BVC */
    0x6c, 0xfe, 0xdf,       /* JMP ( $DFFE ) */
    0x48,                   /* $E1EF: PHA */
    0xad, 0x30, 0x40,       /* LDA $4030 */
    0x20, 0x49, 0xe1,       /* JSR Delay131 */
    0x68,                   /* PLA */
    0x40,                   /* RTI */

  /* $E237 AppendFile: WriteFile with A = $FF */
  0xe2, 0x37, 2,
    0xa9, 0xff,             /* LDA #$FF */

  /* $E77C: to the error exit if the carry is set, $E77F: if the last
     comparison was not equal */
  0xe7, 0x7c, 5,
    0xb0, 0x03,             /* BCS $E781 */
    0x60,                   /* RTS */
    0xf0, 0xfd,             /* BEQ $E77E */

  /* $EE24: reset */
  0xee, 0x24, 5,
    0x78,                   /* SEI */
    0xd8,                   /* CLD */
    0xa2, 0xff, 0x9a,       /* LDX #$FF, TXS */
                            /* $EE29: Bios_Boot() */
  0xee, 0x2c, 4,
    0x58,                   /* $EE2C: CLI */
    0x6c, 0xfc, 0xdf,       /* JMP ( $DFFC ) */
                            /* $EE30: Bios_BootWait() */
  0xee, 0x33, 6,
    0x4c, 0x30, 0xee,       /* JMP $EE30 */
    0x4c, 0x36, 0xee,       /* $EE36: JMP to itself */

  /* $EFF5: the disk Bios_Boot() asks for: any, its first side */
  0xef, 0xf5, 10,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff,

  /* The vectors: NMI, reset, IRQ */
  0xff, 0xfa, 6,
    0x8b, 0xe1, 0x24, 0xee, 0xc7, 0xe1,

  0, 0, 0
};

/* The routines done here: where the JSR $FAFA of each is */
static const struct
{
  WORD wAddr;
  void ( *pRoutine )( struct BiosCpu * );
}
g_aBiosRoutine[] =
{
  { 0xe161, Bios_DisPFObj },
  { 0xe16b, Bios_EnPFObj },
  { 0xe171, Bios_DisObj },
  { 0xe178, Bios_EnObj },
  { 0xe17e, Bios_DisPF },
  { 0xe185, Bios_EnPF },
  { 0xe19d, Bios_VintNmi },
  { 0xe1b4, Bios_VintWait },
  { 0xe1f8, Bios_LoadFiles },
  { 0xe239, Bios_WriteFile },
  { 0xe2b7, Bios_CheckFileCount },
  { 0xe2bb, Bios_AdjustFileCount },
  { 0xe301, Bios_SetFileCount1 },
  { 0xe305, Bios_SetFileCount0 },
  { 0xe32a, Bios_GetDiskInfo },
  { 0xe3e7, Bios_GetParamsRead },
  { 0xe3ea, Bios_GetParamsWrite },
  { 0xe445, Bios_EntCheckDiskHeader },
  { 0xe484, Bios_EntGetNumFiles },
  { 0xe492, Bios_EntSetNumFiles },
  { 0xe4a0, Bios_EntFileMatchTest },
  { 0xe4da, Bios_EntSkipFiles },
  { 0xe4f9, Bios_EntLoadData },
  { 0xe506, Bios_EntLoadData2 },
  { 0xe5b5, Bios_EntSaveData },
  { 0xe64d, Bios_EntWaitReady },
  { 0xe685, Bios_MotorStop },
  { 0xe68f, Bios_EntCheckBlockType },
  { 0xe6b0, Bios_EntWriteBlockType },
  { 0xe6e3, Bios_EntStartXfer },
  { 0xe706, Bios_EntEndOfBlockRead },
  { 0xe729, Bios_EntEndOfBlockWrite },
  { 0xe778, Bios_EntXferDone },
  { 0xe781, Bios_EntError },
  { 0xe794, Bios_EntXfer1st },
  { 0xe7a3, Bios_EntXfer },
  { 0xe7a7, Bios_EntIncDec },
  { 0xe7ad, Bios_EntDecSize },
  { 0xe7bb, Bios_VramStructWrite },
  { 0xe844, Bios_FetchDirectPtr },
  { 0xe86a, Bios_WriteVramBuffer },
  { 0xe8b3, Bios_ReadVramBuffer },
  { 0xe8d2, Bios_PrepareVramString },
  { 0xe8e1, Bios_PrepareVramStrings },
  { 0xe94f, Bios_GetVramBufferByte },
  { 0xe97d, Bios_Pixel2Nam },
  { 0xe997, Bios_Nam2Pixel },
  { 0xe9b1, Bios_Random },
  { 0xe9c8, Bios_SpriteDma },
  { 0xe9d3, Bios_CounterLogic },
  { 0xe9eb, Bios_ReadPads },
  { 0xea0d, Bios_OrPads },
  { 0xea1a, Bios_ReadDownPads },
  { 0xea1f, Bios_ReadOrDownPads },
  { 0xea36, Bios_ReadDownVerifyPads },
  { 0xea4c, Bios_ReadOrDownVerifyPads },
  { 0xea68, Bios_ReadDownExpPads },
  { 0xea84, Bios_VramFill },
  { 0xead2, Bios_MemFill },
  { 0xeaea, Bios_SetScroll },
  { 0xeafd, Bios_JumpEngine },
  { 0xeb13, Bios_ReadKeyboard },
  { 0xebaf, Bios_LoadTileset },
  { 0xec22, Bios_UploadObject },
  { 0xee29, Bios_Boot },
  { 0xee30, Bios_BootWait },
};

#define BIOS_ROUTINES   ( sizeof g_aBiosRoutine / sizeof g_aBiosRoutine[ 0 ] )

void Map20_BiosBuild()
{
  BYTE *pbyBios = NesDisk_Bios();
  BYTE abyUsed[ 0x2000 / 8 ];
  const BYTE *pbyCode;

#define BIOS_USE( n )    ( abyUsed[ ( n ) >> 3 ] |= 1 << ( ( n ) & 7 ) )
#define BIOS_USED( n )   ( abyUsed[ ( n ) >> 3 ] & ( 1 << ( ( n ) & 7 ) ) )

  InfoNES_MemorySet( abyUsed, 0, sizeof abyUsed );
  for ( unsigned n = 0; n < 0x2000; ++n )
    pbyBios[ n ] = ( n % 3 ) ? 0xfa : 0x20;

  pbyBios[ 0 ] = 0x00;
  BIOS_USE( 0 );
  for ( unsigned n = 0; n < sizeof g_abyBiosFont; ++n )
  {
    pbyBios[ 1 + n ] = g_abyBiosFont[ n ];
    BIOS_USE( 1 + n );
  }

  for ( pbyCode = g_abyBiosCode; pbyCode[ 2 ]; pbyCode += 3 + pbyCode[ 2 ] )
  {
    unsigned nAt = ( ( pbyCode[ 0 ] << 8 ) | pbyCode[ 1 ] ) - 0xe000;
    for ( unsigned n = 0; n < pbyCode[ 2 ]; ++n )
    {
      pbyBios[ nAt + n ] = pbyCode[ 3 + n ];
      BIOS_USE( nAt + n );
    }
  }
  for ( unsigned n = 0; n < BIOS_ROUTINES; ++n )
  {
    unsigned nAt = g_aBiosRoutine[ n ].wAddr - 0xe000;
    pbyBios[ nAt ] = 0x20;
    pbyBios[ nAt + 1 ] = pbyBios[ nAt + 2 ] = 0xfa;
    BIOS_USE( nAt );
    BIOS_USE( nAt + 1 );
    BIOS_USE( nAt + 2 );
  }

  /* No JSR of the filling may have its address in what was put there */
  for ( unsigned n = 2; n < 0x2000; ++n )
    if ( BIOS_USED( n ) && !BIOS_USED( n - 1 ) )
    {
      if ( pbyBios[ n - 1 ] == 0x20 )
        pbyBios[ n - 1 ] = 0xfa;
      else
      if ( !BIOS_USED( n - 2 ) && pbyBios[ n - 2 ] == 0x20 )
        pbyBios[ n - 2 ] = 0xfa;
    }
}

/*-------------------------------------------------------------------*/
/*  The stub at $FAFA wrote its stack pointer                        */
/*-------------------------------------------------------------------*/
void Map20_Trap( BYTE byS )
{
  struct BiosCpu cpu;
  unsigned wAt, n;

  if ( Map20_InTrap )
    return;           /* ( a routine's own write to memory came by here ) */
  Map20_InTrap = 1;

  cpu.y = STK( byS + 1 );
  cpu.x = STK( byS + 2 );
  cpu.a = STK( byS + 3 );
  cpu.p = STK( byS + 4 );
  wAt = ( ( STK( byS + 5 ) | ( STK( byS + 6 ) << 8 ) ) - 2 ) & 0xffff;
  cpu.s = byS + 6;

  for ( n = 0; n < BIOS_ROUTINES && g_aBiosRoutine[ n ].wAddr != wAt; ++n )
    ;
  if ( n < BIOS_ROUTINES )
    g_aBiosRoutine[ n ].pRoutine( &cpu );
  else
  {
    Map20_UnknownAt = (WORD)wAt;
    if ( Map20_Unknown != 0xffff )
      ++Map20_Unknown;
  }

  /* The registers under the return address, for the stub to pull */
  STK( cpu.s - 3 ) = cpu.y;
  STK( cpu.s - 2 ) = cpu.x;
  STK( cpu.s - 1 ) = cpu.a;
  STK( cpu.s ) = cpu.p;
  Map20_TrapS = cpu.s - 4;
  Map20_InTrap = 0;
}
