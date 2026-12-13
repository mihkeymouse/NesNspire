// unit-sources: src/InfoNES.cpp src/InfoNES_Mapper.cpp src/InfoNES_pAPU.cpp src/K6502.cpp src/NES_Video.cpp src/NES_State.cpp
// unit-flags: -Isrc -Itests -include tests/fds/rw_log.h
/* The Disk System's RAM adapter and drive ( src/mapper/InfoNES_Mapper_020.cpp ) as a game's own code sees
   them through the registers, with no BIOS routine in between: the drive's status at $4032 with a side in,
   out, and being changed; the expansion port at $4026 / $4033; the mirroring of $4025 bit 3 and its echo
   at $4030; the timer interrupt ( $4020-$4023, $4030 ) counted by a 6502 handler, once and repeating; and the
   drive's bytes ( $4025, $4030, $4031, $4024 ): a block read by polling and by interrupt, with its CRC, and
   a block written over another. Expected values come from the NESdev wiki's description of the adapter and
   from the test disk's bytes, not from the emulator. */
#include "unit.h"
#include <stddef.h>
#define main host_main
#include "host_main.cpp"
#undef main
#include "fds/machine.h"
#include "fds/cases.h"

/* CRC-16/KERMIT ( polynomial $1021 reflected, start 0 ), as the drive puts it after a block: over the
   block's $80 mark and its bytes, low byte first */
static unsigned crc16( const BYTE *p, size_t n, unsigned nCrc = 0 )
{
  while ( n-- )
  {
    nCrc ^= *p++;
    for ( int b = 0; b < 8; ++b )
      nCrc = ( nCrc & 1 ) ? ( nCrc >> 1 ) ^ 0x8408 : nCrc >> 1;
  }
  return nCrc;
}

static unsigned block_crc( const BYTE *pBlock, size_t n )
{
  static const BYTE abyMark[ 1 ] = { 0x80 };
  return crc16( pBlock, n, crc16( abyMark, 1 ) );
}

/* The test disk, side A in, memory from a seed, the CPU waiting in a loop with interrupts off */
static void machine()
{
  fds_test_disk();
  CHECK_EQ( fds_machine(), 0 );
  pad_fixed = 0;
  fds_state( 7 );
  F |= 0x04;
}

/* A 6502 handler for the game's IRQ vector at $DF00: counts in $F0 / $F2, reads $4030 ( which takes the
   timer's interrupt back ), and with $F1 set also takes a drive byte from $4031 into $0200,Y */
static void irq_handler()
{
  static const BYTE aby[] = {
    0x48,                   /* PHA */
    0xe6, 0xf0,             /* INC $F0 */
    0xd0, 0x02,             /* BNE +2 */
    0xe6, 0xf2,             /* INC $F2 */
    0xad, 0x30, 0x40,       /* LDA $4030 */
    0xa5, 0xf1,             /* LDA $F1 */
    0xf0, 0x07,             /* BEQ +7 */
    0xad, 0x31, 0x40,       /* LDA $4031 */
    0x99, 0x00, 0x02,       /* STA $0200,Y */
    0xc8,                   /* INY */
    0x68,                   /* PLA */
    0x40,                   /* RTI */
  };
  fds_poke_bytes( 0xdf00, aby, sizeof aby );
  fds_poke( 0xdffe, 0x00 );
  fds_poke( 0xdfff, 0xdf );
  RAM[ 0x101 ] = 0xc0;      /* the interrupt is the game's ( the BIOS goes on through $DFFE ) */
  RAM[ 0xf0 ] = 0;
  RAM[ 0xf1 ] = 0;
  RAM[ 0xf2 ] = 0;
}

