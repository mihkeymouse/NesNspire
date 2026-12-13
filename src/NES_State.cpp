/*===================================================================*/
/*                                                                   */
/*  NES_State.cpp : the machine's state to a file and back           */
/*                                                                   */
/*===================================================================*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "InfoNES.h"
#include "InfoNES_Mapper.h"
#include "K6502.h"
#include "NES_State.h"
#include "NES_Disk.h"

/* 6502 registers ( K6502.cpp ) */
extern WORD PC;
extern BYTE SP, F, A, X, Y;
extern BYTE IRQ_State, IRQ_Wiring, NMI_State, NMI_Wiring;
extern WORD g_wPassedClocks;
extern int SpriteJustHit;

/* The mapper's variables: all of InfoNES_Mapper.cpp's, between these two */
extern BYTE MapperStateBegin[];
extern BYTE MapperStateEnd[];

#define STATE_MAGIC    "NESNSTAT"
#define STATE_VERSION  2

/* A pointer into one of the machine's memories */
enum { PTR_NONE, PTR_ROM, PTR_SRAM, PTR_PPURAM, PTR_VROM, PTR_MAPPER };
struct PtrRef
{
  uint32_t region;
  uint32_t offset;
};

struct StateHeader
{
  char magic[ 8 ];
  uint32_t version;
  uint32_t time;
  uint32_t rom_size, vrom_size, mapper;   // the cassette it belongs to
  uint32_t rom_sum;
  uint32_t mapper_bytes;                  // the mapper's variables, as this build has them
  uint32_t packed_bytes;                  // what follows the picture
  uint32_t packed_sum;
  uint32_t reserved[ 3 ];
};

struct CoreState
{
  uint32_t PC, SP, F, A, X, Y;
  uint32_t IRQ_State, IRQ_Wiring, NMI_State, NMI_Wiring, g_wPassedClocks;
  uint32_t PPU_R0, PPU_R1, PPU_R2, PPU_R3, PPU_R7;
  uint32_t PPU_Scr_V, PPU_Scr_V_Next, PPU_Scr_V_Byte, PPU_Scr_V_Byte_Next, PPU_Scr_V_Bit, PPU_Scr_V_Bit_Next;
  uint32_t PPU_Scr_H, PPU_Scr_H_Next, PPU_Scr_H_Byte, PPU_Scr_H_Byte_Next, PPU_Scr_H_Bit, PPU_Scr_H_Bit_Next;
  uint32_t PPU_Latch_Flag, PPU_Addr, PPU_Temp, PPU_Increment, PPU_Scanline;
  uint32_t PPU_NameTableBank, byVramWriteEnable, PPU_SP_Height;
  int32_t  SpriteJustHit;
  uint32_t FrameIRQ_Enable, FrameStep;
  uint32_t PAD1_Latch, PAD2_Latch, PAD_System, PAD1_Bit, PAD2_Bit;
  PtrRef rom_bank[ 4 ];
  PtrRef sram_bank;
  PtrRef ppu_bank[ 16 ];
  uint32_t PPU_NameTableBank_Next, PPU_Addr_Set_Blank;
  uint32_t reserved[ 6 ];
};

static uint32_t Sum( uint32_t dwSum, const BYTE *pbyData, size_t nBytes )
{
  // FNV-1a
  for ( size_t n = 0; n < nBytes; ++n )
    dwSum = ( dwSum ^ pbyData[ n ] ) * 16777619u;
  return dwSum;
}

static uint32_t RomSum()
{
  // The first and the last 4 KB of the program ROM
  uint32_t dwSize = (uint32_t)NesHeader.byRomSize * 0x4000;
  uint32_t dwSum = 2166136261u;
  if ( ROM == NULL || dwSize < 0x2000 )
    return 0;
  dwSum = Sum( dwSum, ROM, 0x1000 );
  return Sum( dwSum, ROM + dwSize - 0x1000, 0x1000 );
}

