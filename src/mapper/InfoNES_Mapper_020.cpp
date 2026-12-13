/*===================================================================*/
/*                                                                   */
/*          Mapper 20 (Famicom Disk System, from a .fds file)        */
/*                                                                   */
/*===================================================================*/

/*
 *  The RAM adapter and its drive. The 32K of RAM are SRAM ( $6000-$7FFF )
 *  and the first 24K of DRAM ( $8000-$DFFF; this file's variables are
 *  behind them, see Map20_Vars ); the 8K at $E000 are the BIOS
 *  of InfoNES_Mapper_020_Bios.cpp ( the last 8K of the ROM block ); the
 *  disk is in the ROM block too ( NES_Disk.h ).
 *
 *  The drive gives or takes a byte every 148.5 clocks, as the real one
 *  does ( 96.4 kHz a bit ), on three of every four scanlines: an interrupt
 *  is taken at a scanline's start. A program has the real time for each
 *  byte that way; one a scanline is less than the BIOS' own loops need.
 *  The gaps have the real lengths.
 *  A side as the drive sees it:
 *    FDS_GAP_FIRST zeros
 *    for every block of the .fds side: $80, the block, two bytes of CRC,
 *    FDS_GAP zeros
 *    FDS_GAP_END zeros, then the head is at its end and goes back
 *  The blocks are found one after the other from the side's bytes: $01 has
 *  56 bytes, $02 two, $03 16, $04 one more than the $03 before it says.
 */

#include "NES_Disk.h"
#include "InfoNES_pAPU.h"

#define FDS_GAP_FIRST     3537    /* 28300 bits */
#define FDS_GAP           122     /* 976 bits */
#define FDS_GAP_END       1500
#define FDS_BYTE_PHASE    196     /* of 256 a scanline: 113.67 clocks a line, 148.5 a byte */
#define FDS_SPIN_LINES    200     /* from the motor's start to the head on the disk's first byte */
#define FDS_REWIND_LINES  2000    /* from the head's end back to there */
#define FDS_HOLD_MAX      8       /* scanlines a byte nobody took yet is kept before the next one replaces it */
#define FDS_CHANGE_FRAMES 60      /* a side being changed is out of the drive this long */

/* Map20_Flags, as $4030 has them */
#define FDS_F_TIMER       0x01
#define FDS_F_END         0x40
#define FDS_F_BYTE        0x80

/* Where the BIOS' routines come to this file ( InfoNES_Mapper_020_Bios.cpp ) */
#define FDS_TRAP          0x402e  /* written: the stack pointer under the registers a routine was called with */
#define FDS_TRAP_S        0x403e  /* read: the stack pointer to leave it with */

/* The sound channel's ( InfoNES_Mapper_020_Sound.cpp; in Map20_Vars, which
   is packed, but copied out to be used ) */
struct Map20_Sound
{
  DWORD dwWaveAcc;      /* the wave's place: 6 bits of step, 18 below */
  DWORD dwPitch;        /* what it moves by in a step: $4082/$4083 as the modulator has it */
  DWORD dwGain;         /* the volume times the master volume */
  DWORD dwTps;          /* steps of 16 clocks in a sample << 16 */
  int   nVolTimer;      /* clocks to the envelopes' next steps */
  int   nModTimer;
  WORD  wFreq;          /* $4082, $4083 bits 0-3 */
  WORD  wModFreq;       /* $4086, $4087 bits 0-3 */
  WORD  wModAcc;        /* the modulator's 12 bits below its table's place */
  WORD  wTickFrac;
  WORD  wFilter;        /* the low pass's output << 8 */
  WORD  wDone;          /* this sync's samples made */
  BYTE  abyWave[ 64 ];
  BYTE  abyModTable[ 32 ];
  BYTE  byVolReg;       /* $4080 */
  BYTE  byVolGain;
  BYTE  byModReg;       /* $4084 */
  BYTE  byModGain;
  BYTE  byFreqHi;       /* $4083 */
  BYTE  byModHi;        /* $4087 */
  BYTE  byModPos;       /* the modulator table's place, 0-63 ( two steps an entry ) */
  BYTE  byMaster;       /* $4089 */
  BYTE  byEnvSpeed;     /* $408A */
  BYTE  byLevel;        /* the last output */
  signed char chModCounter;   /* $4085: -64 to 63 */
};