static void status_and_sides()
{
  machine();
  /* a side in: bit 0 ( no disk ) and bit 2 ( not writable ) clear */
  CHECK_EQ( K6502_BusRead( 0x4032 ) & 0x05, 0 );
  CHECK_EQ( NesDisk_Side(), 0 );
  /* out: all three set */
  NesDisk_Insert( -1 );
  CHECK_EQ( NesDisk_Side(), -1 );
  CHECK_EQ( K6502_BusRead( 0x4032 ) & 0x07, 0x07 );
  /* in again from an empty drive: at once */
  NesDisk_Insert( 1 );
  CHECK_EQ( NesDisk_Side(), 1 );
  CHECK_EQ( K6502_BusRead( 0x4032 ) & 0x01, 0 );
  /* another side while one is in: out first for a while ( the game sees it go ), then in */
  NesDisk_Insert( 0 );
  CHECK_EQ( NesDisk_Side(), 0 );                    /* ( the side that is going in ) */
  CHECK_EQ( K6502_BusRead( 0x4032 ) & 0x01, 0x01 );
  fds_frames( 30 );
  CHECK_EQ( K6502_BusRead( 0x4032 ) & 0x01, 0x01 );
  fds_frames( 40 );
  CHECK_EQ( K6502_BusRead( 0x4032 ) & 0x05, 0 );
  /* sides that are not there take the disk out */
  NesDisk_Insert( 2 );
  CHECK_EQ( NesDisk_Side(), -1 );

  /* the expansion port: what was written to $4026 comes back at $4033 ( bits 0-6 ); bit 7 says the
     battery is good while the motor runs */
  machine();
  K6502_BusWrite( 0x4026, 0x55 );
  CHECK_EQ( K6502_BusRead( 0x4033 ) & 0x7f, 0x55 );
  K6502_BusWrite( 0x4025, 0x2d );
  CHECK_EQ( K6502_BusRead( 0x4033 ) & 0x80, 0x80 );
  K6502_BusWrite( 0x4026, 0x2a );
  CHECK_EQ( K6502_BusRead( 0x4033 ) & 0x7f, 0x2a );
  /* with the adapter's disk registers off ( $4023 bit 0 ), $4026 is not taken */
  K6502_BusWrite( 0x4023, 0x00 );
  K6502_BusWrite( 0x4026, 0x11 );
  CHECK_EQ( K6502_BusRead( 0x4033 ) & 0x7f, 0x2a );
}

static void mirroring()
{
  machine();
  /* $4025 bit 3: horizontal ( $2000 = $2400 ), clear: vertical ( $2000 = $2800 ); $4030 bit 3 says it */
  K6502_BusWrite( 0x4025, 0x2e | 0x08 );
  CHECK( PPUBANK[ NAME_TABLE0 ] == PPUBANK[ NAME_TABLE1 ] );
  CHECK( PPUBANK[ NAME_TABLE0 ] != PPUBANK[ NAME_TABLE2 ] );
  CHECK_EQ( K6502_BusRead( 0x4030 ) & 0x08, 0x08 );
  K6502_BusWrite( 0x4025, 0x26 );
  CHECK( PPUBANK[ NAME_TABLE0 ] == PPUBANK[ NAME_TABLE2 ] );
  CHECK( PPUBANK[ NAME_TABLE0 ] != PPUBANK[ NAME_TABLE1 ] );
  CHECK_EQ( K6502_BusRead( 0x4030 ) & 0x08, 0 );
  /* the adapter's disk registers off: $4025 is not taken */
  K6502_BusWrite( 0x4023, 0x00 );
  K6502_BusWrite( 0x4025, 0x2e );
  CHECK( PPUBANK[ NAME_TABLE0 ] == PPUBANK[ NAME_TABLE2 ] );
}

/* The timer: started with the reload value nLatch, repeating or not; the interrupts counted over nFrames */
static int timer_irqs( unsigned nLatch, BYTE byCtl, int nFrames, int bEnabled = 1 )
{
  machine();
  irq_handler();
  if ( !bEnabled )
    K6502_BusWrite( 0x4023, 0x00 );
  K6502_BusWrite( 0x4020, (BYTE)nLatch );
  K6502_BusWrite( 0x4021, (BYTE)( nLatch >> 8 ) );
  K6502_BusWrite( 0x4022, byCtl );
  F &= ~0x04;
  fds_frames( nFrames );
  F |= 0x04;
  K6502_BusWrite( 0x4022, 0x00 );
  return RAM[ 0xf0 ] | ( RAM[ 0xf2 ] << 8 );
}

