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
/*  Packing: a byte 0-127 and that many + 1 bytes as they are, or a  */
/*  byte 128-255 and one byte to repeat ( the first - 125 ) times    */
/*-------------------------------------------------------------------*/

struct Packer
{
  FILE *fp;
  BYTE out[ 4096 ];
  size_t n_out;
  BYTE lit[ 128 ];
  size_t n_lit;
  int run_byte;      // -1: none
  size_t n_run;
  uint32_t bytes, sum;
  int failed;
};

static void PackOut( Packer *p, const BYTE *pbyData, size_t nBytes )
{
  p->sum = Sum( p->sum, pbyData, nBytes );
  p->bytes += (uint32_t)nBytes;
  while ( nBytes )
  {
    size_t n = sizeof p->out - p->n_out;
    if ( n > nBytes ) n = nBytes;
    memcpy( p->out + p->n_out, pbyData, n );
    p->n_out += n;
    pbyData += n;
    nBytes -= n;
    if ( p->n_out == sizeof p->out )
    {
      if ( fwrite( p->out, 1, p->n_out, p->fp ) != p->n_out )
        p->failed = 1;
      p->n_out = 0;
    }
  }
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
  if ( p->n_out && fwrite( p->out, 1, p->n_out, p->fp ) != p->n_out )
    p->failed = 1;
  p->n_out = 0;
}

struct Unpacker
{
  FILE *fp;
  uint32_t left;     // packed bytes not yet read
  int run_byte;      // of the run being given out ( -1: bytes as they are )
  size_t n_pending;  // bytes of the run or of the plain stretch still to give
  int failed;
};

static int UnpackByte( Unpacker *u )
{
  int c;
  if ( u->left == 0 || ( c = fgetc( u->fp ) ) == EOF )
  {
    u->failed = 1;
    return 0;
  }
  --u->left;
  return c;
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
      if ( u->left < n || fread( pby, 1, n, u->fp ) != n )
      {
        u->failed = 1;
        return;
      }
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
  FILE *fp;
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
  fp = fopen( pszPath, "wb" );
  if ( fp == NULL )
    return -1;

  memset( &header, 0, sizeof header );
  memset( &packer, 0, sizeof packer );
  packer.fp = fp;
  packer.run_byte = -1;
  packer.sum = 2166136261u;
  int bOk = fwrite( &header, sizeof header, 1, fp ) == 1;
  PackDisk( &packer );
  PackEnd( &packer );
  bOk = bOk && !packer.failed;

  memcpy( header.magic, DISK_MAGIC, 8 );
  header.version = DISK_VERSION;
  header.sides = (uint32_t)NesDisk_Sides();
  header.disk_sum = DiskSum();
  header.packed_bytes = packer.bytes;
  header.packed_sum = packer.sum;
  bOk = bOk && fseek( fp, 0, SEEK_SET ) == 0 && fwrite( &header, sizeof header, 1, fp ) == 1;
  if ( fclose( fp ) != 0 )
    bOk = 0;
  if ( !bOk )
  {
    remove( pszPath );
    return -1;
  }
  NesDisk_SetChanged( 0 );
  return 0;
}