/* This mapper's variables are in the part of DRAM that it does not use as
   the game's RAM ( a state file keeps all of DRAM ): not one variable more
   between the mapper file's two marks, so a state made by a build before
   the Disk System was added is still taken. */
struct Map20_Vars
{
  int   nTimerCnt;
  int   nPos;             /* the head in its block: below -1 the gap, -1 the mark, the block, its two CRC bytes */
  DWORD dwBlkOff;         /* the block the head is in or before: where it is in the .fds side */
  DWORD dwFileSize;       /* of the last $03 block passed */
  DWORD dwWrOff;          /* where the next byte written goes */
  DWORD dwWrStart;
  WORD  wTimerLatch;      /* $4020, $4021 */
  WORD  wSpin;            /* scanlines until the head is at the disk's start */
  WORD  wBlkLen;          /* that block's bytes ( 0: no more blocks ) */
  WORD  wUnknown;         /* calls into the BIOS' 8K that are no routine: how many, and the last one's address */
  WORD  wUnknownAt;
  BYTE  bySide;           /* the side in the drive, 0xff: none */
  BYTE  byNext;           /* the side to put in when byChange is over */
  BYTE  byChange;         /* frames until then */
  BYTE  byEnable;         /* $4023 */
  BYTE  byCtrl;           /* $4025 */
  BYTE  byExtOut;         /* $4026 */
  BYTE  byWrData;         /* $4024 */
  BYTE  byRdData;         /* $4031 */
  BYTE  byFlags;
  BYTE  byTimerCtl;       /* $4022 */
  BYTE  byReady;          /* the head is on the disk */
  BYTE  byGapEnd;         /* reading: the block's mark went by */
  BYTE  byWrState;        /* writing: 0 not, 1 the gap before the mark, 2 the block */
  BYTE  byHold;
  BYTE  byPhase;          /* the part of a byte's time that has passed, in 256ths */
  BYTE  byDirty;          /* the disk was written to */
  BYTE  byTrapS;
  BYTE  byInTrap;
  BYTE  byNative;         /* the BIOS' disk routines have the head: time does not move it */
  BYTE  byAutoSide;       /* a game's request for another side is answered by putting it in */
  BYTE  byBootError;      /* what kept the game from starting ( a disk routine's error number ) */
  BYTE  byBootRetry;      /* a side was put in since */
  struct Map20_Sound snd; /* the sound channel ( InfoNES_Mapper_020_Sound.cpp ) */
} __attribute__(( packed ));

#define MAP20_RAM_BYTES   0x6000
#define MAP20             ( (struct Map20_Vars *)( DRAM + MAP20_RAM_BYTES ) )

/* The sound channel's samples of a sync, behind the variables */
#define MAP20_SND_BUF     ( DRAM + MAP20_RAM_BYTES + 0x400 )
#define MAP20_SND_MAX     1024
typedef char Map20_VarsFit[ sizeof( struct Map20_Vars ) <= 0x400 &&
                            MAP20_RAM_BYTES + 0x400 + MAP20_SND_MAX <= DRAM_SIZE ? 1 : -1 ];