static void timer()
{
  /* The counter counts the CPU's clocks down and is reloaded at 0: an interrupt every reload + 1 clocks.
     The emulator's frame is 263 scanlines of 113 clocks ( STEP_PER_SCANLINE ), 29719 clocks: a reload of
     5000 gives 59.4 in ten frames; 300 gives 9873.4 in a hundred ( 301 would give 9840.7 ) */
  int n = timer_irqs( 5000, 0x03, 10 );
  CHECK( n >= 58 && n <= 60 );
  n = timer_irqs( 2000, 0x03, 4 );                  /* 59.4 in four frames */
  CHECK( n >= 58 && n <= 60 );
  n = timer_irqs( 300, 0x03, 100 );
  CHECK( n >= 9871 && n <= 9875 );
  if ( n < 9871 || n > 9875 )
    fprintf( stderr, "  ( %d timer interrupts in 100 frames )\n", n );
  /* not repeating: one */
  CHECK_EQ( timer_irqs( 5000, 0x02, 10 ), 1 );
  /* not started: none */
  CHECK_EQ( timer_irqs( 5000, 0x01, 10 ), 0 );
  CHECK_EQ( timer_irqs( 5000, 0x00, 10 ), 0 );
  /* the adapter's disk registers off: $4022 is not taken */
  CHECK_EQ( timer_irqs( 5000, 0x03, 10, 0 ), 0 );

  /* with interrupts off the timer's flag is at $4030 bit 0 until $4030 is read */
  machine();
  K6502_BusWrite( 0x4020, 0x10 );
  K6502_BusWrite( 0x4021, 0x00 );
  K6502_BusWrite( 0x4022, 0x02 );
  fds_frames( 1 );
  CHECK_EQ( K6502_BusRead( 0x4030 ) & 0x01, 0x01 );
  CHECK_EQ( K6502_BusRead( 0x4030 ) & 0x01, 0 );
  /* $4023 bit 0 cleared stops the timer and takes its flag back */
  K6502_BusWrite( 0x4022, 0x03 );
  fds_frames( 1 );
  K6502_BusWrite( 0x4023, 0x00 );
  CHECK_EQ( K6502_BusRead( 0x4030 ) & 0x01, 0 );
  fds_frames( 1 );
  CHECK_EQ( K6502_BusRead( 0x4030 ) & 0x01, 0 );
}

/* 6502 code: the motor on to read, wait until the head is on the disk, then the drive's bytes of the next
   block: n of them by polling $4030 bit 7 into $0200 on ( bIrq: by the interrupt handler, Y counting ) */
static void emit_read( FdsCall *c, int n, int bIrq, int bStart )
{
  static const BYTE abyStart[] = {
    0xa9, 0x2e, 0x8d, 0x25, 0x40,       /* LDA #$2E, STA $4025: the head back to the start */
    0xa9, 0x2d, 0x8d, 0x25, 0x40,       /* LDA #$2D, STA $4025: the motor on, reading */
    0xad, 0x32, 0x40,                   /* wait: LDA $4032 */
    0x29, 0x02,                         /* AND #$02 */
    0xd0, 0xf9,                         /* BNE wait */
  };
  if ( bStart )
    for ( size_t i = 0; i < sizeof abyStart; ++i )
      fds_emit( c, abyStart[ i ] );
  /* bit 6 off and on: wait for the next block's mark */
  fds_emit_lda( c, 0x2d );
  fds_emit_sta( c, 0x4025 );
  fds_emit( c, 0xad );                  /* LDA $4031: a byte that came in meanwhile taken back */
  fds_emit_word( c, 0x4031 );
  fds_emit_lda( c, bIrq ? 0xed : 0x6d );
  fds_emit_sta( c, 0x4025 );
  if ( bIrq )
  {
    fds_emit( c, 0x58 );                /* CLI */
    fds_emit( c, 0xc0 );                /* wait: CPY #n */
    fds_emit( c, (BYTE)n );
    fds_emit( c, 0xd0 );                /* BNE wait */
    fds_emit( c, 0xfc );
    fds_emit( c, 0x78 );                /* SEI */
    return;
  }
  fds_emit( c, 0x2c );                  /* poll: BIT $4030 */
  fds_emit_word( c, 0x4030 );
  fds_emit( c, 0x10 );                  /* BPL poll */
  fds_emit( c, 0xfb );
  fds_emit( c, 0xad );                  /* LDA $4031 */
  fds_emit_word( c, 0x4031 );
  fds_emit( c, 0x99 );                  /* STA $0200,Y */
  fds_emit_word( c, 0x0200 );
  fds_emit( c, 0xc8 );                  /* INY */
  fds_emit( c, 0xc0 );                  /* CPY #n */
  fds_emit( c, (BYTE)n );
  fds_emit( c, 0xd0 );                  /* BNE poll */
  fds_emit( c, 0xf0 );
}

