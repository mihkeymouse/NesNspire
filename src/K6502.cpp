/*===================================================================*/
/*                                                                   */
/*  K6502.cpp : 6502 Emulator                                        */
/*                                                                   */
/*  2000/5/10   InfoNES Project ( based on pNesX )                   */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/*  Include files                                                    */
/*-------------------------------------------------------------------*/

#include "K6502.h"
#include "InfoNES_System.h"
#include <stdint.h>

/*-------------------------------------------------------------------*/
/*  Global valiables                                                 */
/*-------------------------------------------------------------------*/

#ifdef K6502_ASM

// The registers, the interrupt pins and the clock are K6502_arm.S's ( in
// one block, so that K6502_Step() reaches them all from one address )
extern WORD PC;
extern BYTE SP;
extern BYTE F;
extern BYTE A;
extern BYTE X;
extern BYTE Y;
extern BYTE IRQ_State;
extern BYTE IRQ_Wiring;
extern BYTE NMI_State;
extern BYTE NMI_Wiring;
extern WORD g_wPassedClocks;

#else

// 6502 Register
WORD PC;
BYTE SP;
BYTE F;
BYTE A;
BYTE X;
BYTE Y;

// The state of the IRQ pin
BYTE IRQ_State;

// Wiring of the IRQ pin
BYTE IRQ_Wiring;

// The state of the NMI pin
BYTE NMI_State;

// Wiring of the NMI pin
BYTE NMI_Wiring;

// The number of the clocks that it passed
WORD g_wPassedClocks;

#endif /* !K6502_ASM */

/*===================================================================*/
/*                                                                   */
/*                  6502 Reading/Writing Operation                   */
/*                                                                   */
/*===================================================================*/
#include "K6502_rw.h"

NES_DATA_AT( 0 )

/*===================================================================*/
/*                                                                   */
/*                K6502_Init() : Initialize K6502                    */
/*                                                                   */
/*===================================================================*/
void K6502_Init()
{
/*
 *  Initialize K6502
 *
 *  You must call this function only once at first.
 */

  // The establishment of the IRQ pin
  NMI_Wiring = NMI_State = 1;
  IRQ_Wiring = IRQ_State = 1;
}

/*===================================================================*/
/*                                                                   */
/*                K6502_Reset() : Reset a CPU                        */
/*                                                                   */
/*===================================================================*/
void K6502_Reset()
{
/*
 *  Reset a CPU
 *
 */

  // Reset Registers
  PC = K6502_ReadW( VECTOR_RESET );
  SP = 0xFF;
  A = X = Y = 0;
  F = FLAG_Z | FLAG_R | FLAG_I;

  // Set up the state of the Interrupt pin.
  NMI_State = NMI_Wiring;
  IRQ_State = IRQ_Wiring;

  // Reset Passed Clocks
  g_wPassedClocks = 0;
}

/*===================================================================*/
/*                                                                   */
/*    K6502_Set_Int_Wiring() : Set up wiring of the interrupt pin    */
/*                                                                   */
/*===================================================================*/
void K6502_Set_Int_Wiring( BYTE byNMI_Wiring, BYTE byIRQ_Wiring )
{
/*
 * Set up wiring of the interrupt pin
 *
 */

  NMI_Wiring = byNMI_Wiring;
  IRQ_Wiring = byIRQ_Wiring;
}

/*===================================================================*/
/*                                                                   */
/*  K6502_Step() :                                                   */
/*          Only the specified number of the clocks execute Op.      */
/*                                                                   */
/*===================================================================*/

/*
 *  The registers are local to K6502_Step ( the globals are loaded when it
 *  is entered and stored when it is left ), and so is the clock.
 *
 *  The program counter is a pointer into the memory the program runs
 *  from: the opcode and its operands are read through it. It is good
 *  inside a window ( pcLo, pcLen ) where three bytes can be read in a
 *  row, so not for the last two bytes of a bank; outside it the pointer
 *  is found again from the address ( K6502_MapPC ), which is also done
 *  after anything that may have switched a bank.
 *
 *  N and Z are kept as the last result ( nz ): Z is a zero low byte,
 *  N is bit 7 or bit 8 ( bit 8: N and Z set apart from a result, as PLP
 *  and BIT do ). f holds the other flags and never N or Z.
 */

#define LIKELY(x)    __builtin_expect( !!( x ), 1 )
#define UNLIKELY(x)  __builtin_expect( !!( x ), 0 )

/* What K6502_MapPC found */
static const BYTE *g_pbyMapLo;
static uintptr_t g_nMapLen;
static BYTE g_abyFetch[ 4 ];