int NesDisk_LoadChanges( const char *pszPath )
{
  static Unpacker unpacker;
  static BYTE abyBuf[ 1024 ];
  DiskHeader header;
  FILE *fp;
  int nRet = -1;

  if ( NesDisk_Sides() == 0 || ( fp = fopen( pszPath, "rb" ) ) == NULL )
    return -1;
  if ( fread( &header, sizeof header, 1, fp ) == 1 &&
       memcmp( header.magic, DISK_MAGIC, 8 ) == 0 && header.version == DISK_VERSION &&
       header.sides == (uint32_t)NesDisk_Sides() && header.disk_sum == DiskSum() )
  {
    // Whole? Nothing of the disk is touched before that is known
    uint32_t dwLeft = header.packed_bytes, dwSum = 2166136261u;
    while ( dwLeft )
    {
      size_t n = dwLeft < sizeof abyBuf ? dwLeft : sizeof abyBuf;
      if ( fread( abyBuf, 1, n, fp ) != n )
        break;
      dwSum = Sum( dwSum, abyBuf, n );
      dwLeft -= (uint32_t)n;
    }
    if ( dwLeft == 0 && dwSum == header.packed_sum && fseek( fp, (long)sizeof header, SEEK_SET ) == 0 )
    {
      memset( &unpacker, 0, sizeof unpacker );
      unpacker.fp = fp;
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
  }
  fclose( fp );
  return nRet;
}

/*-------------------------------------------------------------------*/

#define THUMB_BYTES ( NES_STATE_THUMB_W * NES_STATE_THUMB_H * 2 )

int NesState_Save( const char *pszPath, const uint16_t *pwThumb, uint32_t dwTime )
{
  static Packer packer;
  static CoreState core;
  StateHeader header;
  FILE *fp;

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

  fp = fopen( pszPath, "wb" );
  if ( fp == NULL )
    return -1;

  memset( &header, 0, sizeof header );
  memset( &packer, 0, sizeof packer );
  packer.fp = fp;
  packer.run_byte = -1;
  packer.sum = 2166136261u;

  // The header is written again once the packed size is known
  int bOk = fwrite( &header, sizeof header, 1, fp ) == 1;
  if ( pwThumb != NULL )
    bOk = bOk && fwrite( pwThumb, THUMB_BYTES, 1, fp ) == 1;
  else
  {
    static const BYTE abyBlack[ 256 ] = { 0 };
    for ( int n = 0; n < THUMB_BYTES; n += sizeof abyBlack )
      bOk = bOk && fwrite( abyBlack, sizeof abyBlack, 1, fp ) == 1;
  }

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
  bOk = bOk && !packer.failed;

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
  bOk = bOk && fseek( fp, 0, SEEK_SET ) == 0 && fwrite( &header, sizeof header, 1, fp ) == 1;
  if ( fclose( fp ) != 0 )
    bOk = 0;
  if ( !bOk )
  {
    remove( pszPath );
    return -1;
  }
  return 0;
}

/* The file's header if it is a whole state of this version: its packed
   part is read through and summed. The file is left at the packed part. */
static FILE *OpenState( const char *pszPath, StateHeader *pHeader )
{
  static BYTE abyBuf[ 4096 ];
  FILE *fp = fopen( pszPath, "rb" );

  if ( fp == NULL )
    return NULL;
  if ( fread( pHeader, sizeof *pHeader, 1, fp ) == 1 &&
       memcmp( pHeader->magic, STATE_MAGIC, 8 ) == 0 && pHeader->version == STATE_VERSION &&
       fseek( fp, (long)( sizeof *pHeader + THUMB_BYTES ), SEEK_SET ) == 0 )
  {
    uint32_t dwLeft = pHeader->packed_bytes, dwSum = 2166136261u;
    while ( dwLeft )
    {
      size_t n = dwLeft < sizeof abyBuf ? dwLeft : sizeof abyBuf;
      if ( fread( abyBuf, 1, n, fp ) != n )
        break;
      dwSum = Sum( dwSum, abyBuf, n );
      dwLeft -= (uint32_t)n;
    }
    if ( dwLeft == 0 && dwSum == pHeader->packed_sum &&
         fseek( fp, (long)( sizeof *pHeader + THUMB_BYTES ), SEEK_SET ) == 0 )
      return fp;
  }
  fclose( fp );
  return NULL;
}

int NesState_Info( const char *pszPath, uint32_t *pdwTime, uint16_t *pwThumb )
{
  StateHeader header;
  FILE *fp = OpenState( pszPath, &header );
  int nRet = 0;

  if ( fp == NULL )
    return -1;
  if ( pdwTime != NULL )
    *pdwTime = header.time;
  if ( pwThumb != NULL &&
       ( fseek( fp, (long)sizeof header, SEEK_SET ) != 0 || fread( pwThumb, THUMB_BYTES, 1, fp ) != 1 ) )
    nRet = -1;
  fclose( fp );
  return nRet;
}

int NesState_Load( const char *pszPath )
{
  static CoreState core;
  static Unpacker unpacker;
  StateHeader header;
  BYTE *apbyRom[ 4 ], *pbySram, *apbyPpu[ 16 ];
  FILE *fp = OpenState( pszPath, &header );

  if ( fp == NULL )
    return -1;

  // Of this cassette, and of a build with the same mapper variables?
  if ( header.rom_size != NesHeader.byRomSize || header.vrom_size != NesHeader.byVRomSize ||
       header.mapper != MapperNo || header.rom_sum != RomSum() || header.mapper_bytes != MapperBytes() )
  {
    fclose( fp );
    return -1;
  }

  memset( &unpacker, 0, sizeof unpacker );
  unpacker.fp = fp;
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
    fclose( fp );
    return -1;
  }

  // From here on the file is known to be whole ( OpenState summed it )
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
  fclose( fp );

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