static size_t MapperBytes() { return (size_t)( MapperStateEnd - MapperStateBegin ); }

static int EncodePtr( const BYTE *pby, PtrRef *pRef )
{
  struct { int region; const BYTE *base; size_t size; } aRegions[] =
  {
    { PTR_ROM, ROM, (size_t)NesHeader.byRomSize * 0x4000 },
    { PTR_VROM, VROM, (size_t)NesHeader.byVRomSize * 0x2000 },
    { PTR_SRAM, SRAM, SRAM_SIZE },
    { PTR_PPURAM, PPURAM, PPURAM_SIZE },
    { PTR_MAPPER, MapperStateBegin, MapperBytes() },
  };

  pRef->region = PTR_NONE;
  pRef->offset = 0;
  if ( pby == NULL )
    return 0;
  for ( unsigned n = 0; n < sizeof aRegions / sizeof aRegions[ 0 ]; ++n )
  {
    if ( aRegions[ n ].base != NULL && pby >= aRegions[ n ].base && pby < aRegions[ n ].base + aRegions[ n ].size )
    {
      pRef->region = aRegions[ n ].region;
      pRef->offset = (uint32_t)( pby - aRegions[ n ].base );
      return 0;
    }
  }
  return -1;
}

/* A pointer back, if there are nBytes of the memory from it on */
static int DecodePtr( const PtrRef *pRef, size_t nBytes, BYTE **ppby )
{
  BYTE *pbyBase = NULL;
  size_t nSize = 0;

  switch ( pRef->region )
  {
    case PTR_NONE:   *ppby = NULL; return 0;
    case PTR_ROM:    pbyBase = ROM; nSize = (size_t)NesHeader.byRomSize * 0x4000; break;
    case PTR_VROM:   pbyBase = VROM; nSize = (size_t)NesHeader.byVRomSize * 0x2000; break;
    case PTR_SRAM:   pbyBase = SRAM; nSize = SRAM_SIZE; break;
    case PTR_PPURAM: pbyBase = PPURAM; nSize = PPURAM_SIZE; break;
    case PTR_MAPPER: pbyBase = MapperStateBegin; nSize = MapperBytes(); break;
    default: return -1;
  }
  if ( pbyBase == NULL || pRef->offset > nSize || nSize - pRef->offset < nBytes )
    return -1;
  *ppby = pbyBase + pRef->offset;
  return 0;
}

/*-------------------------------------------------------------------*/
/*  A file whole, in one call to the OS each way. The calculator's   */
/*  file system makes every call costly, whatever its size: a state  */
/*  used to go out in a dozen writes and a seek, and came back in    */
/*  two passes of hundreds of reads ( one to sum it, one to unpack   */
/*  it ). Now it is made in memory and written once, and read once   */
/*  into memory, summed and unpacked there.                          */
/*-------------------------------------------------------------------*/

static int WriteWhole( const char *pszPath, const BYTE *pbyData, size_t nBytes )
{
  FILE *fp = fopen( pszPath, "wb" );
  if ( fp == NULL )
    return -1;
  setvbuf( fp, NULL, _IONBF, 0 );   // straight from pbyData to the OS: one write
  int bOk = fwrite( pbyData, 1, nBytes, fp ) == nBytes;
  if ( fclose( fp ) != 0 )
    bOk = 0;
  if ( !bOk )
  {
    remove( pszPath );
    return -1;
  }
  return 0;
}

/* The whole file in memory ( malloc'd: the caller frees it ), if it is
   at least nMin bytes and at most nMax. NULL: none, or no memory. */
