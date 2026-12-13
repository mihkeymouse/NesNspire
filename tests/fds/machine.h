// tests/fds/machine.h: what the Disk System tests share (tests/fds_diff.cpp, tests/unit/fds_*_test.cpp):
// disks built in memory, a machine started with one, a call of one BIOS routine from a state made from a
// seed, and what the machine is like after it, to compare. The test includes tests/host_main.cpp (as
// host_main) before this file and is compiled with -include tests/fds/rw_log.h.
#ifndef FDS_MACHINE_H_INCLUDED
#define FDS_MACHINE_H_INCLUDED

#include "../../src/NES_Disk.h"
#include "../../src/InfoNES_Mapper.h"
#include "../../src/K6502.h"

extern WORD PC;
extern BYTE SP, F, A, X, Y;

/*-------------------------------------------------------------------*/
/*  Disks                                                            */
/*-------------------------------------------------------------------*/

enum { FDS_PRG = 0, FDS_CHR = 1, FDS_NT = 2 };

/* A side's first block ( 56 bytes ) at p; returns where the next block goes */
static BYTE *fds_put_header( BYTE *p, const char *pszGame, int nSide, int nDisk, int nBoot )
{
  memset( p, 0, 56 );
  p[ 0 ] = 1;
  memcpy( p + 1, "*NINTENDO-HVC*", 14 );
  p[ 15 ] = 0x01;                       /* the maker */
  memcpy( p + 16, pszGame, 3 );
  p[ 19 ] = ' ';
  p[ 20 ] = 0;                          /* the version */
  p[ 21 ] = (BYTE)nSide;
  p[ 22 ] = (BYTE)nDisk;
  p[ 23 ] = 0;
  p[ 24 ] = 0;
  p[ 25 ] = (BYTE)nBoot;                /* files with an ID up to this are loaded at power on */
  memset( p + 26, 0xff, 5 );
  return p + 56;
}

/* The block with the number of files */
static BYTE *fds_put_count( BYTE *p, int nFiles )
{
  p[ 0 ] = 2;
  p[ 1 ] = (BYTE)nFiles;
  return p + 2;
}

/* A file: its header block and its data block. nSays: the size its header gives, if not nSize */
static BYTE *fds_put_file( BYTE *p, int nNumber, int nId, const char *pszName, unsigned wAddr, int nKind,
                           const BYTE *pbyData, unsigned nSize, int nSays = -1 )
{
  unsigned nHeader = nSays < 0 ? nSize : (unsigned)nSays;
  p[ 0 ] = 3;
  p[ 1 ] = (BYTE)nNumber;
  p[ 2 ] = (BYTE)nId;
  memset( p + 3, ' ', 8 );
  memcpy( p + 3, pszName, strlen( pszName ) < 8 ? strlen( pszName ) : 8 );
  p[ 11 ] = (BYTE)wAddr;
  p[ 12 ] = (BYTE)( wAddr >> 8 );
  p[ 13 ] = (BYTE)nHeader;
  p[ 14 ] = (BYTE)( nHeader >> 8 );
  p[ 15 ] = (BYTE)nKind;
  p[ 16 ] = 4;
  if ( nSize )
    memcpy( p + 17, pbyData, nSize );
  return p + 17 + nSize;
}

/* A .fds file being made: a header or none, then the sides */
static BYTE fds_image[ 16 + DISK_MAX_SIDES * DISK_SIDE_BYTES + DISK_SIDE_BYTES ];
static size_t fds_image_size;

static BYTE *fds_image_begin( int nSides, int bHeader )
{
  memset( fds_image, 0, sizeof fds_image );
  if ( bHeader )
  {
    memcpy( fds_image, "FDS\x1a", 4 );
    fds_image[ 4 ] = (BYTE)nSides;
  }
  fds_image_size = ( bHeader ? 16 : 0 ) + (size_t)nSides * DISK_SIDE_BYTES;
  return fds_image + ( bHeader ? 16 : 0 );
}

/* Bytes that are the same wherever the test runs */
static unsigned fds_rand_state = 1;

static unsigned fds_rand()
{
  fds_rand_state ^= fds_rand_state << 13;
  fds_rand_state ^= fds_rand_state >> 17;
  fds_rand_state ^= fds_rand_state << 5;
  return fds_rand_state;
}