#define Map20_TimerCnt    ( MAP20->nTimerCnt )
#define Map20_Pos         ( MAP20->nPos )
#define Map20_BlkOff      ( MAP20->dwBlkOff )
#define Map20_FileSize    ( MAP20->dwFileSize )
#define Map20_WrOff       ( MAP20->dwWrOff )
#define Map20_WrStart     ( MAP20->dwWrStart )
#define Map20_TimerLatch  ( MAP20->wTimerLatch )
#define Map20_Spin        ( MAP20->wSpin )
#define Map20_BlkLen      ( MAP20->wBlkLen )
#define Map20_Unknown     ( MAP20->wUnknown )
#define Map20_UnknownAt   ( MAP20->wUnknownAt )
#define Map20_Side        ( MAP20->bySide )
#define Map20_Next        ( MAP20->byNext )
#define Map20_Change      ( MAP20->byChange )
#define Map20_Enable      ( MAP20->byEnable )
#define Map20_Ctrl        ( MAP20->byCtrl )
#define Map20_ExtOut      ( MAP20->byExtOut )
#define Map20_WrData      ( MAP20->byWrData )
#define Map20_RdData      ( MAP20->byRdData )
#define Map20_Flags       ( MAP20->byFlags )
#define Map20_TimerCtl    ( MAP20->byTimerCtl )
#define Map20_Ready       ( MAP20->byReady )
#define Map20_GapEnd      ( MAP20->byGapEnd )
#define Map20_WrState     ( MAP20->byWrState )
#define Map20_Hold        ( MAP20->byHold )
#define Map20_Phase       ( MAP20->byPhase )
#define Map20_Dirty       ( MAP20->byDirty )
#define Map20_TrapS       ( MAP20->byTrapS )
#define Map20_InTrap      ( MAP20->byInTrap )
#define Map20_Native      ( MAP20->byNative )
#define Map20_AutoSide    ( MAP20->byAutoSide )
#define Map20_BootError   ( MAP20->byBootError )
#define Map20_BootRetry   ( MAP20->byBootRetry )

void Map20_BiosBuild();
void Map20_Trap( BYTE byS );

/*-------------------------------------------------------------------*/
/*  The interrupt line: the timer's and the byte's                   */
/*-------------------------------------------------------------------*/
#include "InfoNES_Mapper_020_Sound.cpp"

static void Map20_Irq()
{
  if ( ( Map20_Flags & FDS_F_TIMER ) || ( ( Map20_Flags & FDS_F_BYTE ) && ( Map20_Ctrl & 0x80 ) ) )
    IRQ_REQ
  else
  if ( !( APU_Reg[ 0x15 ] & 0x40 ) )   /* ( the sound chip's frame interrupt is the only other one ) */
    IRQ_State = IRQ_Wiring;
}

/*-------------------------------------------------------------------*/
/*  The head                                                         */
/*-------------------------------------------------------------------*/
static BYTE *Map20_Disk()
{
  return NesDisk_Data( Map20_Side );
}

/* The bytes of the block at nOff of the side, 0 if there is none */
static unsigned Map20_BlockLen( unsigned nOff )
{
  const BYTE *pby = Map20_Disk();
  unsigned nLen = 0;

  if ( nOff >= DISK_SIDE_BYTES )
    return 0;
  switch ( pby[ nOff ] )
  {
    case 1: nLen = 56; break;
    case 2: nLen = 2; break;
    case 3: nLen = 16; break;
    case 4: nLen = Map20_FileSize + 1; break;
  }
  if ( nLen == 0 || nOff + nLen > DISK_SIDE_BYTES )
    return 0;
  if ( pby[ nOff ] == 3 )
    Map20_FileSize = pby[ nOff + 13 ] | ( pby[ nOff + 14 ] << 8 );
  return nLen;
}

static void Map20_NextBlock()
{
  Map20_BlkOff += Map20_BlkLen;
  Map20_BlkLen = (WORD)Map20_BlockLen( Map20_BlkOff );
  Map20_Pos = Map20_BlkLen ? -FDS_GAP : 0;
}

/* The head at the side's start */
static void Map20_HeadStart()
{
  Map20_BlkOff = 0;
  Map20_FileSize = 0x10000;
  Map20_BlkLen = (WORD)Map20_BlockLen( 0 );
  Map20_Pos = Map20_BlkLen ? -FDS_GAP_FIRST : 0;
  Map20_Ready = 1;
  Map20_Spin = 0;
  Map20_GapEnd = 0;
  Map20_WrState = 0;
  Map20_Flags &= ~FDS_F_END;
}