static BYTE *ReadWhole( const char *pszPath, size_t nMin, size_t nMax, size_t *pnBytes )
{
  FILE *fp = fopen( pszPath, "rb" );
  BYTE *pby = NULL;
  long nSize;

  if ( fp == NULL )
    return NULL;
  setvbuf( fp, NULL, _IONBF, 0 );   // straight from the OS into pby: one read
  if ( fseek( fp, 0, SEEK_END ) == 0 && ( nSize = ftell( fp ) ) >= (long)nMin && (size_t)nSize <= nMax &&
       fseek( fp, 0, SEEK_SET ) == 0 && ( pby = (BYTE *)malloc( (size_t)nSize ? (size_t)nSize : 1 ) ) != NULL )
  {
    if ( fread( pby, 1, (size_t)nSize, fp ) == (size_t)nSize )
      *pnBytes = (size_t)nSize;
    else
    {
      free( pby );
      pby = NULL;
    }
  }
  fclose( fp );
  return pby;
}

/*-------------------------------------------------------------------*/
/*  Packing: a byte 0-127 and that many + 1 bytes as they are, or a  */
/*  byte 128-255 and one byte to repeat ( the first - 125 ) times    */
/*-------------------------------------------------------------------*/

struct Packer
{
  BYTE *out;         // the whole file: what comes before the packed bytes, then them
  size_t n_out, cap;
  BYTE lit[ 128 ];
  size_t n_lit;
  int run_byte;      // -1: none
  size_t n_run;
  uint32_t bytes, sum;
  int failed;        // no memory
};

/* A packer whose file starts with nHead bytes ( zeros, filled in by the
   caller ); 0: no memory */
static int PackBegin( Packer *p, size_t nHead, size_t nGuess )
{
  memset( p, 0, sizeof *p );
  p->run_byte = -1;
  p->sum = 2166136261u;
  p->cap = nHead + nGuess;
  p->out = (BYTE *)calloc( 1, p->cap );
  p->n_out = nHead;
  return p->out != NULL;
}

static void PackOut( Packer *p, const BYTE *pbyData, size_t nBytes )
{
  p->sum = Sum( p->sum, pbyData, nBytes );
  p->bytes += (uint32_t)nBytes;
  if ( p->failed )
    return;
  if ( nBytes > p->cap - p->n_out )
  {
    size_t nCap = p->cap * 2 > p->n_out + nBytes ? p->cap * 2 : p->n_out + nBytes + 4096;
    BYTE *pbyNew = (BYTE *)realloc( p->out, nCap );
    if ( pbyNew == NULL )
    {
      p->failed = 1;
      return;
    }
    p->out = pbyNew;
    p->cap = nCap;
  }
  memcpy( p->out + p->n_out, pbyData, nBytes );
  p->n_out += nBytes;
}

static void PackFlushLit( Packer *p )
{
  if ( p->n_lit )
  {
    BYTE by = (BYTE)( p->n_lit - 1 );
    PackOut( p, &by, 1 );
    PackOut( p, p->lit, p->n_lit );
    p->n_lit = 0;
  }
}

static void PackFlushRun( Packer *p )
{
  if ( p->n_run >= 3 )
  {
    BYTE ab[ 2 ] = { (BYTE)( p->n_run + 125 ), (BYTE)p->run_byte };
    PackFlushLit( p );
    PackOut( p, ab, 2 );
  }
  else
  {
    for ( size_t n = 0; n < p->n_run; ++n )
    {
      p->lit[ p->n_lit++ ] = (BYTE)p->run_byte;
      if ( p->n_lit == sizeof p->lit )
        PackFlushLit( p );
    }
  }
  p->n_run = 0;
  p->run_byte = -1;
}

static void Pack( Packer *p, const void *pData, size_t nBytes )
{
  const BYTE *pby = (const BYTE *)pData;

  for ( size_t n = 0; n < nBytes; ++n )
  {
    if ( pby[ n ] == p->run_byte && p->n_run < 130 )
      ++p->n_run;
    else
    {
      PackFlushRun( p );
      p->run_byte = pby[ n ];
      p->n_run = 1;
    }
  }
}

static void PackEnd( Packer *p )
{
  PackFlushRun( p );
  PackFlushLit( p );
}