/* The operand bytes of every opcode */
static const BYTE g_byOpLen[ 256 ] =
{
  0,1,0,0,1,1,1,0,0,1,0,0,2,2,2,0,
  1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0,
  2,1,0,0,1,1,1,0,0,1,0,0,2,2,2,0,
  1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0,
  0,1,0,0,1,1,1,0,0,1,0,0,2,2,2,0,
  1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0,
  0,1,0,0,1,1,1,0,0,1,0,0,2,2,2,0,
  1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0,
  1,1,1,0,1,1,1,0,0,1,0,0,2,2,2,0,
  1,1,0,0,1,1,1,0,0,2,0,0,0,2,0,0,
  1,1,1,0,1,1,1,0,0,1,0,0,2,2,2,0,
  1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0,
  1,1,1,0,1,1,1,0,0,1,0,0,2,2,2,0,
  1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0,
  1,1,1,0,1,1,1,0,0,1,0,0,2,2,2,0,
  1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0,
};

/* Where the instruction at wAddr is read from: a pointer into RAM, SRAM
   or a ROM bank ( and its window in g_pbyMapLo, g_nMapLen ), or, near
   the end of one or in the registers, a copy of the instruction read a
   byte at a time ( an empty window: the next one is looked up again ) */
static __attribute__((noinline)) const BYTE *K6502_MapPC( unsigned wAddr )
{
  const BYTE *pbyBase = NULL;
  unsigned nOff = 0, nLen = 0;

  if ( wAddr >= 0x8000 )
  {
    pbyBase = ROMBANK[ ( wAddr >> 13 ) & 3 ];
    nOff = wAddr & 0x1fff;
    nLen = 0x1ffe;
  }
  else
  if ( wAddr < 0x2000 )
  {
    pbyBase = RAM;
    nOff = wAddr & 0x7ff;
    nLen = 0x7fe;
  }
  else
  if ( wAddr >= 0x6000 )
  {
    pbyBase = ROM_SRAM ? SRAM : SRAMBANK;
    nOff = wAddr & 0x1fff;
    nLen = 0x1ffe;
  }

  if ( pbyBase != NULL && nOff < nLen )
  {
    g_pbyMapLo = pbyBase;
    g_nMapLen = nLen;
    return pbyBase + nOff;
  }

  BYTE byCode = K6502_Read( wAddr );
  g_abyFetch[ 0 ] = byCode;
  for ( unsigned nIdx = 1; nIdx <= g_byOpLen[ byCode ]; ++nIdx )
    g_abyFetch[ nIdx ] = K6502_Read( ( wAddr + nIdx ) & 0xffff );
  g_pbyMapLo = g_abyFetch;
  g_nMapLen = 0;
  return g_abyFetch;
}

#ifdef K6502_ASM

/*
 *  K6502_Step() is K6502_arm.S's ( the same core as the one below, by
 *  hand ). What it does not do itself:
 */
extern "C"
{

/* Where K6502_Step() reads its instructions from, as it keeps it */
struct K6502_Window
{
  const BYTE *pbyLo;          /* the window's first byte ( NULL: none ) */
  const BYTE *const *ppbySlot;/* where pbyLo was read from: while it is still there, the window is good */
  uintptr_t nOff;             /* a pointer into the window less its address */
  const BYTE *pbyLast;        /* the last byte an instruction may start at */
  uintptr_t nLen;             /* pbyLast + 1 - pbyLo ( 0: none ) */
};

static const BYTE *const g_pbyNoBank = NULL;

/* The instruction at wAddr, wherever it is ( K6502_Step() itself finds
   the ones in a ROM bank ): K6502_MapPC() and the window as above. With no
   window ( the copy of one instruction ) pbyLast is below the copy, and as
   far below a page's end as a window's is ( the low byte of an address
   is found from it ). */
NES_HOT_PIECE( far, 1472 )

NES_HOT_IN( far ) const BYTE *K6502_AsmMap( unsigned wAddr, K6502_Window *pWin )
{
  const BYTE *pbyPc = K6502_MapPC( wAddr );

  pWin->nOff = (uintptr_t)pbyPc - wAddr;
  pWin->nLen = g_nMapLen;
  if ( g_nMapLen != 0 )
  {
    pWin->pbyLo = g_pbyMapLo;
    pWin->pbyLast = g_pbyMapLo + g_nMapLen - 1;
    if ( wAddr >= 0x8000 )
      pWin->ppbySlot = (const BYTE *const *)&ROMBANK[ ( wAddr >> 13 ) & 3 ];
    else
    if ( wAddr < 0x2000 )
      pWin->ppbySlot = &pWin->pbyLo;     /* RAM stays where it is */
    else
      pWin->ppbySlot = &g_pbyNoBank;     /* the cartridge's RAM: looked up again after every far write */
  }
  else
  {
    pWin->pbyLo = NULL;
    pWin->ppbySlot = &g_pbyNoBank;
    pWin->pbyLast = pbyPc - 3 - ( wAddr & 0xff );
  }
  return pbyPc;
}

/* The registers, the mapper: everything that is not RAM or ROM, at
   wClocks of this K6502_Step() */
NES_HOT_IN( far ) unsigned K6502_AsmRead( unsigned wAddr, unsigned wClocks )
{
  g_wPassedClocks = wClocks;
  return K6502_Read( wAddr );
}

NES_HOT_IN( far ) void K6502_AsmWrite( unsigned wAddr, unsigned byData, unsigned wClocks )
{
  g_wPassedClocks = wClocks;
  K6502_Write( wAddr, byData );
}

}  /* extern "C" */