static void fds_rand_seed( unsigned nSeed )
{
  fds_rand_state = nSeed * 2654435761u + 0x9e3779b9u;
  if ( fds_rand_state == 0 )
    fds_rand_state = 1;
  for ( int n = 0; n < 8; ++n )
    fds_rand();
}

static void fds_rand_bytes( BYTE *p, size_t n )
{
  while ( n-- )
    *p++ = (BYTE)( fds_rand() >> 11 );
}

/*
 *  The disk most tests use, of two sides:
 *    side A ( "TST", disk 0, side 0; the files up to ID $20 are for power on ):
 *      0  ID $00  "FIRST"    $6000  300 bytes to memory
 *      1  ID $10  "PATTERNS" $0800  512 bytes to the pattern tables
 *      2  ID $20  "NAMES"    $2100   96 bytes to the name tables
 *      3  ID $30  "LOWMEM"   $0180  256 bytes to memory from below $0200, where nothing is loaded to: none of it is stored
 *      4  ID $30  "SAMEID"   $6400   40 bytes to memory: the same ID once more
 *      5  ID $40  "WRAP"     $FFF0   64 bytes to memory, past the top of it: read and not stored
 *      6  ID $50  "ONEBYTE"  $6800    1 byte
 *      7  ID $60  "BIG"      $7000 4096 bytes to memory
 *    and a file the side's number of files ( 8 ) does not count:
 *      8  ID $70  "HIDDEN"   $6900   16 bytes
 *    side B ( the same game and disk, side 1; power on files up to ID $0F ):
 *      0  ID $01  "SAVE"     $6A00   32 bytes to memory
 *      1  ID $02  "SIDEB"    $6B00  100 bytes to memory
 */
#define FDS_TEST_FILES_A  8

static void fds_test_disk( int bHeader = 1 )
{
  static BYTE abyData[ 4096 ];
  BYTE *p = fds_image_begin( 2, bHeader );
  BYTE *pSideB = p + DISK_SIDE_BYTES;

  fds_rand_seed( 20 );
  fds_rand_bytes( abyData, sizeof abyData );
  p = fds_put_header( p, "TST", 0, 0, 0x20 );
  p = fds_put_count( p, FDS_TEST_FILES_A );
  p = fds_put_file( p, 0, 0x00, "FIRST", 0x6000, FDS_PRG, abyData, 300 );
  p = fds_put_file( p, 1, 0x10, "PATTERNS", 0x0800, FDS_CHR, abyData + 300, 512 );
  p = fds_put_file( p, 2, 0x20, "NAMES", 0x2100, FDS_NT, abyData + 812, 96 );
  p = fds_put_file( p, 3, 0x30, "LOWMEM", 0x0180, FDS_PRG, abyData + 908, 256 );
  p = fds_put_file( p, 4, 0x30, "SAMEID", 0x6400, FDS_PRG, abyData + 1164, 40 );
  p = fds_put_file( p, 5, 0x40, "WRAP", 0xfff0, FDS_PRG, abyData + 1204, 64 );
  p = fds_put_file( p, 6, 0x50, "ONEBYTE", 0x6800, FDS_PRG, abyData + 1268, 1 );
  p = fds_put_file( p, 7, 0x60, "BIG", 0x7000, FDS_PRG, abyData, 4096 );
  p = fds_put_file( p, 8, 0x70, "HIDDEN", 0x6900, FDS_PRG, abyData + 1300, 16 );

  p = fds_put_header( pSideB, "TST", 1, 0, 0x0f );
  p = fds_put_count( p, 2 );
  p = fds_put_file( p, 0, 0x01, "SAVE", 0x6a00, FDS_PRG, abyData + 1400, 32 );
  p = fds_put_file( p, 1, 0x02, "SIDEB", 0x6b00, FDS_PRG, abyData + 1500, 100 );
}

/*-------------------------------------------------------------------*/
/*  The list of writes to registers                                  */
/*-------------------------------------------------------------------*/

struct FdsWrite
{
  WORD wAddr;
  BYTE byData;
};