/* The file, written whole; the packer's memory given back. 0: written */
static int PackWrite( Packer *p, const char *pszPath )
{
  int nRet = p->failed ? -1 : WriteWhole( pszPath, p->out, p->n_out );
  free( p->out );
  p->out = NULL;
  return nRet;
}

struct Unpacker
{
  const BYTE *in;    // the packed bytes not yet read
  uint32_t left;     // how many
  int run_byte;      // of the run being given out ( -1: bytes as they are )
  size_t n_pending;  // bytes of the run or of the plain stretch still to give
  int failed;
};

static int UnpackByte( Unpacker *u )
{
  if ( u->left == 0 )
  {
    u->failed = 1;
    return 0;
  }
  --u->left;
  return *u->in++;
}

static void Unpack( Unpacker *u, void *pData, size_t nBytes )
{
  BYTE *pby = (BYTE *)pData;

  while ( nBytes && !u->failed )
  {
    if ( u->n_pending == 0 )
    {
      int c = UnpackByte( u );
      if ( c < 128 )
      {
        u->run_byte = -1;
        u->n_pending = (size_t)c + 1;
      }
      else
      {
        u->n_pending = (size_t)c - 125;
        u->run_byte = UnpackByte( u );
      }
      continue;
    }
    size_t n = u->n_pending < nBytes ? u->n_pending : nBytes;
    if ( u->run_byte >= 0 )
      memset( pby, u->run_byte, n );
    else
    {
      if ( u->left < n )
      {
        u->failed = 1;
        return;
      }
      memcpy( pby, u->in, n );
      u->in += n;
      u->left -= (uint32_t)n;
    }
    pby += n;
    nBytes -= n;
    u->n_pending -= n;
  }
}

/*-------------------------------------------------------------------*/
/*  A Disk System game's disk, as the difference between what it is  */
/*  now and the .fds file ( NES_Disk.h ): what a game wrote is a few */
/*  hundred bytes among 65500 a side that did not change, and those  */
/*  pack to almost nothing. A state has it after everything else; a  */
/*  file of its own has it for the next time the game is played.     */
/*-------------------------------------------------------------------*/

static void PackDisk( Packer *p )
{
  const BYTE *pbyNow = NesDisk_Data( 0 ), *pbyOrig = NesDisk_Original( 0 );
  size_t nBytes = (size_t)NesDisk_Sides() * DISK_SIDE_BYTES;
  BYTE abyDiff[ 256 ];

  for ( size_t nAt = 0; nAt < nBytes; )
  {
    size_t n = 0;
    for ( ; n < sizeof abyDiff && nAt < nBytes; ++n, ++nAt )
      abyDiff[ n ] = pbyNow[ nAt ] ^ pbyOrig[ nAt ];
    Pack( p, abyDiff, n );
  }
}

static void UnpackDisk( Unpacker *u )
{
  BYTE *pbyNow = NesDisk_Data( 0 );
  const BYTE *pbyOrig = NesDisk_Original( 0 );
  size_t nBytes = (size_t)NesDisk_Sides() * DISK_SIDE_BYTES;
  BYTE abyDiff[ 256 ];

  for ( size_t nAt = 0; nAt < nBytes && !u->failed; )
  {
    size_t nPart = nBytes - nAt < sizeof abyDiff ? nBytes - nAt : sizeof abyDiff;
    Unpack( u, abyDiff, nPart );
    if ( u->failed )
      break;
    for ( size_t n = 0; n < nPart; ++n, ++nAt )
      pbyNow[ nAt ] = pbyOrig[ nAt ] ^ abyDiff[ n ];
  }
}

#define DISK_MAGIC    "NESNDISK"
#define DISK_VERSION  1

struct DiskHeader
{
  char magic[ 8 ];
  uint32_t version;
  uint32_t sides;
  uint32_t disk_sum;        // of the .fds file's sides: the changes are this disk's
  uint32_t packed_bytes;
  uint32_t packed_sum;
  uint32_t reserved[ 3 ];
};