BYTE K6502_BusRead( WORD wAddr )
{
  return (BYTE)K6502_AsmRead( wAddr, g_wPassedClocks );
}

void K6502_BusWrite( WORD wAddr, BYTE byData )
{
  K6502_AsmWrite( wAddr, byData, g_wPassedClocks );
}

#else  /* !K6502_ASM */

/* The registers, the mapper: everything that is not RAM or ROM */
static __attribute__((noinline)) unsigned K6502_ReadFar( unsigned wAddr )
{
  return K6502_Read( wAddr );
}

static __attribute__((noinline)) void K6502_WriteFar( unsigned wAddr, unsigned byData )
{
  K6502_Write( wAddr, byData );
}

BYTE K6502_BusRead( WORD wAddr )
{
  return (BYTE)K6502_ReadFar( wAddr );
}

void K6502_BusWrite( WORD wAddr, BYTE byData )
{
  K6502_WriteFar( wAddr, byData );
}

// Clock Op.
#define CLK(a)   nLeft -= (a)
#define CLKNOW   ( (WORD)( wClocks - nLeft ) )

// Program counter
#define GETPC()  ( (unsigned)( (uintptr_t)pc - pcOff ) & 0xffff )
#define SETPC(a) pc = (const BYTE *)( pcOff + (uintptr_t)( a ) )

// Memory: a far write may switch banks, the pointer is then found again; of
// the reads only a mapper's own ( $4018-$5FFF ) could. The cartridge's RAM
// is read here as K6502_Read() reads it.
#define RD(a)    ( { unsigned _ra = (a); \
                     LIKELY( _ra < 0x2000 ) ? RAM[ _ra & 0x7ff ] : \
                     ( _ra & 0x8000 ) ? ROMBANK[ ( _ra >> 13 ) & 3 ][ _ra & 0x1fff ] : \
                     ( _ra >= 0x6000 ) ? ( ROM_SRAM ? SRAM : SRAMBANK )[ _ra & 0x1fff ] : \
                     ( _ra < 0x4000 ) ? ( g_wPassedClocks = CLKNOW, K6502_ReadFar( _ra ) ) : \
                     ( g_wPassedClocks = CLKNOW, pcLen = 0, K6502_ReadFar( _ra ) ); } )
#define WR(a,d)  { unsigned _wa = (a); \
                   if ( LIKELY( _wa < 0x2000 ) ) RAM[ _wa & 0x7ff ] = (d); \
                   else if ( ( _wa >> 13 ) == 3 && ROM_SRAM ) SRAM[ _wa & 0x1fff ] = (d); /* battery RAM: as K6502_Write() */ \
                   else { g_wPassedClocks = CLKNOW; pcLen = 0; K6502_WriteFar( _wa, (d) ); } }
#define ZPW(a)   ( { unsigned _za = (a); RAM[ _za ] | ( RAM[ ( _za + 1 ) & 0xff ] << 8 ); } )

// Addressing Op.
// Address
#define AA_ZP    ( *pc++ )
#define AA_ZPX   ( ( *pc++ + x ) & 0xff )
#define AA_ZPY   ( ( *pc++ + y ) & 0xff )
#define AA_ABS   ( pc += 2, pc[ -2 ] | ( pc[ -1 ] << 8 ) )
#define AA_ABSX  ( ( AA_ABS + x ) & 0xffff )
#define AA_ABSY  ( ( AA_ABS + y ) & 0xffff )
#define AA_IX    ZPW( ( *pc++ + x ) & 0xff )
#define AA_IY    ( ( ZPW( *pc++ ) + y ) & 0xffff )

// Data ( a clock more when an index crosses a page )
#define A_IMM    ( *pc++ )
#define A_ZP     RAM[ AA_ZP ]
#define A_ZPX    RAM[ AA_ZPX ]
#define A_ZPY    RAM[ AA_ZPY ]
#define A_ABS    RD( AA_ABS )
#define A_IDX(base,r) ( { unsigned _b = (base); unsigned _e = ( _b + (r) ) & 0xffff; CLK( ( ( _b ^ _e ) >> 8 ) & 1 ); RD( _e ); } )
#define A_ABSX   A_IDX( AA_ABS, x )
#define A_ABSY   A_IDX( AA_ABS, y )
#define A_IX     RD( AA_IX )
#define A_IY     A_IDX( ZPW( *pc++ ), y )

// Flag Op.
#define SETF(a)  f |= (a)
#define RSTF(a)  f &= ~(a)
#define GETF()   ( f | ( ( nz & 0x180 ) ? FLAG_N : 0 ) | ( ( nz & 0xff ) ? 0 : FLAG_Z ) )
#define PUTF(a)  { unsigned _f = (a); f = _f & ~( FLAG_N | FLAG_Z ); nz = ( ( _f & FLAG_N ) << 1 ) | ( ( _f & FLAG_Z ) ? 0 : 1 ); }