#ifndef FDS_LOG_MAX
#define FDS_LOG_MAX   8192
#endif

static FdsWrite fds_log[ FDS_LOG_MAX ];
static unsigned fds_log_count;      /* all there were, also those FDS_LOG_MAX had no room for */
static int fds_log_reading = 1;     /* $4025 as last written has the drive read */

/* A test's two marks in time: writes to $4018 ( nothing is there ). The CPU's clocks from the first to
   the second, 0 without two */
#define FDS_MARK          0x4018
static unsigned fds_marks;
static unsigned long long fds_mark_at;
static unsigned fds_mark_clocks;

/* The CPU's clock now: the scanlines run ( frame_no counts from the one where the pads are read,
   SCAN_VBLANK_START ) of STEP_PER_SCANLINE clocks, and the clocks into this one ( a scanline with the
   sprite #0 hit is run in two pieces: PPU_SliceClock is where the second starts ) */
static unsigned long long fds_clock()
{
  unsigned nLine = ( PPU_Scanline + SCAN_VBLANK_END + 1 - SCAN_VBLANK_START ) % ( SCAN_VBLANK_END + 1 );
  return ( (unsigned long long)frame_no * ( SCAN_VBLANK_END + 1 ) + nLine ) * STEP_PER_SCANLINE +
         PPU_SliceClock + g_wPassedClocks;
}

void fds_log_write( unsigned wAddr, unsigned byData )
{
  if ( wAddr == FDS_MARK )
  {
    unsigned long long n = fds_clock();
    if ( fds_marks++ == 0 )
      fds_mark_at = n;
    else
    if ( fds_marks == 2 )
      fds_mark_clocks = (unsigned)( n - fds_mark_at );
  }
  /* Not the emulator's own: how its BIOS routines are called */
  if ( wAddr == 0x402e )
    return;
  /* A real BIOS writes A to $4024 with every byte it reads too, where it
     does nothing; the emulator's leaves that out */
  if ( wAddr == 0x4024 && fds_log_reading )
    return;
  if ( wAddr == 0x4025 )
    fds_log_reading = ( byData & 0x04 ) != 0;
  if ( fds_log_count < FDS_LOG_MAX )
  {
    fds_log[ fds_log_count ].wAddr = (WORD)wAddr;
    fds_log[ fds_log_count ].byData = (BYTE)byData;
  }
  ++fds_log_count;
}

/*-------------------------------------------------------------------*/
/*  The machine                                                      */
/*-------------------------------------------------------------------*/

/* A real BIOS' 8K to run in the place of the emulator's own, or NULL */
static const BYTE *fds_bios;

/* The machine started with the disk in fds_image, as a game finds it
   when the BIOS has started it. 0, or -1 with *ppszError if the image is
   not taken. */
static int fds_machine( const char **ppszError = NULL )
{
  const char *pszError;

  free( ROM );
  ROM = NULL;
  pszError = InfoNES_ReadRomImage( fds_image, fds_image_size );
  if ( ppszError )
    *ppszError = pszError;
  if ( pszError )
    return -1;
  InfoNES_Init();
  InfoNES_SetupChrCache();
  if ( InfoNES_Reset() < 0 )
    return -1;
  if ( fds_bios )
  {
    memcpy( NesDisk_Bios(), fds_bios, 0x2000 );
    K6502_Reset();
  }
  NesDisk_AutoSide( 0 );
  APU_Mute = 1;
  FrameSkip = 0x7fff;
  frame_no = 0;
  quit = 0;
  return 0;
}

static void fds_frames( int nFrames )
{
  frames_to_run = frame_no + nFrames;
  quit = 0;
  InfoNES_Cycle();
}

/* Where the test's own code is */
#define FDS_CALL_AT   0xde00
#define FDS_IDLE_AT   0xdef0        /* a jump to itself: the machine waiting */
#define FDS_RTI_AT    0xdef8        /* what the game's interrupt vectors point at */

static void fds_poke( unsigned wAddr, BYTE byData )
{
  if ( wAddr < 0x2000 )
    RAM[ wAddr & 0x7ff ] = byData;
  else
  if ( wAddr >= 0x6000 && wAddr < 0x8000 )
    SRAM[ wAddr - 0x6000 ] = byData;
  else
  if ( wAddr >= 0x8000 && wAddr < 0xe000 )
    DRAM[ wAddr - 0x8000 ] = byData;
}