static void read_bytes( int bIrq )
{
  FdsCall call;
  const BYTE *pSide;
  unsigned nCrc;

  machine();
  pSide = NesDisk_Data( 0 );
  irq_handler();
  RAM[ 0xf1 ] = (BYTE)bIrq;
  memset( &RAM[ 0x200 ], 0xee, 0x100 );
  memset( &call, 0, sizeof call );
  call.s = 0xf0;
  call.p = 0x04;
  call.y = 0;
  /* the disk's first block and its CRC: 58 bytes; then the block of the number of files and its CRC */
  emit_read( &call, 58, bIrq, 1 );
  emit_read( &call, 62, bIrq, 0 );
  fds_emit_done( &call );
  CHECK( fds_call( &call, 200 ) > 0 );
  CHECK_EQ( Y, 62 );
  CHECK( memcmp( &RAM[ 0x200 ], pSide, 56 ) == 0 );
  nCrc = block_crc( pSide, 56 );
  CHECK_EQ( RAM[ 0x200 + 56 ], nCrc & 0xff );
  CHECK_EQ( RAM[ 0x200 + 57 ], nCrc >> 8 );
  CHECK_EQ( RAM[ 0x200 + 58 ], 0x02 );
  CHECK_EQ( RAM[ 0x200 + 59 ], FDS_TEST_FILES_A );
  nCrc = block_crc( pSide + 56, 2 );
  CHECK_EQ( RAM[ 0x200 + 60 ], nCrc & 0xff );
  CHECK_EQ( RAM[ 0x200 + 61 ], nCrc >> 8 );
  CHECK_EQ( RAM[ 0x200 + 62 ], 0xee );              /* nothing more */
  if ( bIrq )
    CHECK_EQ( RAM[ 0xf0 ], 62 );                    /* an interrupt a byte */
  CHECK_EQ( NesDisk_Changed(), 0 );
}

/* A block written by the game's code: the first block read, then the drive turned to writing, gap bytes,
   the $80 mark, the new block of the number of files ( 2 files ), its CRC asked for with $4025 bit 4 */