static uint32_t DiskSum()
{
  return Sum( 2166136261u, NesDisk_Original( 0 ), (size_t)NesDisk_Sides() * DISK_SIDE_BYTES );
}

int NesDisk_SaveChanges( const char *pszPath )
{
  static Packer packer;
  DiskHeader header;
  size_t nBytes = (size_t)NesDisk_Sides() * DISK_SIDE_BYTES;

  if ( nBytes == 0 )
    return -1;
  if ( memcmp( NesDisk_Data( 0 ), NesDisk_Original( 0 ), nBytes ) == 0 )
  {
    // As the .fds file: no file of changes
    remove( pszPath );
    NesDisk_SetChanged( 0 );
    return 0;
  }
  if ( !PackBegin( &packer, sizeof header, 4096 ) )
    return -1;
  PackDisk( &packer );
  PackEnd( &packer );

  memset( &header, 0, sizeof header );
  memcpy( header.magic, DISK_MAGIC, 8 );
  header.version = DISK_VERSION;
  header.sides = (uint32_t)NesDisk_Sides();
  header.disk_sum = DiskSum();
  header.packed_bytes = packer.bytes;
  header.packed_sum = packer.sum;
  if ( !packer.failed )
    memcpy( packer.out, &header, sizeof header );
  if ( PackWrite( &packer, pszPath ) != 0 )
    return -1;
  NesDisk_SetChanged( 0 );
  return 0;
}

int NesDisk_LoadChanges( const char *pszPath )
{
  static Unpacker unpacker;
  DiskHeader header;
  size_t nFile = 0;
  BYTE *pbyFile;
  int nRet = -1;

  if ( NesDisk_Sides() == 0 ||
       ( pbyFile = ReadWhole( pszPath, sizeof header, sizeof header + 0x1000000, &nFile ) ) == NULL )
    return -1;
  memcpy( &header, pbyFile, sizeof header );
  if ( memcmp( header.magic, DISK_MAGIC, 8 ) == 0 && header.version == DISK_VERSION &&
       header.sides == (uint32_t)NesDisk_Sides() && header.disk_sum == DiskSum() &&
       header.packed_bytes <= nFile - sizeof header &&
       Sum( 2166136261u, pbyFile + sizeof header, header.packed_bytes ) == header.packed_sum )
  {
    // Whole: nothing of the disk was touched before that was known
    memset( &unpacker, 0, sizeof unpacker );
    unpacker.in = pbyFile + sizeof header;
    unpacker.left = header.packed_bytes;
    unpacker.run_byte = -1;
    UnpackDisk( &unpacker );
    if ( unpacker.failed )
      // ( the sum was right and the sizes were not: not a file this wrote )
      memcpy( NesDisk_Data( 0 ), NesDisk_Original( 0 ), (size_t)NesDisk_Sides() * DISK_SIDE_BYTES );
    else
      nRet = 0;
    NesDisk_SetChanged( 0 );
  }
  free( pbyFile );
  return nRet;
}

/*-------------------------------------------------------------------*/

#define THUMB_BYTES ( NES_STATE_THUMB_W * NES_STATE_THUMB_H * 2 )
#define STATE_HEAD ( sizeof( StateHeader ) + THUMB_BYTES )   // the packed part starts here
/* What a state packs to, about: a game's RAMs, mostly runs ( a Disk
   System game's disk changes beside it: the packer grows as needed ) */
#define STATE_GUESS 0x8000