static BYTE fds_peek( unsigned wAddr )
{
  if ( wAddr < 0x2000 )
    return RAM[ wAddr & 0x7ff ];
  if ( wAddr >= 0x6000 && wAddr < 0x8000 )
    return SRAM[ wAddr - 0x6000 ];
  if ( wAddr >= 0x8000 && wAddr < 0xe000 )
    return DRAM[ wAddr - 0x8000 ];
  return NesDisk_Bios()[ wAddr - 0xe000 ];
}

static void fds_poke_bytes( unsigned wAddr, const BYTE *p, unsigned n )
{
  while ( n-- )
    fds_poke( wAddr++, *p++ );
}

/* The machine's memory and registers from a seed: all of the memory a
   game has random, the registers as the BIOS' reset code leaves them
   ( the drive stopped, the adapter on, no interrupt asked for ), and the
   BIOS' copies of them in the zero page saying the same. The NMI is off
   unless bNmi. */
static void fds_state( unsigned nSeed, int bNmi = 0 )
{
  BYTE by2000, by2001;

  fds_rand_seed( nSeed );
  fds_rand_bytes( RAM, 0x800 );
  fds_rand_bytes( SRAM, 0x2000 );
  fds_rand_bytes( DRAM, 0x6000 );
  fds_rand_bytes( PPURAM, 0x3f00 );
  fds_rand_bytes( SPRRAM, SPRRAM_SIZE );
  InfoNES_StateLoaded();

  by2000 = (BYTE)( ( fds_rand() & 0x3c ) | ( bNmi ? 0x80 : 0 ) );
  by2001 = (BYTE)( fds_rand() & 0xfe );
  K6502_BusWrite( 0x2000, by2000 );
  K6502_BusWrite( 0x2001, by2001 );
  K6502_BusWrite( 0x4017, 0xc0 );
  K6502_BusWrite( 0x4015, 0x0f );
  K6502_BusWrite( 0x4016, 0x00 );
  K6502_BusWrite( 0x4022, 0x00 );
  K6502_BusWrite( 0x4023, 0x00 );
  K6502_BusWrite( 0x4023, 0x83 );
  K6502_BusWrite( 0x4025, 0x2e );
  K6502_BusWrite( 0x4026, 0xff );
  RAM[ 0xff ] = by2000;
  RAM[ 0xfe ] = by2001;
  RAM[ 0xfb ] = 0x00;
  RAM[ 0xfa ] = 0x2e;
  RAM[ 0xf9 ] = 0xff;
  /* Whose the interrupts are: the game's own by one of its vectors, or
     the BIOS' */
  RAM[ 0x100 ] = (BYTE)( fds_rand() & 0xc0 );
  RAM[ 0x101 ] = (BYTE)( fds_rand() & 0xc0 );

  /* The game's vectors: all at an RTI */
  for ( unsigned w = 0xdff6; w < 0xe000; w += 2 )
  {
    fds_poke( w, (BYTE)FDS_RTI_AT );
    fds_poke( w + 1, (BYTE)( FDS_RTI_AT >> 8 ) );
  }
  fds_poke( FDS_RTI_AT, 0x40 );
  fds_poke( FDS_IDLE_AT, 0x4c );
  fds_poke( FDS_IDLE_AT + 1, (BYTE)FDS_IDLE_AT );
  fds_poke( FDS_IDLE_AT + 2, (BYTE)( FDS_IDLE_AT >> 8 ) );

  /* A frame of waiting, so the pads are the test's and both kinds of BIOS
     start at the same place in the frame */
  PC = FDS_IDLE_AT;
  SP = 0xff;
  F = 0x24;
  fds_frames( 1 );
  fds_log_count = 0;
  fds_log_reading = 1;
  fds_marks = 0;
  fds_mark_clocks = 0;
}

/* Where a call ends: 16 jumps to themselves, FDS_DONE_AT + 3 * n. A call
   that returns ends at the first; the others are for routines that go
   somewhere ( a jump table ) */