// Load & Store Op.
#define LD(r,v)   r = (v); nz = r;

// Stack Op.
#define PUSH(v)   { RAM[ BASE_STACK + sp ] = (v); sp = ( sp - 1 ) & 0xff; }
#define POP()     ( sp = ( sp + 1 ) & 0xff, RAM[ BASE_STACK + sp ] )

// Logical Op.
#define ORA(v)  a |= (v); nz = a;
#define AND(v)  a &= (v); nz = a;
#define EOR(v)  a ^= (v); nz = a;
#define BIT(v)  { unsigned _d = (v); f = ( f & ~FLAG_V ) | ( _d & FLAG_V ); nz = ( ( _d & 0x80 ) << 1 ) | ( ( _d & a ) ? 1 : 0 ); }
#define CMP(r,v) { unsigned _t = (r) - (v); f = ( f & ~FLAG_C ) | ( ~( _t >> 8 ) & 1 ); nz = _t & 0xff; }

// Math Op. (A D flag isn't being supported.)
#define ADC(v)  { unsigned _d = (v); unsigned _t = a + _d + ( f & FLAG_C ); unsigned _r = _t & 0xff; \
                  f = ( f & ~( FLAG_V | FLAG_C ) ) | ( _t >> 8 ) | ( ( ( ~( a ^ _d ) & ( a ^ _r ) ) >> 1 ) & FLAG_V ); \
                  a = _r; nz = _r; }
#define SBC(v)  { unsigned _d = (v); unsigned _t = a - _d - ( ~f & FLAG_C ); unsigned _r = _t & 0xff; \
                  f = ( f & ~( FLAG_V | FLAG_C ) ) | ( ~( _t >> 8 ) & 1 ) | ( ( ( ( a ^ _d ) & ( a ^ _r ) ) >> 1 ) & FLAG_V ); \
                  a = _r; nz = _r; }

// Shift Op. and the others that read, change and write: on d
#define M_ASL   f = ( f & ~FLAG_C ) | ( d >> 7 ); d = ( d << 1 ) & 0xff; nz = d;
#define M_LSR   f = ( f & ~FLAG_C ) | ( d & 1 ); d >>= 1; nz = d;
#define M_ROL   { unsigned _c = f & FLAG_C; f = ( f & ~FLAG_C ) | ( d >> 7 ); d = ( ( d << 1 ) | _c ) & 0xff; nz = d; }
#define M_ROR   { unsigned _c = f & FLAG_C; f = ( f & ~FLAG_C ) | ( d & 1 ); d = ( d >> 1 ) | ( _c << 7 ); nz = d; }
#define M_INC   d = ( d + 1 ) & 0xff; nz = d;
#define M_DEC   d = ( d - 1 ) & 0xff; nz = d;
#define RMW_ZP(addr,op)  { unsigned _ma = (addr); unsigned d = RAM[ _ma ]; op; RAM[ _ma ] = d; }
#define RMW(addr,op)     { unsigned _ma = (addr); unsigned d = RD( _ma ); op; WR( _ma, d ); }
#define RMW_A(op)        { unsigned d = a; op; a = d; }

// Jump Op.
#define BRA(c)  if ( c ) \
                { \
                  unsigned _p = (unsigned)( (uintptr_t)pc - pcOff ); \
                  int _o = (signed char)*pc; \
                  CLK( 3 + ( ( ( _p ^ ( _p + _o ) ) >> 8 ) & 1 ) ); \
                  pc += _o + 1; \
                } else { \
                  ++pc; \
                  CLK( 2 ); \
                } \
                break;

// An interrupt: to the vector with the address and the flags on the stack
#define INTERRUPT(vector) { unsigned _p = GETPC(); PUSH( _p >> 8 ); PUSH( _p & 0xff ); PUSH( GETF() & ~FLAG_B ); \
                            RSTF( FLAG_D ); SETF( FLAG_I ); \
                            _p = RD( vector ); _p |= RD( ( vector ) + 1 ) << 8; SETPC( _p ); }