int NesState_Save( const char *pszPath, const uint16_t *pwThumb, uint32_t dwTime )
{
  static Packer packer;
  static CoreState core;
  StateHeader header;

  memset( &core, 0, sizeof core );
  core.PC = PC; core.SP = SP; core.F = F; core.A = A; core.X = X; core.Y = Y;
  core.IRQ_State = IRQ_State; core.IRQ_Wiring = IRQ_Wiring; core.NMI_State = NMI_State; core.NMI_Wiring = NMI_Wiring;
  core.g_wPassedClocks = g_wPassedClocks;
  core.PPU_R0 = PPU_R0; core.PPU_R1 = PPU_R1; core.PPU_R2 = PPU_R2; core.PPU_R3 = PPU_R3; core.PPU_R7 = PPU_R7;
  core.PPU_Scr_V = PPU_Scr_V; core.PPU_Scr_V_Next = PPU_Scr_V_Next;
  core.PPU_Scr_V_Byte = PPU_Scr_V_Byte; core.PPU_Scr_V_Byte_Next = PPU_Scr_V_Byte_Next;
  core.PPU_Scr_V_Bit = PPU_Scr_V_Bit; core.PPU_Scr_V_Bit_Next = PPU_Scr_V_Bit_Next;
  core.PPU_Scr_H = PPU_Scr_H; core.PPU_Scr_H_Next = PPU_Scr_H_Next;
  core.PPU_Scr_H_Byte = PPU_Scr_H_Byte; core.PPU_Scr_H_Byte_Next = PPU_Scr_H_Byte_Next;
  core.PPU_Scr_H_Bit = PPU_Scr_H_Bit; core.PPU_Scr_H_Bit_Next = PPU_Scr_H_Bit_Next;
  core.PPU_Latch_Flag = PPU_Latch_Flag; core.PPU_Addr = PPU_Addr; core.PPU_Temp = PPU_Temp;
  core.PPU_Increment = PPU_Increment; core.PPU_Scanline = PPU_Scanline;
  core.PPU_NameTableBank = PPU_NameTableBank; core.byVramWriteEnable = byVramWriteEnable;
  core.PPU_SP_Height = PPU_SP_Height; core.SpriteJustHit = SpriteJustHit;
  core.PPU_NameTableBank_Next = PPU_NameTableBank_Next; core.PPU_Addr_Set_Blank = PPU_Addr_Set_Blank;
  core.FrameIRQ_Enable = FrameIRQ_Enable; core.FrameStep = FrameStep;
  core.PAD1_Latch = PAD1_Latch; core.PAD2_Latch = PAD2_Latch; core.PAD_System = PAD_System;
  core.PAD1_Bit = PAD1_Bit; core.PAD2_Bit = PAD2_Bit;

  // Every bank has to be somewhere the file can name
  int nBad = 0;
  for ( int n = 0; n < 4; ++n )
    nBad |= EncodePtr( ROMBANK[ n ], &core.rom_bank[ n ] );
  nBad |= EncodePtr( SRAMBANK, &core.sram_bank );
  for ( int n = 0; n < 16; ++n )
    nBad |= EncodePtr( PPUBANK[ n ], &core.ppu_bank[ n ] );
  if ( nBad )
    return -1;

  // The file in memory: the header ( written last, once the packed size
  // is known ), the picture, the packed machine; then to the file at once
  if ( !PackBegin( &packer, STATE_HEAD, STATE_GUESS ) )
    return -1;
  if ( pwThumb != NULL )
    memcpy( packer.out + sizeof header, pwThumb, THUMB_BYTES );   // ( else black: PackBegin's zeros )

  Pack( &packer, &core, sizeof core );
  Pack( &packer, RAM, RAM_SIZE );
  Pack( &packer, SRAM, SRAM_SIZE );
  Pack( &packer, PPURAM, PPURAM_SIZE );
  Pack( &packer, SPRRAM, SPRRAM_SIZE );
  Pack( &packer, APU_Reg, 0x18 );
  Pack( &packer, MapperStateBegin, MapperBytes() );
  if ( NesDisk_Sides() )
    PackDisk( &packer );
  PackEnd( &packer );

  memset( &header, 0, sizeof header );
  memcpy( header.magic, STATE_MAGIC, 8 );
  header.version = STATE_VERSION;
  header.time = dwTime;
  header.rom_size = NesHeader.byRomSize;
  header.vrom_size = NesHeader.byVRomSize;
  header.mapper = MapperNo;
  header.rom_sum = RomSum();
  header.mapper_bytes = (uint32_t)MapperBytes();
  header.packed_bytes = packer.bytes;
  header.packed_sum = packer.sum;
  if ( !packer.failed )
    memcpy( packer.out, &header, sizeof header );
  return PackWrite( &packer, pszPath );
}