/* The CRC of the block the head is in: CRC-16/KERMIT of the mark and the
   block, low byte first on the disk */
static unsigned Map20_Crc()
{
  const BYTE *pby = Map20_Disk() + Map20_BlkOff;
  unsigned nCrc = 0, nByte = 0x80;

  for ( unsigned n = 0; ; ++n )
  {
    nCrc ^= nByte;
    for ( int nBit = 0; nBit < 8; ++nBit )
      nCrc = ( nCrc >> 1 ) ^ ( ( nCrc & 1 ) ? 0x8408 : 0 );
    if ( n == Map20_BlkLen )
      break;
    nByte = pby[ n ];
  }
  return nCrc;
}

/* The byte under the head, and the head one byte on */
static BYTE Map20_HeadByte()
{
  int nPos;
  unsigned nCrc;

  if ( Map20_BlkLen == 0 )
  {
    /* Nothing more on this side: gap, then the head's end */
    if ( Map20_Pos < FDS_GAP_END )
      ++Map20_Pos;
    else
    if ( Map20_Ready )
    {
      Map20_Ready = 0;
      Map20_Flags |= FDS_F_END;
      Map20_Spin = FDS_REWIND_LINES;
    }
    return 0;
  }
  nPos = Map20_Pos++;
  if ( nPos < -1 )
    return 0;
  if ( nPos == -1 )
    return 0x80;
  if ( nPos < Map20_BlkLen )
    return Map20_Disk()[ Map20_BlkOff + nPos ];
  nCrc = Map20_Crc();
  if ( nPos == Map20_BlkLen )
    return (BYTE)nCrc;
  Map20_NextBlock();
  return (BYTE)( nCrc >> 8 );
}

/* Writing starts: the block written takes the place of the one the head
   is before ( or follows the one it is in ) */
static void Map20_WriteBegin()
{
  Map20_WrState = 1;
  Map20_WrStart = Map20_WrOff = ( Map20_BlkLen && Map20_Pos >= 0 ) ? Map20_BlkOff + Map20_BlkLen : Map20_BlkOff;
}

/* One byte of a block being written */
static void Map20_WriteByte( BYTE byData )
{
  if ( Map20_WrOff < DISK_SIDE_BYTES )
  {
    Map20_Disk()[ Map20_WrOff++ ] = byData;
    Map20_Dirty = 1;
  }
  else
    Map20_Flags |= FDS_F_END;
}

/* Writing ends: if a block was written, the head is behind it, and what
   follows is found from the side's bytes again */
static void Map20_WriteEnd()
{
  if ( Map20_WrState == 2 && Map20_WrOff > Map20_WrStart )
  {
    Map20_BlkOff = Map20_WrStart;
    Map20_BlkLen = (WORD)Map20_BlockLen( Map20_BlkOff );
    Map20_NextBlock();
  }
  Map20_WrState = 0;
}

/* The time of one byte has passed with the motor on */
static void Map20_ByteClock()
{
  BYTE byData;

  /* A disk routine of the BIOS has the head */
  if ( Map20_Native )
    return;

  /* A program that has not taken the last byte yet gets some time ( it
     asked for an interrupt a byte; they come at a scanline's start ) */
  if ( ( Map20_Flags & FDS_F_BYTE ) && ( Map20_Ctrl & 0x80 ) && Map20_Hold < FDS_HOLD_MAX )
  {
    ++Map20_Hold;
    return;
  }
  Map20_Hold = 0;

  if ( Map20_Ctrl & 0x04 )
  {
    /* Reading: nothing until bit 6 is set, then nothing until the mark
       ( past the head's end: zeros ), then a byte each time */
    byData = Map20_HeadByte();
    if ( !( Map20_Ctrl & 0x40 ) )
    {
      Map20_GapEnd = 0;
      return;
    }
    if ( !Map20_GapEnd && !( Map20_Flags & FDS_F_END ) )
    {
      if ( byData )
        Map20_GapEnd = 1;
      return;
    }
    Map20_RdData = byData;
  }
  else
  {
    /* Writing: zeros are gap until $80 was written, the bytes after it
       are the block, until bit 4 has the CRC written in their place */
    if ( !( Map20_Ctrl & 0x40 ) || Map20_WrState == 0 )
      return;
    byData = Map20_WrData;
    if ( Map20_WrState == 1 )
    {
      if ( byData == 0x80 )
        Map20_WrState = 2;
    }
    else
      Map20_WriteByte( byData );
  }
  Map20_Flags |= FDS_F_BYTE;
  if ( Map20_Ctrl & 0x80 )
    IRQ_REQ
}