static void write_bytes()
{
  static const BYTE abyOut[] = { 0, 0, 0, 0, 0, 0, 0, 0, 0x80, 0x02, 0x02 };
  FdsCall call;
  BYTE abyBefore[ DISK_SIDE_BYTES ];

  machine();
  memcpy( abyBefore, NesDisk_Data( 0 ), DISK_SIDE_BYTES );
  memcpy( &RAM[ 0x300 ], abyOut, sizeof abyOut );
  memset( &call, 0, sizeof call );
  call.s = 0xf0;
  call.p = 0x04;
  emit_read( &call, 58, 0, 1 );
  /* the first byte to write, then writing ( bit 2 clear ) */
  fds_emit_lda( &call, 0x00 );
  fds_emit_sta( &call, 0x4024 );
  fds_emit_lda( &call, 0x69 );
  fds_emit_sta( &call, 0x4025 );
  static const BYTE abyLoop[] = {
    0xa2, 0x01,                         /* LDX #1 */
    0x2c, 0x30, 0x40,                   /* poll: BIT $4030 */
    0x10, 0xfb,                         /* BPL poll */
    0xbd, 0x00, 0x03,                   /* LDA $0300,X */
    0x8d, 0x24, 0x40,                   /* STA $4024 */
    0xe8,                               /* INX */
    0xe0, sizeof abyOut,                /* CPX #n */
    0xd0, 0xf0,                         /* BNE poll */
    0x2c, 0x30, 0x40,                   /* last: BIT $4030 ( the last byte taken ) */
    0x10, 0xfb,                         /* BPL last */
    0xa9, 0x79, 0x8d, 0x25, 0x40,       /* LDA #$79, STA $4025: the CRC */
    0xa9, 0x2e, 0x8d, 0x25, 0x40,       /* LDA #$2E, STA $4025: the motor off */
  };
  for ( size_t i = 0; i < sizeof abyLoop; ++i )
    fds_emit( &call, abyLoop[ i ] );
  fds_emit_done( &call );
  CHECK( fds_call( &call, 200 ) > 0 );
  /* the block of the number of files says 2 now; nothing else of the side changed */
  CHECK_EQ( NesDisk_Data( 0 )[ 56 ], 0x02 );
  CHECK_EQ( NesDisk_Data( 0 )[ 57 ], 0x02 );
  CHECK( memcmp( NesDisk_Data( 0 ), abyBefore, 56 ) == 0 );
  CHECK( memcmp( NesDisk_Data( 0 ) + 58, abyBefore + 58, DISK_SIDE_BYTES - 58 ) == 0 );
  CHECK_EQ( NesDisk_Changed(), 1 );
  /* the .fds file's own copy is not written */
  CHECK_EQ( NesDisk_Original( 0 )[ 57 ], FDS_TEST_FILES_A );
  /* read back by the game: the new block, and its CRC */
  memset( &call, 0, sizeof call );
  call.s = 0xf0;
  call.p = 0x04;
  memset( &RAM[ 0x200 ], 0xee, 0x100 );
  emit_read( &call, 58, 0, 1 );
  emit_read( &call, 62, 0, 0 );
  fds_emit_done( &call );
  CHECK( fds_call( &call, 200 ) > 0 );
  CHECK_EQ( RAM[ 0x200 + 59 ], 0x02 );
  unsigned nCrc = block_crc( NesDisk_Data( 0 ) + 56, 2 );
  CHECK_EQ( RAM[ 0x200 + 60 ], nCrc & 0xff );
  CHECK_EQ( RAM[ 0x200 + 61 ], nCrc >> 8 );
}

/* A side the game asks for is put in by itself ( NesDisk_AutoSide ), on from the start and after a reset
   ( the other tests' machine turns it off: they hold the BIOS to a real one's errors ) */
static void auto_side()
{
  static const BYTE abyB[] = { 0x02, 0xff };
  FdsCall call;

  for ( int nReset = 0; nReset < 2; ++nReset )
  {
    fds_test_disk();
    free( ROM );
    ROM = NULL;
    CHECK( InfoNES_ReadRomImage( fds_image, fds_image_size ) == NULL );
    InfoNES_Init();
    InfoNES_SetupChrCache();
    CHECK_EQ( InfoNES_Reset(), 0 );
    if ( nReset )
    {
      NesDisk_AutoSide( 0 );
      CHECK_EQ( InfoNES_Reset(), 0 );
    }
    APU_Mute = 1;
    FrameSkip = 0x7fff;
    frame_no = 0;
    quit = 0;
    pad_fixed = 0;
    fds_state( 5 );
    CHECK_EQ( NesDisk_Side(), 0 );
    /* LoadFiles for the file of ID 2 of this game's side B, side A in: side B goes in, no error */
    fds_ask_any();
    fds_poke( AT_DISK_ID + 6, 0x01 );
    fds_list( abyB, sizeof abyB );
    memset( &call, 0, sizeof call );
    call.s = 0xf0;
    call.p = 0x04;
    fds_jsr( &call, 0xe1f8, fds_two_ptrs, 2 );
    CHECK( fds_call( &call, 900 ) > 0 );
    CHECK_EQ( A, 0 );
    CHECK_EQ( Y, 1 );
    CHECK_EQ( NesDisk_Side(), 1 );
  }
}

int main()
{
  /* the CRC as the drive makes it: CRC-16/KERMIT's check value */
  CHECK_EQ( crc16( (const BYTE *)"123456789", 9 ), 0x2189 );
  status_and_sides();
  mirroring();
  timer();
  read_bytes( 0 );
  read_bytes( 1 );
  write_bytes();
  auto_side();
  free( ROM );
  ROM = NULL;
  return unit_done();
}