/* A header of this version whose file is as long as it says ( nFile:
   the file's whole size ) */
static int HeaderFits( const StateHeader *pHeader, size_t nFile )
{
  return memcmp( pHeader->magic, STATE_MAGIC, 8 ) == 0 && pHeader->version == STATE_VERSION &&
         nFile >= STATE_HEAD && pHeader->packed_bytes == nFile - STATE_HEAD;
}

/* The time and the picture: the header and the picture alone are read,
   in one call, and the file's size looked at. The packed part is summed
   by NesState_Load: the menu asks this of every slot each time it opens,
   and reading nine files through was most of its wait. */
int NesState_Info( const char *pszPath, uint32_t *pdwTime, uint16_t *pwThumb )
{
  static BYTE abyHead[ STATE_HEAD ];
  StateHeader header;
  FILE *fp = fopen( pszPath, "rb" );
  size_t nWant = pwThumb != NULL ? STATE_HEAD : sizeof header;
  long nSize;
  int nRet = -1;

  if ( fp == NULL )
    return -1;
  setvbuf( fp, NULL, _IONBF, 0 );
  if ( fseek( fp, 0, SEEK_END ) == 0 && ( nSize = ftell( fp ) ) >= (long)STATE_HEAD &&
       fseek( fp, 0, SEEK_SET ) == 0 && fread( abyHead, 1, nWant, fp ) == nWant )
  {
    memcpy( &header, abyHead, sizeof header );
    if ( HeaderFits( &header, (size_t)nSize ) )
    {
      if ( pdwTime != NULL )
        *pdwTime = header.time;
      if ( pwThumb != NULL )
        memcpy( pwThumb, abyHead + sizeof header, THUMB_BYTES );
      nRet = 0;
    }
  }
  fclose( fp );
  return nRet;
}