#define FDS_DONE_AT   0xde80
#define FDS_DONES     16

struct FdsCall
{
  BYTE a, x, y, p, s;         /* the registers when the code starts */
  BYTE abyCode[ 96 ];         /* the test's code at FDS_CALL_AT */
  int nCode;
};

static void fds_emit( FdsCall *pCall, BYTE by )
{
  if ( pCall->nCode < (int)sizeof pCall->abyCode )
    pCall->abyCode[ pCall->nCode++ ] = by;
}

static void fds_emit_word( FdsCall *pCall, unsigned w )
{
  fds_emit( pCall, (BYTE)w );
  fds_emit( pCall, (BYTE)( w >> 8 ) );
}

static void fds_emit_jsr( FdsCall *pCall, unsigned wAddr )
{
  fds_emit( pCall, 0x20 );
  fds_emit_word( pCall, wAddr );
}

static void fds_emit_lda( FdsCall *pCall, BYTE by )
{
  fds_emit( pCall, 0xa9 );
  fds_emit( pCall, by );
}

/* STA to an address of the memory */
static void fds_emit_sta( FdsCall *pCall, unsigned wAddr )
{
  fds_emit( pCall, 0x8d );
  fds_emit_word( pCall, wAddr );
}

/* The end: a jump to the n-th place to end at */
static void fds_emit_done( FdsCall *pCall, int n = 0 )
{
  fds_emit( pCall, 0x4c );
  fds_emit_word( pCall, FDS_DONE_AT + 3 * n );
}

/* The test's code run until it is at one of the places to end at.
   Returns the frames it took, or -1 if it was not over after nMaxFrames. */
static int fds_call( const FdsCall *pCall, int nMaxFrames )
{
  fds_poke_bytes( FDS_CALL_AT, pCall->abyCode, (unsigned)pCall->nCode );
  for ( int n = 0; n < FDS_DONES; ++n )
  {
    fds_poke( FDS_DONE_AT + 3 * n, 0x4c );
    fds_poke( FDS_DONE_AT + 3 * n + 1, (BYTE)( FDS_DONE_AT + 3 * n ) );
    fds_poke( FDS_DONE_AT + 3 * n + 2, (BYTE)( ( FDS_DONE_AT + 3 * n ) >> 8 ) );
  }

  PC = FDS_CALL_AT;
  A = pCall->a;
  X = pCall->x;
  Y = pCall->y;
  F = pCall->p | 0x20;
  SP = pCall->s;
  for ( int n = 1; n <= nMaxFrames; ++n )
  {
    fds_frames( 1 );
    if ( PC >= FDS_DONE_AT && PC < FDS_DONE_AT + 3 * FDS_DONES && ( PC - FDS_DONE_AT ) % 3 == 0 )
      return n;
  }
  return -1;
}

/*-------------------------------------------------------------------*/
/*  What the machine is like afterwards                              */
/*-------------------------------------------------------------------*/

#define FDS_KEEP_SIDES  2
#ifndef FDS_KEEP_LOG
#define FDS_KEEP_LOG    4096   /* ( what is past these counts only by its number ) */
#endif

struct FdsOutcome
{
  int nFrames;
  WORD wPc;
  BYTE a, x, y, p, s;
  BYTE abyRam[ 0x800 ];
  BYTE abySram[ 0x2000 ];
  BYTE abyDram[ 0x6000 ];
  BYTE abyPpu[ PPURAM_SIZE ];
  BYTE abySpr[ SPRRAM_SIZE ];
  BYTE abyDisk[ FDS_KEEP_SIDES * DISK_SIDE_BYTES ];
  WORD wPpuAddr, wPpuTemp;
  BYTE byPpuR0, byPpuR1, byPpuR3, byPpuR7, byPpuLatch;
  BYTE bySide;
  BYTE byUnknown;             /* calls the emulator's BIOS did not know */
  unsigned nMarkClocks;       /* from the test's first write to $4018 to its second */
  unsigned nWrites;
  FdsWrite aWrites[ FDS_KEEP_LOG ];
};