/*-------------------------------------------------------------------*/
/*  $4025                                                            */
/*-------------------------------------------------------------------*/
static void Map20_Control( BYTE byData )
{
  BYTE byOld = Map20_Ctrl;

  Map20_Ctrl = byData;
  if ( ( byOld ^ byData ) & 0x08 )
    InfoNES_Mirroring( ( byData & 0x08 ) ? 0 : 1 );

  if ( ( byData & 3 ) != 1 )
  {
    /* The motor off, or the head sent back to the start */
    Map20_WriteEnd();
    Map20_Native = 0;
    Map20_Ready = 0;
    Map20_Spin = 0;
    Map20_Flags &= ~FDS_F_END;
  }
  else
  {
    if ( ( byOld & 3 ) != 1 )
    {
      Map20_Ready = 0;
      Map20_Spin = FDS_SPIN_LINES;
    }
    if ( !( byData & 0x04 ) )
    {
      if ( ( byOld & 0x04 ) && Map20_Ready )
        Map20_WriteBegin();
      if ( byData & 0x10 )
        Map20_WriteEnd();     /* the CRC follows: the block is whole */
    }
    else
      Map20_WriteEnd();
  }
  if ( !( byData & 0x40 ) )
    Map20_GapEnd = 0;
  Map20_Irq();
}

/*-------------------------------------------------------------------*/
/*  The side in the drive                                            */
/*-------------------------------------------------------------------*/
static void Map20_SetSide( BYTE bySide )
{
  if ( Map20_Side != 0xff )
    Map20_WriteEnd();
  Map20_Side = bySide;
  Map20_Ready = 0;
  Map20_Native = 0;
  if ( bySide != 0xff )
    Map20_BootRetry = 1;
  Map20_Flags &= ~FDS_F_END;
  Map20_Spin = ( bySide != 0xff && ( Map20_Ctrl & 3 ) == 1 ) ? FDS_SPIN_LINES : 0;
}

int NesDisk_Changed()
{
  return NesDisk_Sides() != 0 && Map20_Dirty;
}

void NesDisk_SetChanged( int bChanged )
{
  if ( NesDisk_Sides() != 0 )
    Map20_Dirty = (BYTE)bChanged;
}

void NesDisk_AutoSide( int bOn )
{
  if ( NesDisk_Sides() != 0 )
    Map20_AutoSide = (BYTE)bOn;
}

int NesDisk_BootError()
{
  return NesDisk_Sides() != 0 ? Map20_BootError : 0;
}

unsigned NesDisk_UnknownCalls( unsigned *pwLastAt )
{
  if ( NesDisk_Sides() == 0 )
    return 0;
  if ( pwLastAt )
    *pwLastAt = Map20_UnknownAt;
  return Map20_Unknown;
}

int NesDisk_Side()
{
  if ( NesDisk_Sides() == 0 )
    return -1;
  if ( Map20_Change )
    return Map20_Next;
  return Map20_Side == 0xff ? -1 : Map20_Side;
}