void K6502_Step( WORD wClocks )
{
/*
 *  Only the specified number of the clocks execute Op.
 *
 *  Parameters
 *    WORD wClocks              (Read)
 *      The number of the clocks
 */

  // The registers
  unsigned a = A, x = X, y = Y, sp = SP;
  unsigned f = F & ~( FLAG_N | FLAG_Z );
  unsigned nz = ( ( F & FLAG_N ) << 1 ) | ( ( F & FLAG_Z ) ? 0 : 1 );

  // The clocks left to run
  int nLeft = (int)wClocks - (int)g_wPassedClocks;

  // The program counter: looked up before the first instruction
  const BYTE *pc = g_abyFetch;
  const BYTE *pcLo = g_abyFetch;
  uintptr_t pcLen = 0;
  uintptr_t pcOff = (uintptr_t)pc - PC;

  // Dispose of it if there is an interrupt requirement
  if ( NMI_State != NMI_Wiring )
  {
    // NMI Interrupt
    NMI_State = NMI_Wiring;
    CLK( 7 );
    INTERRUPT( VECTOR_NMI );
  }
  else
  if ( IRQ_State != IRQ_Wiring )
  {
    // IRQ Interrupt
    // Execute IRQ if an I flag isn't being set
    if ( !( f & FLAG_I ) )
    {
      IRQ_State = IRQ_Wiring;
      CLK( 7 );
      INTERRUPT( VECTOR_IRQ );
    }
  }

  // It has a loop until a constant clock passes
  while ( nLeft > 0 )
  {
    // Where the instruction is read from
    if ( UNLIKELY( (uintptr_t)( pc - pcLo ) >= pcLen ) )
    {
      unsigned wAddr = GETPC();
      pc = K6502_MapPC( wAddr );
      pcLo = g_pbyMapLo;
      pcLen = g_nMapLen;
      pcOff = (uintptr_t)pc - wAddr;
    }

    // Execute an instruction.
    switch ( *pc++ )
    {
      case 0x00:  // BRK
        {
          unsigned wAddr = ( GETPC() + 1 ) & 0xffff;
          PUSH( wAddr >> 8 ); PUSH( wAddr & 0xff ); SETF( FLAG_B ); PUSH( GETF() ); SETF( FLAG_I ); RSTF( FLAG_D );
          wAddr = RD( VECTOR_IRQ ); wAddr |= RD( VECTOR_IRQ + 1 ) << 8; SETPC( wAddr ); CLK( 7 );
        }
        break;

      case 0x01: ORA( A_IX ); CLK( 6 ); break;             // ORA (Zpg,X)
      case 0x05: ORA( A_ZP ); CLK( 3 ); break;             // ORA Zpg
      case 0x06: RMW_ZP( AA_ZP, M_ASL ); CLK( 5 ); break;  // ASL Zpg
      case 0x08: SETF( FLAG_B ); PUSH( GETF() ); CLK( 3 ); break;  // PHP
      case 0x09: ORA( A_IMM ); CLK( 2 ); break;            // ORA #Oper
      case 0x0A: RMW_A( M_ASL ); CLK( 2 ); break;          // ASL A
      case 0x0D: ORA( A_ABS ); CLK( 4 ); break;            // ORA Abs
      case 0x0E: RMW( AA_ABS, M_ASL ); CLK( 6 ); break;    // ASL Abs
      case 0x10: BRA( !( nz & 0x180 ) );                   // BPL Oper
      case 0x11: ORA( A_IY ); CLK( 5 ); break;             // ORA (Zpg),Y
      case 0x15: ORA( A_ZPX ); CLK( 4 ); break;            // ORA Zpg,X
      case 0x16: RMW_ZP( AA_ZPX, M_ASL ); CLK( 6 ); break; // ASL Zpg,X
      case 0x18: RSTF( FLAG_C ); CLK( 2 ); break;          // CLC
      case 0x19: ORA( A_ABSY ); CLK( 4 ); break;           // ORA Abs,Y
      case 0x1D: ORA( A_ABSX ); CLK( 4 ); break;           // ORA Abs,X
      case 0x1E: RMW( AA_ABSX, M_ASL ); CLK( 7 ); break;   // ASL Abs,X

      case 0x20:  // JSR Abs
        {
          unsigned wAddr = pc[ 0 ] | ( pc[ 1 ] << 8 );
          unsigned wRet = ( GETPC() + 1 ) & 0xffff;
          PUSH( wRet >> 8 ); PUSH( wRet & 0xff ); SETPC( wAddr ); CLK( 6 );
        }
        break;

      case 0x21: AND( A_IX ); CLK( 6 ); break;             // AND (Zpg,X)
      case 0x24: BIT( A_ZP ); CLK( 3 ); break;             // BIT Zpg
      case 0x25: AND( A_ZP ); CLK( 3 ); break;             // AND Zpg
      case 0x26: RMW_ZP( AA_ZP, M_ROL ); CLK( 5 ); break;  // ROL Zpg
      case 0x28: PUTF( POP() | FLAG_R ); CLK( 4 ); break;  // PLP
      case 0x29: AND( A_IMM ); CLK( 2 ); break;            // AND #Oper
      case 0x2A: RMW_A( M_ROL ); CLK( 2 ); break;          // ROL A
      case 0x2C: BIT( A_ABS ); CLK( 4 ); break;            // BIT Abs
      case 0x2D: AND( A_ABS ); CLK( 4 ); break;            // AND Abs
      case 0x2E: RMW( AA_ABS, M_ROL ); CLK( 6 ); break;    // ROL Abs
      case 0x30: BRA( nz & 0x180 );                        // BMI Oper
      case 0x31: AND( A_IY ); CLK( 5 ); break;             // AND (Zpg),Y
      case 0x35: AND( A_ZPX ); CLK( 4 ); break;            // AND Zpg,X
      case 0x36: RMW_ZP( AA_ZPX, M_ROL ); CLK( 6 ); break; // ROL Zpg,X
      case 0x38: SETF( FLAG_C ); CLK( 2 ); break;          // SEC
      case 0x39: AND( A_ABSY ); CLK( 4 ); break;           // AND Abs,Y
      case 0x3D: AND( A_ABSX ); CLK( 4 ); break;           // AND Abs,X
      case 0x3E: RMW( AA_ABSX, M_ROL ); CLK( 7 ); break;   // ROL Abs,X

      case 0x40:  // RTI
        {
          PUTF( POP() | FLAG_R );
          unsigned wAddr = POP(); wAddr |= POP() << 8; SETPC( wAddr ); CLK( 6 );
        }
        break;

      case 0x41: EOR( A_IX ); CLK( 6 ); break;             // EOR (Zpg,X)
      case 0x45: EOR( A_ZP ); CLK( 3 ); break;             // EOR Zpg
      case 0x46: RMW_ZP( AA_ZP, M_LSR ); CLK( 5 ); break;  // LSR Zpg
      case 0x48: PUSH( a ); CLK( 3 ); break;               // PHA
      case 0x49: EOR( A_IMM ); CLK( 2 ); break;            // EOR #Oper
      case 0x4A: RMW_A( M_LSR ); CLK( 2 ); break;          // LSR A

      case 0x4C:  // JMP Abs
        {
          unsigned wAddr = pc[ 0 ] | ( pc[ 1 ] << 8 );
          unsigned wSelf = ( GETPC() - 1 ) & 0xffff;
          SETPC( wAddr ); CLK( 3 );
          if ( wAddr == wSelf && nLeft > 0 )
          {
            // A jump to itself ( waiting for an interrupt ): all the jumps left
            nLeft -= ( ( nLeft + 2 ) / 3 ) * 3;
          }
        }
        break;

      case 0x4D: EOR( A_ABS ); CLK( 4 ); break;            // EOR Abs
      case 0x4E: RMW( AA_ABS, M_LSR ); CLK( 6 ); break;    // LSR Abs
      case 0x50: BRA( !( f & FLAG_V ) );                   // BVC
      case 0x51: EOR( A_IY ); CLK( 5 ); break;             // EOR (Zpg),Y
      case 0x55: EOR( A_ZPX ); CLK( 4 ); break;            // EOR Zpg,X
      case 0x56: RMW_ZP( AA_ZPX, M_LSR ); CLK( 6 ); break; // LSR Zpg,X

      case 0x58:  // CLI
        {
          unsigned byD0 = f;
          RSTF( FLAG_I ); CLK( 2 );
          if ( ( byD0 & FLAG_I ) && IRQ_State != IRQ_Wiring )
          {
            IRQ_State = IRQ_Wiring;
            CLK( 7 );
            INTERRUPT( VECTOR_IRQ );
          }
        }
        break;

      case 0x59: EOR( A_ABSY ); CLK( 4 ); break;           // EOR Abs,Y
      case 0x5D: EOR( A_ABSX ); CLK( 4 ); break;           // EOR Abs,X
      case 0x5E: RMW( AA_ABSX, M_LSR ); CLK( 7 ); break;   // LSR Abs,X

      case 0x60:  // RTS
        {
          unsigned wAddr = POP(); wAddr |= POP() << 8; SETPC( ( wAddr + 1 ) & 0xffff ); CLK( 6 );
        }
        break;

      case 0x61: ADC( A_IX ); CLK( 6 ); break;             // ADC (Zpg,X)
      case 0x65: ADC( A_ZP ); CLK( 3 ); break;             // ADC Zpg
      case 0x66: RMW_ZP( AA_ZP, M_ROR ); CLK( 5 ); break;  // ROR Zpg
      case 0x68: LD( a, POP() ); CLK( 4 ); break;          // PLA
      case 0x69: ADC( A_IMM ); CLK( 2 ); break;            // ADC #Oper
      case 0x6A: RMW_A( M_ROR ); CLK( 2 ); break;          // ROR A

      case 0x6C:  // JMP (Abs): the high byte from the same page
        {
          unsigned wAddr = AA_ABS;
          unsigned wTo = RD( wAddr );
          wTo |= RD( ( wAddr & 0xff ) == 0xff ? wAddr - 0xff : wAddr + 1 ) << 8;
          SETPC( wTo ); CLK( 5 );
        }
        break;

      case 0x6D: ADC( A_ABS ); CLK( 4 ); break;            // ADC Abs
      case 0x6E: RMW( AA_ABS, M_ROR ); CLK( 6 ); break;    // ROR Abs
      case 0x70: BRA( f & FLAG_V );                        // BVS
      case 0x71: ADC( A_IY ); CLK( 5 ); break;             // ADC (Zpg),Y
      case 0x75: ADC( A_ZPX ); CLK( 4 ); break;            // ADC Zpg,X
      case 0x76: RMW_ZP( AA_ZPX, M_ROR ); CLK( 6 ); break; // ROR Zpg,X
      case 0x78: SETF( FLAG_I ); CLK( 2 ); break;          // SEI
      case 0x79: ADC( A_ABSY ); CLK( 4 ); break;           // ADC Abs,Y
      case 0x7D: ADC( A_ABSX ); CLK( 4 ); break;           // ADC Abs,X
      case 0x7E: RMW( AA_ABSX, M_ROR ); CLK( 7 ); break;   // ROR Abs,X

      case 0x81: { unsigned wAddr = AA_IX; WR( wAddr, a ); } CLK( 6 ); break;    // STA (Zpg,X)
      case 0x84: RAM[ AA_ZP ] = y; CLK( 3 ); break;        // STY Zpg
      case 0x85: RAM[ AA_ZP ] = a; CLK( 3 ); break;        // STA Zpg
      case 0x86: RAM[ AA_ZP ] = x; CLK( 3 ); break;        // STX Zpg
      case 0x88: LD( y, ( y - 1 ) & 0xff ); CLK( 2 ); break;  // DEY
      case 0x8A: LD( a, x ); CLK( 2 ); break;              // TXA
      case 0x8C: { unsigned wAddr = AA_ABS; WR( wAddr, y ); } CLK( 4 ); break;   // STY Abs
      case 0x8D: { unsigned wAddr = AA_ABS; WR( wAddr, a ); } CLK( 4 ); break;   // STA Abs
      case 0x8E: { unsigned wAddr = AA_ABS; WR( wAddr, x ); } CLK( 4 ); break;   // STX Abs
      case 0x90: BRA( !( f & FLAG_C ) );                   // BCC
      case 0x91: { unsigned wAddr = AA_IY; WR( wAddr, a ); } CLK( 6 ); break;    // STA (Zpg),Y
      case 0x94: RAM[ AA_ZPX ] = y; CLK( 4 ); break;       // STY Zpg,X
      case 0x95: RAM[ AA_ZPX ] = a; CLK( 4 ); break;       // STA Zpg,X
      case 0x96: RAM[ AA_ZPY ] = x; CLK( 4 ); break;       // STX Zpg,Y
      case 0x98: LD( a, y ); CLK( 2 ); break;              // TYA
      case 0x99: { unsigned wAddr = AA_ABSY; WR( wAddr, a ); } CLK( 5 ); break;  // STA Abs,Y
      case 0x9A: sp = x; CLK( 2 ); break;                  // TXS
      case 0x9D: { unsigned wAddr = AA_ABSX; WR( wAddr, a ); } CLK( 5 ); break;  // STA Abs,X

      case 0xA0: LD( y, A_IMM ); CLK( 2 ); break;          // LDY #Oper
      case 0xA1: LD( a, A_IX ); CLK( 6 ); break;           // LDA (Zpg,X)
      case 0xA2: LD( x, A_IMM ); CLK( 2 ); break;          // LDX #Oper
      case 0xA4: LD( y, A_ZP ); CLK( 3 ); break;           // LDY Zpg
      case 0xA5: LD( a, A_ZP ); CLK( 3 ); break;           // LDA Zpg
      case 0xA6: LD( x, A_ZP ); CLK( 3 ); break;           // LDX Zpg
      case 0xA8: LD( y, a ); CLK( 2 ); break;              // TAY
      case 0xA9: LD( a, A_IMM ); CLK( 2 ); break;          // LDA #Oper
      case 0xAA: LD( x, a ); CLK( 2 ); break;              // TAX
      case 0xAC: LD( y, A_ABS ); CLK( 4 ); break;          // LDY Abs
      case 0xAD: LD( a, A_ABS ); CLK( 4 ); break;          // LDA Abs
      case 0xAE: LD( x, A_ABS ); CLK( 4 ); break;          // LDX Abs
      case 0xB0: BRA( f & FLAG_C );                        // BCS
      case 0xB1: LD( a, A_IY ); CLK( 5 ); break;           // LDA (Zpg),Y
      case 0xB4: LD( y, A_ZPX ); CLK( 4 ); break;          // LDY Zpg,X
      case 0xB5: LD( a, A_ZPX ); CLK( 4 ); break;          // LDA Zpg,X
      case 0xB6: LD( x, A_ZPY ); CLK( 4 ); break;          // LDX Zpg,Y
      case 0xB8: RSTF( FLAG_V ); CLK( 2 ); break;          // CLV
      case 0xB9: LD( a, A_ABSY ); CLK( 4 ); break;         // LDA Abs,Y
      case 0xBA: LD( x, sp ); CLK( 2 ); break;             // TSX
      case 0xBC: LD( y, A_ABSX ); CLK( 4 ); break;         // LDY Abs,X
      case 0xBD: LD( a, A_ABSX ); CLK( 4 ); break;         // LDA Abs,X
      case 0xBE: LD( x, A_ABSY ); CLK( 4 ); break;         // LDX Abs,Y

      case 0xC0: CMP( y, A_IMM ); CLK( 2 ); break;         // CPY #Oper
      case 0xC1: CMP( a, A_IX ); CLK( 6 ); break;          // CMP (Zpg,X)
      case 0xC4: CMP( y, A_ZP ); CLK( 3 ); break;          // CPY Zpg
      case 0xC5: CMP( a, A_ZP ); CLK( 3 ); break;          // CMP Zpg
      case 0xC6: RMW_ZP( AA_ZP, M_DEC ); CLK( 5 ); break;  // DEC Zpg
      case 0xC8: LD( y, ( y + 1 ) & 0xff ); CLK( 2 ); break;  // INY
      case 0xC9: CMP( a, A_IMM ); CLK( 2 ); break;         // CMP #Oper
      case 0xCA: LD( x, ( x - 1 ) & 0xff ); CLK( 2 ); break;  // DEX
      case 0xCC: CMP( y, A_ABS ); CLK( 4 ); break;         // CPY Abs
      case 0xCD: CMP( a, A_ABS ); CLK( 4 ); break;         // CMP Abs
      case 0xCE: RMW( AA_ABS, M_DEC ); CLK( 6 ); break;    // DEC Abs
      case 0xD0: BRA( nz & 0xff );                         // BNE
      case 0xD1: CMP( a, A_IY ); CLK( 5 ); break;          // CMP (Zpg),Y
      case 0xD5: CMP( a, A_ZPX ); CLK( 4 ); break;         // CMP Zpg,X
      case 0xD6: RMW_ZP( AA_ZPX, M_DEC ); CLK( 6 ); break; // DEC Zpg,X
      case 0xD8: RSTF( FLAG_D ); CLK( 2 ); break;          // CLD
      case 0xD9: CMP( a, A_ABSY ); CLK( 4 ); break;        // CMP Abs,Y
      case 0xDD: CMP( a, A_ABSX ); CLK( 4 ); break;        // CMP Abs,X
      case 0xDE: RMW( AA_ABSX, M_DEC ); CLK( 7 ); break;   // DEC Abs,X

      case 0xE0: CMP( x, A_IMM ); CLK( 2 ); break;         // CPX #Oper
      case 0xE1: SBC( A_IX ); CLK( 6 ); break;             // SBC (Zpg,X)
      case 0xE4: CMP( x, A_ZP ); CLK( 3 ); break;          // CPX Zpg
      case 0xE5: SBC( A_ZP ); CLK( 3 ); break;             // SBC Zpg
      case 0xE6: RMW_ZP( AA_ZP, M_INC ); CLK( 5 ); break;  // INC Zpg
      case 0xE8: LD( x, ( x + 1 ) & 0xff ); CLK( 2 ); break;  // INX
      case 0xE9: SBC( A_IMM ); CLK( 2 ); break;            // SBC #Oper
      case 0xEA: CLK( 2 ); break;                          // NOP
      case 0xEC: CMP( x, A_ABS ); CLK( 4 ); break;         // CPX Abs
      case 0xED: SBC( A_ABS ); CLK( 4 ); break;            // SBC Abs
      case 0xEE: RMW( AA_ABS, M_INC ); CLK( 6 ); break;    // INC Abs
      case 0xF0: BRA( !( nz & 0xff ) );                    // BEQ
      case 0xF1: SBC( A_IY ); CLK( 5 ); break;             // SBC (Zpg),Y
      case 0xF5: SBC( A_ZPX ); CLK( 4 ); break;            // SBC Zpg,X
      case 0xF6: RMW_ZP( AA_ZPX, M_INC ); CLK( 6 ); break; // INC Zpg,X
      case 0xF8: SETF( FLAG_D ); CLK( 2 ); break;          // SED
      case 0xF9: SBC( A_ABSY ); CLK( 4 ); break;           // SBC Abs,Y
      case 0xFD: SBC( A_ABSX ); CLK( 4 ); break;           // SBC Abs,X
      case 0xFE: RMW( AA_ABSX, M_INC ); CLK( 7 ); break;   // INC Abs,X

      /*-----------------------------------------------------------*/
      /*  Unlisted Instructions ( thanks to virtualnes )           */
      /*-----------------------------------------------------------*/

      case 0x1A: case 0x3A: case 0x5A: case 0x7A: case 0xDA: case 0xFA:  // NOP (Unofficial)
        CLK( 2 );
        break;

      case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2:  // DOP (CYCLES 2)
        pc++;
        CLK( 2 );
        break;

      case 0x04: case 0x44: case 0x64:  // DOP (CYCLES 3)
        pc++;
        CLK( 3 );
        break;

      case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4:  // DOP (CYCLES 4)
        pc++;
        CLK( 4 );
        break;

      case 0x0C: case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC:  // TOP
        pc += 2;
        CLK( 4 );
        break;

      default:   // Unknown Instruction
        CLK( 2 );
        break;

    }  /* end of switch */

  }  /* end of while ... */

  // The registers
  PC = GETPC();
  A = a; X = x; Y = y; SP = sp;
  F = GETF();

  // Correct the number of the clocks
  g_wPassedClocks = (WORD)( -nLeft );
}

#endif /* !K6502_ASM */