static void fds_outcome( FdsOutcome *pOut, int nFrames )
{
  int nSides = NesDisk_Sides() < FDS_KEEP_SIDES ? NesDisk_Sides() : FDS_KEEP_SIDES;

  memset( pOut, 0, sizeof *pOut );
  pOut->nFrames = nFrames;
  pOut->wPc = PC;
  pOut->a = A;
  pOut->x = X;
  pOut->y = Y;
  pOut->p = F & 0xcf;       /* ( bits 4 and 5 are no flags of the CPU's: they are only in what PHP and an interrupt push ) */
  pOut->s = SP;
  memcpy( pOut->abyRam, RAM, 0x800 );
  /* What is on the stack's page below the stack pointer is nobody's: a
     real BIOS leaves its own calls' return addresses there */
  if ( SP >= 4 )
    memset( pOut->abyRam + 0x104, 0, (size_t)SP - 3 );    /* ( $0100-$0103 are the BIOS' variables ) */
  memcpy( pOut->abySram, SRAM, 0x2000 );
  memcpy( pOut->abyDram, DRAM, 0x6000 );
  memcpy( pOut->abyPpu, PPURAM, PPURAM_SIZE );
  memcpy( pOut->abySpr, SPRRAM, SPRRAM_SIZE );
  memcpy( pOut->abyDisk, NesDisk_Data( 0 ), (size_t)nSides * DISK_SIDE_BYTES );
  pOut->wPpuAddr = PPU_Addr;
  pOut->wPpuTemp = PPU_Temp;
  pOut->byPpuR0 = PPU_R0;
  pOut->byPpuR1 = PPU_R1;
  pOut->byPpuR3 = PPU_R3;
  pOut->byPpuR7 = PPU_R7;
  pOut->byPpuLatch = PPU_Latch_Flag;
  pOut->bySide = (BYTE)NesDisk_Side();
  pOut->byUnknown = (BYTE)( NesDisk_UnknownCalls( NULL ) != 0 );
  pOut->nMarkClocks = fds_mark_clocks;
  pOut->nWrites = fds_log_count;
  memcpy( pOut->aWrites, fds_log, sizeof pOut->aWrites );
}

/* One number for all of it but the time it took */
static unsigned fds_digest( const FdsOutcome *pOut )
{
  unsigned h = 2166136261u;
  const BYTE *p = (const BYTE *)&pOut->wPc;
  const BYTE *pEnd = (const BYTE *)pOut + offsetof( FdsOutcome, nWrites );
  unsigned nKept = pOut->nWrites < FDS_KEEP_LOG ? pOut->nWrites : FDS_KEEP_LOG;

  h = ( h ^ pOut->wPc ) * 16777619u;
  h = ( h ^ pOut->a ) * 16777619u;
  h = ( h ^ pOut->x ) * 16777619u;
  h = ( h ^ pOut->y ) * 16777619u;
  h = ( h ^ pOut->p ) * 16777619u;
  h = ( h ^ pOut->s ) * 16777619u;
  for ( p = pOut->abyRam; p < pEnd && p < (const BYTE *)&pOut->wPpuAddr; ++p )
    h = ( h ^ *p ) * 16777619u;
  h = ( h ^ pOut->wPpuAddr ) * 16777619u;
  h = ( h ^ pOut->wPpuTemp ) * 16777619u;
  h = ( h ^ pOut->byPpuR0 ) * 16777619u;
  h = ( h ^ pOut->byPpuR1 ) * 16777619u;
  h = ( h ^ pOut->byPpuR3 ) * 16777619u;
  h = ( h ^ pOut->byPpuR7 ) * 16777619u;
  h = ( h ^ pOut->byPpuLatch ) * 16777619u;
  h = ( h ^ pOut->bySide ) * 16777619u;
  h = ( h ^ pOut->nMarkClocks ) * 16777619u;
  h = ( h ^ pOut->nWrites ) * 16777619u;
  for ( unsigned n = 0; n < nKept; ++n )
  {
    h = ( h ^ pOut->aWrites[ n ].wAddr ) * 16777619u;
    h = ( h ^ pOut->aWrites[ n ].byData ) * 16777619u;
  }
  return h;
}