int NesState_Load( const char *pszPath )
{
  static CoreState core;
  static Unpacker unpacker;
  StateHeader header;
  BYTE *apbyRom[ 4 ], *pbySram, *apbyPpu[ 16 ];
  size_t nFile = 0;
  // The whole file in memory, in one read; summed there before anything is touched
  BYTE *pbyFile = ReadWhole( pszPath, STATE_HEAD, STATE_HEAD + 0x1000000, &nFile );

  if ( pbyFile == NULL )
    return -1;
  memcpy( &header, pbyFile, sizeof header );

  // Whole, of this cassette, and of a build with the same mapper variables?
  if ( !HeaderFits( &header, nFile ) ||
       Sum( 2166136261u, pbyFile + STATE_HEAD, header.packed_bytes ) != header.packed_sum ||
       header.rom_size != NesHeader.byRomSize || header.vrom_size != NesHeader.byVRomSize ||
       header.mapper != MapperNo || header.rom_sum != RomSum() || header.mapper_bytes != MapperBytes() )
  {
    free( pbyFile );
    return -1;
  }

  memset( &unpacker, 0, sizeof unpacker );
  unpacker.in = pbyFile + STATE_HEAD;
  unpacker.left = header.packed_bytes;
  unpacker.run_byte = -1;

  // The banks first: nothing is touched if one of them is nowhere
  Unpack( &unpacker, &core, sizeof core );
  int nBad = unpacker.failed;
  for ( int n = 0; n < 4 && !nBad; ++n )
    nBad |= DecodePtr( &core.rom_bank[ n ], 0x2000, &apbyRom[ n ] ) || apbyRom[ n ] == NULL;
  if ( !nBad )
    nBad |= DecodePtr( &core.sram_bank, 0x2000, &pbySram );
  for ( int n = 0; n < 16 && !nBad; ++n )
    nBad |= DecodePtr( &core.ppu_bank[ n ], 0x400, &apbyPpu[ n ] ) || apbyPpu[ n ] == NULL;
  if ( nBad )
  {
    free( pbyFile );
    return -1;
  }

  // From here on the file is known to be whole ( it was summed )
  Unpack( &unpacker, RAM, RAM_SIZE );
  Unpack( &unpacker, SRAM, SRAM_SIZE );
  Unpack( &unpacker, PPURAM, PPURAM_SIZE );
  Unpack( &unpacker, SPRRAM, SPRRAM_SIZE );
  Unpack( &unpacker, APU_Reg, 0x18 );
  Unpack( &unpacker, MapperStateBegin, MapperBytes() );
  if ( NesDisk_Sides() )
  {
    // The disk as it was then; whether that is what the file of its
    // changes has is not known any more
    UnpackDisk( &unpacker );
    NesDisk_SetChanged( 1 );
  }
  free( pbyFile );

  PC = core.PC; SP = core.SP; F = core.F; A = core.A; X = core.X; Y = core.Y;
  IRQ_State = core.IRQ_State; IRQ_Wiring = core.IRQ_Wiring; NMI_State = core.NMI_State; NMI_Wiring = core.NMI_Wiring;
  g_wPassedClocks = core.g_wPassedClocks;
  PPU_R0 = core.PPU_R0; PPU_R1 = core.PPU_R1; PPU_R2 = core.PPU_R2; PPU_R3 = core.PPU_R3; PPU_R7 = core.PPU_R7;
  PPU_Scr_V = core.PPU_Scr_V; PPU_Scr_V_Next = core.PPU_Scr_V_Next;
  PPU_Scr_V_Byte = core.PPU_Scr_V_Byte; PPU_Scr_V_Byte_Next = core.PPU_Scr_V_Byte_Next;
  PPU_Scr_V_Bit = core.PPU_Scr_V_Bit; PPU_Scr_V_Bit_Next = core.PPU_Scr_V_Bit_Next;
  PPU_Scr_H = core.PPU_Scr_H; PPU_Scr_H_Next = core.PPU_Scr_H_Next;
  PPU_Scr_H_Byte = core.PPU_Scr_H_Byte; PPU_Scr_H_Byte_Next = core.PPU_Scr_H_Byte_Next;
  PPU_Scr_H_Bit = core.PPU_Scr_H_Bit; PPU_Scr_H_Bit_Next = core.PPU_Scr_H_Bit_Next;
  PPU_Latch_Flag = core.PPU_Latch_Flag; PPU_Addr = core.PPU_Addr; PPU_Temp = core.PPU_Temp;
  PPU_Increment = core.PPU_Increment; PPU_Scanline = core.PPU_Scanline;
  PPU_NameTableBank = core.PPU_NameTableBank; byVramWriteEnable = core.byVramWriteEnable;
  PPU_SP_Height = core.PPU_SP_Height; SpriteJustHit = core.SpriteJustHit;
  PPU_NameTableBank_Next = core.PPU_NameTableBank_Next; PPU_Addr_Set_Blank = core.PPU_Addr_Set_Blank;
  FrameIRQ_Enable = core.FrameIRQ_Enable; FrameStep = core.FrameStep;
  PAD1_Latch = core.PAD1_Latch; PAD2_Latch = core.PAD2_Latch; PAD_System = core.PAD_System;
  PAD1_Bit = core.PAD1_Bit; PAD2_Bit = core.PAD2_Bit;
  for ( int n = 0; n < 4; ++n )
    ROMBANK[ n ] = apbyRom[ n ];
  SRAMBANK = pbySram;
  for ( int n = 0; n < 16; ++n )
    PPUBANK[ n ] = apbyPpu[ n ];

  // What the core keeps beside the machine's state
  InfoNES_StateLoaded();
  return 0;
}