void NesDisk_Insert( int nSide )
{
  if ( NesDisk_Sides() == 0 )
    return;
  Map20_Change = 0;
  if ( nSide < 0 || nSide >= NesDisk_Sides() )
    Map20_SetSide( 0xff );
  else
  if ( Map20_Side == 0xff )
    Map20_SetSide( (BYTE)nSide );
  else
  if ( Map20_Side != nSide )
  {
    Map20_SetSide( 0xff );
    Map20_Next = (BYTE)nSide;
    Map20_Change = FDS_CHANGE_FRAMES;
  }
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 20                                             */
/*-------------------------------------------------------------------*/
void Map20_Init()
{
  /* ( Only a .fds file gets here: InfoNES_Reset() refuses a cartridge
       that says 20. Without a disk there is nothing to set up. ) */
  if ( NesDisk_Sides() == 0 )
  {
    Map0_Init();
    return;
  }

  /* Initialize Mapper */
  MapperInit = Map20_Init;

  /* Write to Mapper */
  MapperWrite = Map20_Write;

  /* Write to SRAM */
  MapperSram = Map0_Sram;

  /* Write to APU */
  MapperApu = Map20_Apu;

  /* Read from APU */
  MapperReadApu = Map20_ReadApu;

  /* Callback at VSync */
  MapperVSync = Map20_VSync;

  /* Callback at HSync */
  MapperHSync = Map20_HSync;

  /* Callback at PPU */
  MapperPPU = Map0_PPU;

  /* Callback at Rendering Screen ( 1:BG, 0:Sprite ) */
  MapperRenderScreen = Map0_RenderScreen;

  /* The RAM, as after power on, and the BIOS above it */
  InfoNES_MemorySet( SRAM, 0, SRAM_SIZE );
  InfoNES_MemorySet( DRAM, 0, DRAM_SIZE );
  Map20_BiosBuild();
  SRAMBANK = SRAM;
  ROMBANK0 = DRAM;
  ROMBANK1 = DRAM + 0x2000;
  ROMBANK2 = DRAM + 0x4000;
  ROMBANK3 = NesDisk_Bios();

  /* The adapter with its registers off ( its variables were cleared with
     DRAM ), the first side in the drive */
  Map20_Ctrl = 0x06;
  Map20_FileSize = 0x10000;
  Map20_AutoSide = 1;
  Map20_Side = 0xff;
  Map20_SetSide( 0 );
  InfoNES_Mirroring( 1 );
  Map20_SoundInit();

  /* Set up wiring of the interrupt pin */
  K6502_Set_Int_Wiring( 1, 1 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 20 Write Function: the RAM at $8000-$DFFF                 */
/*-------------------------------------------------------------------*/
void Map20_Write( WORD wAddr, BYTE byData )
{
  if ( wAddr < 0xe000 )
    DRAM[ wAddr - 0x8000 ] = byData;
}

/*-------------------------------------------------------------------*/
/*  Mapper 20 Write to APU Function: the adapter's registers         */
/*-------------------------------------------------------------------*/
void Map20_Apu( WORD wAddr, BYTE byData )
{
  switch ( wAddr )
  {
    case 0x4020:
      Map20_TimerLatch = ( Map20_TimerLatch & 0xff00 ) | byData;
      break;

    case 0x4021:
      Map20_TimerLatch = ( Map20_TimerLatch & 0x00ff ) | ( (WORD)byData << 8 );
      break;

    case 0x4022:
      if ( !( Map20_Enable & 1 ) )
        break;
      Map20_TimerCtl = byData & 3;
      if ( byData & 2 )
        /* ( Map20_HSync() takes a whole scanline off at this one's end ) */
        Map20_TimerCnt = Map20_TimerLatch + PPU_SliceClock + g_wPassedClocks;
      else
        Map20_Flags &= ~FDS_F_TIMER;
      Map20_Irq();
      break;

    case 0x4023:
      Map20_Enable = byData;
      if ( !( byData & 1 ) )
      {
        Map20_TimerCtl = 0;
        Map20_Flags &= ~( FDS_F_TIMER | FDS_F_BYTE );
        Map20_Control( 0x06 );
      }
      break;

    case 0x4024:
      Map20_WrData = byData;
      Map20_Flags &= ~FDS_F_BYTE;
      Map20_Irq();
      break;

    case 0x4025:
      if ( !Map20_InTrap )
        Map20_Native = 0;     /* the game's own write: the drive is the game's */
      if ( Map20_Enable & 1 )
        Map20_Control( byData );
      break;

    case 0x4026:
      if ( Map20_Enable & 1 )
        Map20_ExtOut = byData;
      break;

    case FDS_TRAP:
      Map20_Trap( byData );
      break;

    default:
      if ( wAddr >= 0x4040 && wAddr <= 0x408a )
        Map20_SoundWrite( wAddr, byData );
      break;
  }
}

/*-------------------------------------------------------------------*/
/*  Mapper 20 Read from APU Function                                 */
/*-------------------------------------------------------------------*/
BYTE Map20_ReadApu( WORD wAddr )
{
  BYTE byRet;

  switch ( wAddr )
  {
    case 0x4030:
      /* The timer's interrupt is taken back by this, the byte's is not */
      byRet = ( Map20_Flags & ( FDS_F_TIMER | FDS_F_END | FDS_F_BYTE ) ) | ( Map20_Ctrl & 0x08 );
      Map20_Flags &= ~FDS_F_TIMER;
      Map20_Irq();
      return byRet;

    case 0x4031:
      Map20_Flags &= ~FDS_F_BYTE;
      Map20_Irq();
      return Map20_RdData;

    case 0x4032:
      /* Bit 0: no disk, bit 1: the head is not on it, bit 2: no disk or
         one that may not be written */
      if ( Map20_Side == 0xff )
        return 0x47;
      return Map20_Ready ? 0x40 : 0x42;

    case 0x4033:
      /* Bit 7: the drive has power, seen while the motor runs */
      return ( Map20_ExtOut & 0x7f ) | ( ( Map20_Ctrl & 0x02 ) ? 0x00 : 0x80 );

    case FDS_TRAP_S:
      return Map20_TrapS;
  }
  if ( wAddr >= 0x4040 && wAddr <= 0x4097 )
    return Map20_SoundRead( wAddr );
  return (BYTE)( wAddr >> 8 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 20 H-Sync Function                                        */
/*-------------------------------------------------------------------*/
void Map20_HSync()
{
  /* The timer: a counter of clocks */
  if ( Map20_TimerCtl & 2 )
  {
    Map20_TimerCnt -= STEP_PER_SCANLINE;
    if ( Map20_TimerCnt <= 0 )
    {
      Map20_Flags |= FDS_F_TIMER;
      if ( Map20_TimerCtl & 1 )
      {
        Map20_TimerCnt += Map20_TimerLatch + 1;
        if ( Map20_TimerCnt <= 0 )
          Map20_TimerCnt = 1;     /* ( more than one a scanline: one a scanline ) */
      }
      else
        Map20_TimerCtl = 0;
    }
  }

  /* The drive: a byte's time */
  if ( ( Map20_Ctrl & 3 ) == 1 && Map20_Side != 0xff )
  {
    if ( Map20_Spin && --Map20_Spin == 0 )
      Map20_HeadStart();
    if ( Map20_Ready || ( Map20_Flags & FDS_F_END ) )
    {
      unsigned nPhase = Map20_Phase + FDS_BYTE_PHASE;
      Map20_Phase = (BYTE)nPhase;
      if ( nPhase >= 256 )
        Map20_ByteClock();
    }
  }

  /* An interrupt not taken back yet is asked for again */
  if ( ( Map20_Flags & FDS_F_TIMER ) || ( ( Map20_Flags & FDS_F_BYTE ) && ( Map20_Ctrl & 0x80 ) ) )
    IRQ_REQ
}

/*-------------------------------------------------------------------*/
/*  Mapper 20 V-Sync Function                                        */
/*-------------------------------------------------------------------*/
void Map20_VSync()
{
  /* A side being changed: the other one goes in */
  if ( Map20_Change && --Map20_Change == 0 )
    Map20_SetSide( Map20_Next );
}

#include "InfoNES_Mapper_020_Bios.cpp"