static int fds_diff_bytes( const char *pszWhat, unsigned wBase, const BYTE *pA, const BYTE *pB, size_t n, int nShow )
{
  int nDiff = 0;
  for ( size_t i = 0; i < n; ++i )
    if ( pA[ i ] != pB[ i ] && nDiff++ < nShow )
      printf( "    %s $%04X: %02X, the reference %02X\n", pszWhat, (unsigned)( wBase + i ), pA[ i ], pB[ i ] );
  if ( nDiff > nShow )
    printf( "    %s: %d bytes differ\n", pszWhat, nDiff );
  return nDiff;
}

/* What differs between the two, printed; the number of kinds of difference */
static int fds_compare( const FdsOutcome *pMine, const FdsOutcome *pRef, int nShow = 6 )
{
  int nDiff = 0;
  unsigned n, nKept;

#define FDS_FIELD( f, name ) \
  if ( pMine->f != pRef->f ) { ++nDiff; printf( "    %s: %02X, the reference %02X\n", name, (unsigned)pMine->f, (unsigned)pRef->f ); }
  FDS_FIELD( wPc, "PC" )
  FDS_FIELD( a, "A" )
  FDS_FIELD( x, "X" )
  FDS_FIELD( y, "Y" )
  FDS_FIELD( p, "flags" )
  FDS_FIELD( s, "S" )
  FDS_FIELD( wPpuAddr, "the PPU's address" )
  FDS_FIELD( wPpuTemp, "the PPU's other address" )
  FDS_FIELD( byPpuR0, "$2000" )
  FDS_FIELD( byPpuR1, "$2001" )
  FDS_FIELD( byPpuR3, "$2003" )
  FDS_FIELD( byPpuR7, "$2007's buffer" )
  FDS_FIELD( byPpuLatch, "the PPU's first/second write" )
  FDS_FIELD( bySide, "the side in the drive" )
  FDS_FIELD( nMarkClocks, "clocks between the two marks" )
#undef FDS_FIELD
  nDiff += fds_diff_bytes( "memory", 0, pMine->abyRam, pRef->abyRam, 0x800, nShow ) != 0;
  nDiff += fds_diff_bytes( "memory", 0x6000, pMine->abySram, pRef->abySram, 0x2000, nShow ) != 0;
  nDiff += fds_diff_bytes( "memory", 0x8000, pMine->abyDram, pRef->abyDram, 0x6000, nShow ) != 0;
  nDiff += fds_diff_bytes( "picture memory", 0, pMine->abyPpu, pRef->abyPpu, PPURAM_SIZE, nShow ) != 0;
  nDiff += fds_diff_bytes( "sprite memory", 0, pMine->abySpr, pRef->abySpr, SPRRAM_SIZE, nShow ) != 0;
  nDiff += fds_diff_bytes( "disk", 0, pMine->abyDisk, pRef->abyDisk, sizeof pMine->abyDisk, nShow ) != 0;

  nKept = pMine->nWrites < pRef->nWrites ? pMine->nWrites : pRef->nWrites;
  if ( nKept > FDS_KEEP_LOG )
    nKept = FDS_KEEP_LOG;
  for ( n = 0; n < nKept; ++n )
    if ( pMine->aWrites[ n ].wAddr != pRef->aWrites[ n ].wAddr || pMine->aWrites[ n ].byData != pRef->aWrites[ n ].byData )
      break;
  if ( n < nKept || pMine->nWrites != pRef->nWrites )
  {
    ++nDiff;
    printf( "    register writes: %u, the reference %u; the same up to number %u\n", pMine->nWrites, pRef->nWrites, n );
    for ( unsigned i = n > 3 ? n - 3 : 0; i < n + 5; ++i )
    {
      printf( "      %4u:", i );
      if ( i < pMine->nWrites && i < FDS_KEEP_LOG )
        printf( " $%04X=%02X", pMine->aWrites[ i ].wAddr, pMine->aWrites[ i ].byData );
      else
        printf( "    -    " );
      if ( i < pRef->nWrites && i < FDS_KEEP_LOG )
        printf( "   the reference $%04X=%02X", pRef->aWrites[ i ].wAddr, pRef->aWrites[ i ].byData );
      printf( "\n" );
    }
  }
  return nDiff;
}

#endif /* !FDS_MACHINE_H_INCLUDED */
