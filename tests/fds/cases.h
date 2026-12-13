// tests/fds/cases.h: the calls of BIOS routines the Disk System tests make: for each a name, the disk, and
// how the machine's memory and registers are set up from a seed ( after tests/fds/machine.h's fds_state() ).
// tests/fds_diff.cpp runs each on the emulator's BIOS and on a real one and compares; the unit test
// tests/unit/fds_bios_test.cpp runs them on the emulator's BIOS alone, against results that were written
// down from the real one.
#ifndef FDS_CASES_H_INCLUDED
#define FDS_CASES_H_INCLUDED

/* Where the cases keep what they hand to the routines */
#define AT_DISK_ID    0x0400      /* the ten bytes that say which disk is asked for */
#define AT_LIST       0x0410      /* IDs of files to load */
#define AT_FILE       0x0430      /* a file header to write */
#define AT_INFO       0x0500      /* GetDiskInfo's answer */
#define AT_DATA       0x6200      /* bytes for a routine */
#define AT_STRUCT     0x6100      /* picture memory structures */

static const BYTE fds_id_side_a[ 10 ] = { 0x01, 'T', 'S', 'T', ' ', 0, 0, 0, 0, 0 };

struct FdsCase
{
  const char *pszName;
  void ( *pSetup )( FdsCall *pCall );
  void ( *pDisk )();          /* the disk, if not the test disk */
  int nSide;                  /* the side in the drive: 0, 1, or -1 for none */
  int nMaxFrames;             /* 0: 900 */
};

/* A call as a game makes it: JSR, what the routine wants behind it, the end */
static void fds_jsr( FdsCall *pCall, unsigned wRoutine, const unsigned *pwBehind = NULL, int nBehind = 0 )
{
  fds_emit_jsr( pCall, wRoutine );
  for ( int n = 0; n < nBehind; ++n )
    fds_emit_word( pCall, pwBehind[ n ] );
  fds_emit_done( pCall );
}

/* The same from a subroutine of the test's that returns at once, for the
   routines that look at their caller's caller */
static void fds_jsr2( FdsCall *pCall, unsigned wRoutine, const unsigned *pwBehind, int nBehind )
{
  unsigned wSub = FDS_CALL_AT + 3 + 2 * nBehind + 3;
  fds_emit_jsr( pCall, wSub );
  for ( int n = 0; n < nBehind; ++n )
    fds_emit_word( pCall, pwBehind[ n ] );
  fds_emit_done( pCall );
  fds_emit_jsr( pCall, wRoutine );
  fds_emit( pCall, 0x60 );
}

/*-------------------------------------------------------------------*/
/*  The screen, the picture memory, the pads                         */
/*-------------------------------------------------------------------*/

static void case_e161( FdsCall *c ) { fds_jsr( c, 0xe161 ); }
static void case_e16b( FdsCall *c ) { fds_jsr( c, 0xe16b ); }
static void case_e171( FdsCall *c ) { fds_jsr( c, 0xe171 ); }
static void case_e178( FdsCall *c ) { fds_jsr( c, 0xe178 ); }
static void case_e17e( FdsCall *c ) { fds_jsr( c, 0xe17e ); }
static void case_e185( FdsCall *c ) { fds_jsr( c, 0xe185 ); }
static void case_vintwait( FdsCall *c ) { fds_jsr( c, 0xe1b2 ); }

static void case_delay131( FdsCall *c ) { fds_jsr( c, 0xe149 ); }
static void case_delayms( FdsCall *c )  { c->y = (BYTE)( 1 + fds_rand() % 20 ); fds_jsr( c, 0xe153 ); }

/* Picture memory structures at AT_STRUCT: a few strings, one of them
   reached through a call and a return */
static unsigned fds_put_struct( unsigned wAt, int nStrings )
{
  for ( int n = 0; n < nStrings; ++n )
  {
    unsigned nKind = fds_rand() % 8;
    BYTE byLen = (BYTE)( 1 + fds_rand() % 12 );
    BYTE byHigh = (BYTE)( nKind == 0 ? 0x3f : 0x20 + fds_rand() % 16 );
    fds_poke( wAt++, byHigh );
    fds_poke( wAt++, (BYTE)( nKind == 0 ? ( fds_rand() & 0x10 ) : fds_rand() ) );
    if ( nKind == 1 )
      byLen = 0;                        /* 0 is 64 */
    if ( nKind == 2 || nKind == 3 )
    {
      fds_poke( wAt++, byLen | 0x40 | ( nKind == 3 ? 0x80 : 0 ) );
      fds_poke( wAt++, (BYTE)fds_rand() );
    }
    else
    {
      fds_poke( wAt++, byLen | ( nKind == 4 ? 0x80 : 0 ) );
      for ( int i = 0; i < ( byLen ? byLen : 64 ); ++i )
        fds_poke( wAt++, (BYTE)fds_rand() );
    }
  }
  return wAt;
}

static void case_vramstruct( FdsCall *c )
{
  unsigned wAt = AT_STRUCT, wSub = AT_STRUCT + 0x300, w = AT_STRUCT;
  unsigned nKind = fds_rand() % 4;

  wAt = fds_put_struct( wAt, 1 + fds_rand() % 3 );
  if ( nKind == 0 )
  {
    /* a call to more of them, which end with a return */
    fds_poke( wAt++, 0x4c );
    fds_poke( wAt++, (BYTE)wSub );
    fds_poke( wAt++, (BYTE)( wSub >> 8 ) );
    wSub = fds_put_struct( wSub, 2 );
    fds_poke( wSub, 0x60 );
    wAt = fds_put_struct( wAt, 1 );
  }
  fds_poke( wAt, (BYTE)( nKind == 1 ? 0x80 : 0xff ) );
  fds_jsr( c, 0xe7bb, &w, 1 );
}

static void case_fetchptr( FdsCall *c )
{
  unsigned w = fds_rand() & 0xffff;
  fds_jsr2( c, 0xe844, &w, 1 );
}

static void case_writevrambuf( FdsCall *c )
{
  unsigned wAt = 0x302;
  int nStrings = (int)( fds_rand() % 4 );

  for ( int n = 0; n < nStrings; ++n )
  {
    BYTE byLen = (BYTE)( 1 + fds_rand() % 10 );
    int bPal = fds_rand() % 5 == 0;
    fds_poke( wAt++, (BYTE)( bPal ? 0x3f : 0x20 + fds_rand() % 16 ) );
    fds_poke( wAt++, (BYTE)( bPal ? 0x00 : fds_rand() ) );
    fds_poke( wAt++, byLen );
    for ( int i = 0; i < byLen; ++i )
      fds_poke( wAt++, (BYTE)fds_rand() );
  }
  fds_poke( wAt, 0xff );
  fds_poke( 0x300, 0x7d );
  fds_poke( 0x301, (BYTE)( wAt - 0x302 ) );
  fds_jsr( c, 0xe86a );
}

static void case_readvrambuf( FdsCall *c )
{
  c->x = (BYTE)( 0x80 + fds_rand() % 0x20 );
  c->y = (BYTE)( 1 + fds_rand() % 6 );
  for ( int n = 0; n < 8; ++n )
  {
    fds_poke( 0x300 + c->x + 3 * n, (BYTE)( fds_rand() % 0x3f ) );
    fds_poke( 0x300 + c->x + 3 * n + 1, (BYTE)fds_rand() );
  }
  fds_jsr( c, 0xe8b3 );
}

static void case_preparestring( FdsCall *c )
{
  unsigned w = AT_DATA;
  unsigned nKind = fds_rand() % 4;

  fds_poke( 0x300, 0x7d );
  fds_poke( 0x301, (BYTE)( nKind == 0 ? 0x78 : nKind == 1 ? 0x7c : fds_rand() % 0x40 ) );   /* little or no room, or room */
  c->a = (BYTE)( 0x20 + fds_rand() % 16 );
  c->y = (BYTE)( 1 + fds_rand() % 12 );
  fds_jsr( c, 0xe8d2, &w, 1 );
}

static void case_preparestrings( FdsCall *c )
{
  unsigned w = AT_DATA;
  unsigned nKind = fds_rand() % 4;

  fds_poke( 0x300, 0x7d );
  fds_poke( 0x301, (BYTE)( nKind == 0 ? 0x60 : fds_rand() % 0x20 ) );
  fds_poke( AT_DATA, (BYTE)( ( ( 1 + fds_rand() % 4 ) << 4 ) | ( 1 + fds_rand() % 9 ) ) );
  c->a = (BYTE)( 0x20 + fds_rand() % 16 );
  fds_jsr( c, 0xe8e1, &w, 1 );
}

static void case_getvrambyte( FdsCall *c )
{
  unsigned nKind = fds_rand() % 3;

  c->x = (BYTE)( 0x80 + fds_rand() % 0x20 );
  c->y = (BYTE)( fds_rand() % 6 );
  if ( nKind )
  {
    /* The entry has the address asked for; or only its low byte */
    fds_poke( 0x300 + c->x + 3 * c->y, RAM[ 0 ] );
    fds_poke( 0x300 + c->x + 3 * c->y + 1, (BYTE)( nKind == 1 ? RAM[ 1 ] : RAM[ 1 ] + 1 ) );
  }
  fds_jsr( c, 0xe94f );
}

static void case_pixel2nam( FdsCall *c ) { fds_jsr( c, 0xe97d ); }
static void case_nam2pixel( FdsCall *c ) { fds_jsr( c, 0xe997 ); }

static void case_random( FdsCall *c )
{
  c->x = (BYTE)( 0x10 + fds_rand() % 0xc0 );
  c->y = (BYTE)( 1 + fds_rand() % 8 );
  fds_jsr( c, 0xe9b1 );
}

static void case_spritedma( FdsCall *c ) { fds_jsr( c, 0xe9c8 ); }

static void case_counterlogic( FdsCall *c )
{
  c->x = (BYTE)( 0x20 + fds_rand() % 0x10 );
  c->a = (BYTE)( c->x + 1 + fds_rand() % 6 );
  c->y = (BYTE)( c->a + 1 + fds_rand() % 6 );
  for ( BYTE by = c->x; by <= c->y; ++by )
    RAM[ by ] = (BYTE)( fds_rand() % 4 ? fds_rand() % 12 : 0 );
  if ( fds_rand() % 3 == 0 )
    RAM[ c->x ] = 0;
  fds_jsr( c, 0xe9d3 );
}

static void case_readpads( FdsCall *c )         { fds_jsr( c, 0xe9eb ); }
static void case_orpads( FdsCall *c )           { fds_jsr( c, 0xea0d ); }
static void case_readdownpads( FdsCall *c )     { fds_jsr( c, 0xea1a ); }
static void case_readordownpads( FdsCall *c )   { fds_jsr( c, 0xea1f ); }
static void case_readdownverify( FdsCall *c )   { fds_jsr( c, 0xea36 ); }
static void case_readordownverify( FdsCall *c ) { fds_jsr( c, 0xea4c ); }
static void case_readdownexp( FdsCall *c )      { fds_jsr( c, 0xea68 ); }
static void case_readkeyboard( FdsCall *c )     { fds_jsr( c, 0xeb13 ); }

static void case_vramfill( FdsCall *c )
{
  unsigned nKind = fds_rand() % 3;

  c->a = (BYTE)( nKind == 0 ? fds_rand() % 0x20 : 0x20 + 4 * ( fds_rand() % 4 ) );
  if ( nKind == 2 )
    c->a = (BYTE)( 0x20 + fds_rand() % 0x10 );
  fds_jsr( c, 0xea84 );
}

static void case_memfill( FdsCall *c )
{
  static const BYTE abyFirst[] = { 0x03, 0x05, 0x60, 0x7e, 0x90 };
  c->x = abyFirst[ fds_rand() % 5 ];
  c->y = (BYTE)( c->x + fds_rand() % 3 );
  fds_jsr( c, 0xead2 );
}

static void case_setscroll( FdsCall *c ) { fds_jsr( c, 0xeaea ); }

/* JumpEngine: a table of places behind the JSR, A says which */
static void case_jumpengine( FdsCall *c )
{
  c->a = (BYTE)( fds_rand() % 8 );
  fds_emit_jsr( c, 0xeafd );
  for ( int n = 0; n < 8; ++n )
    fds_emit_word( c, FDS_DONE_AT + 3 * ( 1 + ( n * 5 ) % 8 ) );
}

static void case_loadtileset( FdsCall *c )
{
  unsigned w = AT_DATA;
  c->a = (BYTE)fds_rand();
  c->x = (BYTE)( 1 + fds_rand() % 6 );
  c->y = (BYTE)( fds_rand() % 0x20 );
  fds_jsr( c, 0xebaf, &w, 1 );
}

/* $EC22: an object of sprites described at the pointer $00 */
static void case_uploadobject( FdsCall *c )
{
  BYTE aby[ 12 ];
  unsigned nKind = fds_rand() % 8;

  fds_rand_bytes( aby, sizeof aby );
  aby[ 0 ] = (BYTE)( nKind == 0 ? 0x80 : nKind == 1 ? 0x01 : 0x00 );         /* hidden, not to be done, shown */
  aby[ 6 ] = (BYTE)( fds_rand() & 1 ? 0x00 : 0x62 );                         /* tiles counted up, or from a table */
  aby[ 10 ] = (BYTE)( ( ( 1 + fds_rand() % 4 ) << 4 ) | ( 1 + fds_rand() % 4 ) );
  if ( nKind == 2 )
    aby[ 10 ] &= fds_rand() & 1 ? 0xf0 : 0x0f;                               /* none across, or none down */
  aby[ 11 ] = (BYTE)( fds_rand() & 0xfc );
  if ( aby[ 6 ] == 0 )
  {
    /* ( not past $00FF: a table in the stack's page would be read from below the stack pointer ) */
    aby[ 5 ] &= 0x07;
    aby[ 7 ] &= 0x7f;
  }
  fds_poke_bytes( 0x0440, aby, sizeof aby );
  RAM[ 0 ] = 0x40;
  RAM[ 1 ] = 0x04;
  fds_jsr( c, 0xec22 );
}

/*-------------------------------------------------------------------*/
/*  The disk                                                         */
/*-------------------------------------------------------------------*/

static void fds_ask_side_a()
{
  fds_poke_bytes( AT_DISK_ID, fds_id_side_a, 10 );
}

static void fds_ask_any()
{
  for ( int n = 0; n < 10; ++n )
    fds_poke( AT_DISK_ID + n, 0xff );
}

static const unsigned fds_two_ptrs[ 2 ] = { AT_DISK_ID, AT_LIST };

static void fds_list( const BYTE *p, int n )
{
  fds_poke_bytes( AT_LIST, p, (unsigned)n );
}

static void case_load_some( FdsCall *c )
{
  static const BYTE aby[] = { 0x00, 0x10, 0x20, 0xff };
  fds_ask_any();
  fds_list( aby, sizeof aby );
  fds_jsr( c, 0xe1f8, fds_two_ptrs, 2 );
}

static void case_load_same_id( FdsCall *c )
{
  static const BYTE aby[] = { 0x30, 0xff };
  fds_ask_side_a();
  fds_list( aby, sizeof aby );
  fds_jsr( c, 0xe1f8, fds_two_ptrs, 2 );
}

static void case_load_boot( FdsCall *c )
{
  static const BYTE aby[] = { 0xff, 0x00, 0x60 };
  fds_ask_side_a();
  fds_list( aby, sizeof aby );
  fds_jsr( c, 0xe1f8, fds_two_ptrs, 2 );
}

static void case_load_wrong_disk( FdsCall *c )
{
  unsigned n = fds_rand() % 10;
  fds_ask_side_a();
  fds_poke( AT_DISK_ID + n, (BYTE)( fds_id_side_a[ n ] + 1 + fds_rand() % 200 ) );
  if ( fds_peek( AT_DISK_ID + n ) == 0xff )
    fds_poke( AT_DISK_ID + n, 0x7e );
  /* and some of the others "any" */
  for ( unsigned i = 0; i < 10; ++i )
    if ( i != n && fds_rand() % 3 == 0 )
      fds_poke( AT_DISK_ID + i, 0xff );
  static const BYTE aby[] = { 0x00, 0xff };
  fds_list( aby, sizeof aby );
  fds_jsr( c, 0xe1f8, fds_two_ptrs, 2 );
}

static void case_load_list20( FdsCall *c )
{
  /* 20 IDs and no end: the 21st, the one that would match, is not looked at */
  BYTE aby[ 22 ];
  unsigned nAt = fds_rand() % 21;
  for ( int n = 0; n < 22; ++n )
    aby[ n ] = (BYTE)( 0x81 + n );
  aby[ nAt ] = 0x50;
  aby[ 20 ] = 0x60;
  fds_ask_side_a();
  fds_list( aby, sizeof aby );
  fds_jsr( c, 0xe1f8, fds_two_ptrs, 2 );
}

static void case_load_big_and_wrap( FdsCall *c )
{
  static const BYTE aby[] = { 0x40, 0x60, 0xff };
  fds_ask_side_a();
  fds_list( aby, sizeof aby );
  fds_jsr( c, 0xe1f8, fds_two_ptrs, 2 );
}

static void case_load_none_there( FdsCall *c )
{
  static const BYTE aby[] = { 0x77, 0x70, 0xff };   /* $70: on the disk, but past the number of files */
  fds_ask_side_a();
  fds_list( aby, sizeof aby );
  fds_jsr( c, 0xe1f8, fds_two_ptrs, 2 );
}

static void case_load_random( FdsCall *c )
{
  BYTE aby[ 8 ];
  int n, nIds = (int)( 1 + fds_rand() % 6 );
  for ( n = 0; n < nIds; ++n )
    aby[ n ] = (BYTE)( ( fds_rand() % 9 ) << 4 );
  aby[ n ] = 0xff;
  if ( fds_rand() & 1 )
    fds_ask_any();
  else
    fds_ask_side_a();
  fds_list( aby, nIds + 1 );
  fds_jsr( c, 0xe1f8, fds_two_ptrs, 2 );
}

/* A file header for the writing routines at AT_FILE */
static void fds_file_header( BYTE byId, unsigned wSize, unsigned wFrom, int bFromPpu )
{
  BYTE aby[ 17 ];
  aby[ 0 ] = byId;
  memcpy( aby + 1, "NEWFILE ", 8 );
  aby[ 9 ] = 0x00;
  aby[ 10 ] = 0x6c;                     /* it loads to $6C00 */
  aby[ 11 ] = (BYTE)wSize;
  aby[ 12 ] = (BYTE)( wSize >> 8 );
  aby[ 13 ] = (BYTE)( bFromPpu ? 1 : 0 );
  aby[ 14 ] = (BYTE)wFrom;
  aby[ 15 ] = (BYTE)( wFrom >> 8 );
  aby[ 16 ] = (BYTE)( bFromPpu ? 1 : 0 );
  fds_poke_bytes( AT_FILE, aby, 17 );
}

static const unsigned fds_write_ptrs[ 2 ] = { AT_DISK_ID, AT_FILE };

static void case_append( FdsCall *c )
{
  fds_ask_side_a();
  fds_file_header( 0x80, 1 + fds_rand() % 300, AT_DATA, 0 );
  fds_jsr( c, 0xe237, fds_write_ptrs, 2 );
}

static void case_write_last( FdsCall *c )
{
  fds_ask_side_a();
  fds_file_header( 0x81, 1 + fds_rand() % 300, AT_DATA, 0 );
  c->a = FDS_TEST_FILES_A;              /* in the place of the file that is not counted */
  fds_jsr( c, 0xe239, fds_write_ptrs, 2 );
}

static void case_write_middle( FdsCall *c )
{
  fds_ask_any();
  fds_file_header( 0x82, 1 + fds_rand() % 300, AT_DATA, 0 );
  c->a = (BYTE)( fds_rand() % FDS_TEST_FILES_A );
  fds_jsr( c, 0xe239, fds_write_ptrs, 2 );
}

static void case_write_ff( FdsCall *c )
{
  fds_ask_side_a();
  fds_file_header( 0x83, 1 + fds_rand() % 64, AT_DATA, 0 );
  c->a = 0xff;                          /* WriteFile's own way to append */
  fds_jsr( c, 0xe239, fds_write_ptrs, 2 );
}

static void case_write_from_ppu( FdsCall *c )
{
  fds_ask_side_a();
  fds_file_header( 0x84, 1 + fds_rand() % 200, 0x2000 + fds_rand() % 0x800, 1 );
  c->a = (BYTE)( fds_rand() & 1 ? 0xff : 2 );
  fds_jsr( c, 0xe239, fds_write_ptrs, 2 );
}

static void case_write_wrong_disk( FdsCall *c )
{
  fds_ask_side_a();
  fds_poke( AT_DISK_ID + 6, 1 );        /* the other side */
  fds_file_header( 0x85, 20, AT_DATA, 0 );
  c->a = 0xff;
  fds_jsr( c, 0xe239, fds_write_ptrs, 2 );
}

static void case_write_too_big( FdsCall *c )
{
  fds_ask_side_a();
  fds_file_header( 0x86, 0x2000 + fds_rand() % 0x2000, 0x6000, 0 );
  c->a = 0xff;
  fds_jsr( c, 0xe239, fds_write_ptrs, 2 );
}

static const unsigned fds_one_ptr[ 1 ] = { AT_DISK_ID };

static void case_checkfilecount( FdsCall *c )
{
  fds_ask_side_a();
  c->a = (BYTE)( fds_rand() % 12 );
  fds_jsr( c, 0xe2b7, fds_one_ptr, 1 );
}

static void case_adjustfilecount( FdsCall *c )
{
  fds_ask_side_a();
  c->a = (BYTE)( fds_rand() % 12 );
  fds_jsr( c, 0xe2bb, fds_one_ptr, 1 );
}

static void case_setfilecount1( FdsCall *c )
{
  fds_ask_any();
  c->a = (BYTE)( fds_rand() % 10 );
  fds_jsr( c, 0xe301, fds_one_ptr, 1 );
}

static void case_setfilecount( FdsCall *c )
{
  fds_ask_side_a();
  c->a = (BYTE)( fds_rand() % 10 );
  fds_jsr( c, 0xe305, fds_one_ptr, 1 );
}

static void case_count_wrong_disk( FdsCall *c )
{
  static const unsigned awRoutine[] = { 0xe2b7, 0xe2bb, 0xe301, 0xe305 };
  fds_ask_side_a();
  fds_poke( AT_DISK_ID + 1, 'X' );
  c->a = 2;
  fds_jsr( c, awRoutine[ fds_rand() % 4 ], fds_one_ptr, 1 );
}

static void case_getdiskinfo( FdsCall *c )
{
  static const unsigned w = AT_INFO;
  fds_jsr( c, 0xe32a, &w, 1 );
}

/* The file routines' pieces, called as a game's own loader calls them.
   $04 has the stack pointer an error goes back to: the test's JSR's. */
static void fds_pieces( FdsCall *c )
{
  fds_ask_side_a();
  RAM[ 0 ] = (BYTE)AT_DISK_ID;
  RAM[ 1 ] = (BYTE)( AT_DISK_ID >> 8 );
  RAM[ 2 ] = (BYTE)AT_LIST;
  RAM[ 3 ] = (BYTE)( AT_LIST >> 8 );
  RAM[ 4 ] = (BYTE)( c->s - 2 );
  RAM[ 0x101 ] = 0xc0;
  c->p |= 0x04;
}

static void case_getparams( FdsCall *c )
{
  unsigned aw[ 2 ] = { fds_rand() & 0xffff, fds_rand() & 0xffff };
  if ( fds_rand() & 1 )
    c->a = 0xff;
  fds_jsr2( c, fds_rand() & 1 ? 0xe3e7 : 0xe3ea, aw, c->a == 0xff ? 2 : 1 );
}

static void case_waitready( FdsCall *c )
{
  fds_pieces( c );
  fds_emit_jsr( c, 0xe64d );
  fds_emit_jsr( c, 0xe778 );
  fds_emit_done( c );
}

static void case_startxfer( FdsCall *c )
{
  fds_pieces( c );
  fds_emit_jsr( c, 0xe6e3 );
  fds_emit_jsr( c, 0xe778 );
  fds_emit_done( c );
}

static void case_checkdiskheader( FdsCall *c )
{
  fds_pieces( c );
  for ( int n = 0; n < 10; ++n )
    if ( fds_rand() % 4 == 0 )
      fds_poke( AT_DISK_ID + n, 0xff );
  fds_emit_jsr( c, 0xe445 );
  fds_emit_jsr( c, 0xe484 );
  fds_emit_jsr( c, 0xe778 );
  fds_emit_done( c );
}

static void case_checkdiskheader_wrong( FdsCall *c )
{
  /* ( the error exit has stopped the drive: nothing more can be read ) */
  fds_pieces( c );
  fds_poke( AT_DISK_ID + fds_rand() % 10, 0x55 );
  fds_emit_jsr( c, 0xe445 );
  fds_emit_done( c );
}

static void case_pieces_load( FdsCall *c )
{
  /* The first file, as LoadFiles does it; it is loaded or not */
  BYTE aby[ 2 ] = { (BYTE)( fds_rand() & 1 ? 0x00 : 0x33 ), 0xff };
  fds_pieces( c );
  fds_list( aby, 2 );
  RAM[ 0x0e ] = 0;
  fds_emit_jsr( c, 0xe445 );
  fds_emit_jsr( c, 0xe484 );
  fds_emit_lda( c, 3 );
  fds_emit_jsr( c, 0xe68f );
  fds_emit_jsr( c, 0xe4a0 );
  fds_emit_jsr( c, 0xe4f9 );
  fds_emit_jsr( c, 0xe778 );
  fds_emit_done( c );
}

static void case_pieces_skip( FdsCall *c )
{
  /* Some files skipped, then the next one's header by hand */
  fds_pieces( c );
  fds_emit_jsr( c, 0xe445 );
  fds_emit_jsr( c, 0xe484 );
  fds_emit_lda( c, (BYTE)( fds_rand() % 7 ) );
  fds_emit( c, 0x85 );                  /* STA $06 */
  fds_emit( c, 0x06 );
  fds_emit_jsr( c, 0xe4da );
  fds_emit_lda( c, 3 );
  fds_emit_jsr( c, 0xe68f );
  fds_emit_jsr( c, 0xe7a3 );
  fds_emit_sta( c, 0x0480 );
  fds_emit_jsr( c, 0xe7a3 );
  fds_emit_sta( c, 0x0481 );
  fds_emit_jsr( c, 0xe7a3 );
  fds_emit_sta( c, 0x0482 );
  fds_emit_jsr( c, 0xe778 );
  fds_emit_done( c );
}

static void case_pieces_wrong_block( FdsCall *c )
{
  /* A block of another kind than is there: out through the error exit */
  fds_pieces( c );
  fds_emit_jsr( c, 0xe445 );
  fds_emit_lda( c, (BYTE)( 1 + fds_rand() % 4 ) );
  fds_emit_jsr( c, 0xe68f );
  fds_emit_jsr( c, 0xe778 );
  fds_emit_done( c );
}

static void case_pieces_setcount( FdsCall *c )
{
  fds_pieces( c );
  fds_emit_jsr( c, 0xe445 );
  fds_emit_lda( c, (BYTE)( fds_rand() % 9 ) );
  fds_emit_jsr( c, 0xe492 );
  fds_emit_jsr( c, 0xe778 );
  fds_emit_done( c );
}

static void case_pieces_save( FdsCall *c )
{
  /* A file written behind the first two, as WriteFile does it */
  fds_pieces( c );
  fds_file_header( 0x90, 1 + fds_rand() % 100, AT_DATA, 0 );
  RAM[ 2 ] = (BYTE)AT_FILE;
  RAM[ 3 ] = (BYTE)( AT_FILE >> 8 );
  fds_emit_jsr( c, 0xe445 );
  fds_emit_lda( c, 2 );
  fds_emit( c, 0x85 );                  /* STA $06 */
  fds_emit( c, 0x06 );
  fds_emit_jsr( c, 0xe492 );
  fds_emit_jsr( c, 0xe4da );
  fds_emit_lda( c, 3 );
  fds_emit_jsr( c, 0xe6b0 );
  fds_emit_lda( c, 0 );
  fds_emit_jsr( c, 0xe5b5 );
  fds_emit_jsr( c, 0xe778 );
  fds_emit_done( c );
}

static void case_sizes( FdsCall *c )
{
  fds_emit_jsr( c, fds_rand() & 1 ? 0xe7a7 : 0xe7ad );
  fds_emit_done( c );
  if ( fds_rand() % 3 == 0 )
    RAM[ 0x0c ] = 0;
  if ( fds_rand() % 3 == 0 )
    RAM[ 0x0d ] = 0;
  if ( fds_rand() % 3 == 0 )
    RAM[ 0x0a ] = 0xff;
}

static void case_error_exits( FdsCall *c )
{
  /* $E77C leaves through the error exit if the carry is set, $E77F if
     the zero flag is not, $E781 always; X is the error */
  static const unsigned aw[] = { 0xe77c, 0xe77f, 0xe781 };
  fds_pieces( c );
  c->p = (BYTE)( ( c->p & ~0x03 ) | ( fds_rand() & 0x03 ) );
  fds_emit_jsr( c, aw[ fds_rand() % 3 ] );
  fds_emit_done( c, 1 );
}

/* Damaged disks */
static void disk_cut_in_file()
{
  /* The side says 8 files and ends after the third's header */
  BYTE *p;
  fds_test_disk();
  p = fds_image + 16 + 56 + 2 + ( 17 + 300 ) + ( 17 + 512 ) + 16;
  memset( p, 0, (size_t)( fds_image + 16 + DISK_SIDE_BYTES - p ) );
}

static void disk_wrong_block()
{
  /* The second file's header block says it is a block of data */
  fds_test_disk();
  fds_image[ 16 + 56 + 2 + ( 17 + 300 ) ] = 4;
}

static void disk_no_count()
{
  /* No block with the number of files */
  fds_test_disk();
  fds_image[ 16 + 56 ] = 3;
}

static void disk_file_past_end()
{
  /* A file whose header says more bytes than the side has left */
  BYTE *p = fds_image_begin( 1, 1 );
  static BYTE aby[ 256 ];
  p = fds_put_header( p, "TST", 0, 0, 0x20 );
  p = fds_put_count( p, 2 );
  p = fds_put_file( p, 0, 0x00, "FIRST", 0x6000, FDS_PRG, aby, 256 );
  p = fds_put_file( p, 1, 0x10, "LIAR", 0x7000, FDS_PRG, aby, 256, 0xff00 );
}

static void disk_nearly_full()
{
  /* One side with a file that leaves room for less than 8K */
  static BYTE aby[ 52000 ];
  BYTE *p = fds_image_begin( 1, 1 );
  fds_rand_seed( 21 );
  fds_rand_bytes( aby, sizeof aby );
  p = fds_put_header( p, "TST", 0, 0, 0x20 );
  p = fds_put_count( p, 2 );
  p = fds_put_file( p, 0, 0x00, "FIRST", 0x6000, FDS_PRG, aby, 300 );
  p = fds_put_file( p, 1, 0x10, "HUGE", 0x6000, FDS_PRG, aby, 52000 );
  /* 65500 - 56 - 2 - 317 - 52017 = 13108 bytes are left, and the test writes files of 8K to 16K */
}

static void disk_not_a_disk()
{
  /* The first block's text is another ( a .fds file like that is not
     taken; this is a disk that changed under a running game ) */
  fds_test_disk();
}

static void case_load_damaged( FdsCall *c )
{
  static const BYTE aby[] = { 0x00, 0x10, 0x20, 0x30, 0xff };
  fds_ask_side_a();
  fds_list( aby, sizeof aby );
  fds_jsr( c, 0xe1f8, fds_two_ptrs, 2 );
}

static void case_load_changed_text( FdsCall *c )
{
  NesDisk_Data( 0 )[ 1 + fds_rand() % 14 ] ^= 0x20;
  case_load_damaged( c );
}

static void case_append_damaged( FdsCall *c )
{
  case_append( c );
}

/*-------------------------------------------------------------------*/
/*  Interrupts, the game's own disk code, time                       */
/*-------------------------------------------------------------------*/

#define AT_CODE       0x6300      /* the test's handlers and subroutines */

/* A handler at AT_CODE + 16 * n: LDA #$11 * ( n + 1 ), STA $F0, RTI */
static void fds_put_handlers()
{
  for ( unsigned n = 0; n < 4; ++n )
  {
    const BYTE aby[] = { 0xa9, (BYTE)( 0x11 * ( n + 1 ) ), 0x85, 0xf0, 0x40 };
    fds_poke_bytes( AT_CODE + 16 * n, aby, sizeof aby );
  }
}

static void fds_emit_bytes( FdsCall *c, const BYTE *p, int n )
{
  while ( n-- > 0 )
    fds_emit( c, *p++ );
}

/* The NMI with $0100 bits 7-6 = 01, 10, 11: the game's first, second, third vector. The NMI switched on
   ( $2000 bit 7 and the BIOS' copy at $FF ), the game waits until a handler has said which it is */
static void case_nmi( FdsCall *c, BYTE by0100 )
{
  fds_put_handlers();
  for ( unsigned n = 0; n < 3; ++n )
  {
    fds_poke( 0xdff6 + 2 * n, (BYTE)( AT_CODE + 16 * n ) );
    fds_poke( 0xdff7 + 2 * n, (BYTE)( ( AT_CODE + 16 * n ) >> 8 ) );
  }
  const BYTE aby[] = {
    0xa9, 0x00, 0x85, 0xf0,             /* LDA #0, STA $F0 */
    0xa9, by0100, 0x8d, 0x00, 0x01,     /* LDA #n, STA $0100 */
    0xa5, 0xff, 0x09, 0x80,             /* LDA $FF, ORA #$80 */
    0x85, 0xff, 0x8d, 0x00, 0x20,       /* STA $FF, STA $2000 */
    0xa5, 0xf0, 0xf0, 0xfc,             /* wait: LDA $F0, BEQ wait */
    0xa5, 0xff, 0x29, 0x7f,             /* LDA $FF, AND #$7F */
    0x85, 0xff, 0x8d, 0x00, 0x20,       /* STA $FF, STA $2000 */
  };
  fds_emit_bytes( c, aby, sizeof aby );
  fds_emit_done( c );
}

static void case_nmi_40( FdsCall *c ) { case_nmi( c, 0x40 ); }
static void case_nmi_80( FdsCall *c ) { case_nmi( c, 0x80 ); }
static void case_nmi_c0( FdsCall *c ) { case_nmi( c, 0xc0 ); }

/* The adapter's timer interrupt with $0101 = $C0 ( the game's vector at $DFFE: a handler that counts to
   five and reads $4030 ) or $80 ( the BIOS takes it back itself and returns ); then $4030 into $F1 */
static void case_timer_irq( FdsCall *c, BYTE by0101 )
{
  const BYTE abyHandler[] = {
    0xe6, 0xf0,                         /* INC $F0 */
    0x48, 0xad, 0x30, 0x40, 0x68,       /* PHA, LDA $4030, PLA */
    0x40,                               /* RTI */
  };
  fds_poke_bytes( AT_CODE + 0x40, abyHandler, sizeof abyHandler );
  fds_poke( 0xdffe, (BYTE)( AT_CODE + 0x40 ) );
  fds_poke( 0xdfff, (BYTE)( ( AT_CODE + 0x40 ) >> 8 ) );
  const BYTE aby[] = {
    0xa9, 0x00, 0x85, 0xf0,             /* LDA #0, STA $F0 */
    0xa9, by0101, 0x8d, 0x01, 0x01,     /* LDA #n, STA $0101 */
    0xa9, 0x00, 0x8d, 0x20, 0x40,       /* LDA #$00, STA $4020 */
    0xa9, 0x10, 0x8d, 0x21, 0x40,       /* LDA #$10, STA $4021: every 4097 clocks */
    0xa9, by0101 == 0xc0 ? 0x03 : 0x02, /* LDA #3 ( repeating ) or #2 ( once ) */
    0x8d, 0x22, 0x40,                   /* STA $4022 */
    0x58,                               /* CLI */
    0xa2, 0x00, 0xa0, 0x10,             /* LDX #0, LDY #16 */
    0xa5, 0xf0, 0xc9, 0x05,             /* wait: LDA $F0, CMP #5 */
    0xb0, 0x05,                         /* BCS out */
    0xca, 0xd0, 0xf7,                   /* DEX, BNE wait */
    0x88, 0xd0, 0xf4,                   /* DEY, BNE wait */
    0x78,                               /* out: SEI */
    0xa9, 0x00, 0x8d, 0x22, 0x40,       /* LDA #0, STA $4022 */
    0xad, 0x30, 0x40, 0x85, 0xf1,       /* LDA $4030, STA $F1 */
  };
  fds_emit_bytes( c, aby, sizeof aby );
  fds_emit_done( c );
}

static void case_timer_c0( FdsCall *c ) { case_timer_irq( c, 0xc0 ); }
static void case_timer_80( FdsCall *c ) { case_timer_irq( c, 0x80 ); }

/* A game's own disk code that takes the drive's bytes through the BIOS' interrupt handler, as games with
   their own loaders do: the drive reset and started, the head on the disk, then $0101 = $40 and the
   byte's interrupt on: each JSR to a wait loop comes back with the byte in A and X ( the handler drops
   the interrupt's return and returns from the JSR ). The first block and its CRC into $0200. With
   bSkip, first $0101 = 5: the handler takes five bytes and counts $0101 down ( mode 00 ), then $40. */
static void case_own_transfer( FdsCall *c, int bSkip )
{
  const BYTE abyWait[] = { 0x58, 0x4c, (BYTE)( AT_CODE + 0x51 ), (BYTE)( ( AT_CODE + 0x51 ) >> 8 ) };   /* CLI, JMP to itself */
  fds_poke_bytes( AT_CODE + 0x50, abyWait, sizeof abyWait );
  const BYTE abyStart[] = {
    0x78,                               /* SEI */
    0xa9, 0x2e, 0x8d, 0x25, 0x40,       /* LDA #$2E, STA $4025 */
    0xa9, 0x2d, 0x8d, 0x25, 0x40,       /* LDA #$2D, STA $4025 */
    0xad, 0x32, 0x40, 0x29, 0x02,       /* ready: LDA $4032, AND #2 */
    0xd0, 0xf9,                         /* BNE ready */
  };
  fds_emit_bytes( c, abyStart, sizeof abyStart );
  if ( bSkip )
  {
    const BYTE aby[] = {
      0xa9, 0x05, 0x8d, 0x01, 0x01,     /* LDA #5, STA $0101 */
      0xa9, 0xed, 0x8d, 0x25, 0x40,     /* LDA #$ED, STA $4025 */
      0x58,                             /* CLI */
      0xad, 0x01, 0x01, 0xd0, 0xfb,     /* skip: LDA $0101, BNE skip */
      0x78,                             /* SEI */
    };
    fds_emit_bytes( c, aby, sizeof aby );
  }
  const BYTE abyRead[] = {
    0xa9, 0x40, 0x8d, 0x01, 0x01,       /* LDA #$40, STA $0101 */
    0xa9, 0xed, 0x8d, 0x25, 0x40,       /* LDA #$ED, STA $4025 */
    0xa0, 0x00,                         /* LDY #0 */
    0x20, (BYTE)( AT_CODE + 0x50 ), (BYTE)( ( AT_CODE + 0x50 ) >> 8 ),   /* next: JSR wait */
    0x99, 0x00, 0x02,                   /* STA $0200,Y */
    0xc8, 0xc0, 0x3a,                   /* INY, CPY #58 */
    0xd0, 0xf5,                         /* BNE next */
    0x78,                               /* SEI */
    0xa9, 0x2e, 0x8d, 0x25, 0x40,       /* LDA #$2E, STA $4025 */
  };
  fds_emit_bytes( c, abyRead, sizeof abyRead );
  fds_emit_done( c );
}

static void case_own_transfer_40( FdsCall *c ) { case_own_transfer( c, 0 ); }
static void case_own_transfer_skip( FdsCall *c ) { case_own_transfer( c, 1 ); }

/* The time a routine takes, between two marks ( writes to $4018: tests/fds/machine.h ): STA mark, the
   routine's JSR, STA mark. The emulator's delay routines are 6502 code with a real one's clock counts.
   ( Not VINTWait: the emulator's comes back 16 clocks later in the vertical blank than a real one's, the
   cost of its way into C; its other routines take only that way's time, about 60 clocks, where a real
   one's take their own. ) */
static void case_clocks( FdsCall *c, unsigned wRoutine )
{
  fds_emit_sta( c, FDS_MARK );
  fds_emit_jsr( c, wRoutine );
  fds_emit_sta( c, FDS_MARK );
  fds_emit_done( c );
}

static void case_clocks_delay131( FdsCall *c ) { case_clocks( c, 0xe149 ); }
static void case_clocks_delayms( FdsCall *c )
{
  static const BYTE abyY[] = { 1, 2, 7, 0 };
  c->y = abyY[ fds_rand() % 4 ];
  case_clocks( c, 0xe153 );
}

/* The marks themselves on a loop of known length: LDX #100, DEX / BNE ( 2 + 100 * 2 + 99 * 3 + 2 clocks ),
   then the second STA ( 4 ): 505 clocks. Over frames: that loop 300 times, as 256 and 44 ( each 506 with
   DEY / BNE, less 1 at the end; 7 clocks before, 13 between, 6 after, then the STA ): 151828 clocks, about
   five frames. */
#define FDS_CLOCKS_LOOP       505
#define FDS_CLOCKS_LOOPS      151828
static void case_clocks_loop( FdsCall *c )
{
  const BYTE aby[] = { 0x8d, 0x18, 0x40, 0xa2, 0x64, 0xca, 0xd0, 0xfd, 0x8d, 0x18, 0x40 };
  fds_emit_bytes( c, aby, sizeof aby );
  fds_emit_done( c );
}
static void case_clocks_loops( FdsCall *c )
{
  const BYTE abyAll[] = {
    0x8d, 0x18, 0x40,                   /* STA mark */
    0xa9, 0x2c, 0x85, 0xf2,             /* LDA #44, STA $F2 */
    0xa0, 0x00,                         /* LDY #0 */
    0xa2, 0x64, 0xca, 0xd0, 0xfd,       /* outer: LDX #100, DEX / BNE */
    0x88, 0xd0, 0xf8,                   /* DEY, BNE outer */
    0xa4, 0xf2, 0xf0, 0x07,             /* LDY $F2, BEQ end */
    0xa9, 0x00, 0x85, 0xf2,             /* LDA #0, STA $F2 */
    0x4c, 0x00, 0x00,                   /* JMP outer ( filled in below ) */
    0x8d, 0x18, 0x40,                   /* end: STA mark */
  };
  BYTE abyCode[ sizeof abyAll ];
  memcpy( abyCode, abyAll, sizeof abyAll );
  abyCode[ 26 ] = (BYTE)( FDS_CALL_AT + 9 );
  abyCode[ 27 ] = (BYTE)( ( FDS_CALL_AT + 9 ) >> 8 );
  fds_emit_bytes( c, abyCode, sizeof abyCode );
  fds_emit_done( c );
}

/*-------------------------------------------------------------------*/
/*  Power on and reset                                               */
/*-------------------------------------------------------------------*/

/* Where the boot disk's program has its three ends: one for each way in */
#define BOOT_RESET_AT   0x6000
#define BOOT_NMI_AT     0x6003
#define BOOT_IRQ_AT     0x6006

/* What a real BIOS wants to find in the first file before it starts a
   game ( 224 bytes of its own; a test that has a real BIOS puts them
   here ). The emulator's BIOS does not look. */
static BYTE fds_boot_text[ 224 ];

/* A disk that starts: its program is three jumps to themselves. bNmi: a
   file loaded to $2000 switches the NMI on, as the games do that take the
   machine over before the BIOS has looked at the first file; the file
   after it is not loaded any more. */
static void disk_boot( int bNmi )
{
  static const BYTE abyProgram[] = { 0x4c, 0x00, 0x60, 0x4c, 0x03, 0x60, 0x4c, 0x06, 0x60 };
  static const BYTE abyVectors[] = { 0x03, 0x60, 0x03, 0x60, 0x03, 0x60, 0x00, 0x60, 0x06, 0x60 };
  static const BYTE abyNmiOn[] = { 0x90 };
  static BYTE abyLate[ 16 ];
  BYTE *p = fds_image_begin( 1, 1 );

  memset( abyLate, 0x5a, sizeof abyLate );
  p = fds_put_header( p, "BOT", 0, 0, 0x0f );
  p = fds_put_count( p, bNmi ? 6 : 4 );
  p = fds_put_file( p, 0, 0x00, "KYODAKU-", 0x2800, FDS_NT, fds_boot_text, sizeof fds_boot_text );
  p = fds_put_file( p, 1, 0x01, "PROGRAM", BOOT_RESET_AT, FDS_PRG, abyProgram, sizeof abyProgram );
  p = fds_put_file( p, 2, 0x02, "VECTORS", 0xdff6, FDS_PRG, abyVectors, sizeof abyVectors );
  p = fds_put_file( p, 3, 0x20, "NOTBOOT", 0x6200, FDS_PRG, abyLate, sizeof abyLate );
  if ( bNmi )
  {
    p = fds_put_file( p, 4, 0x03, "NMION", 0x2000, FDS_PRG, abyNmiOn, sizeof abyNmiOn );
    p = fds_put_file( p, 5, 0x04, "LATE", 0x6100, FDS_PRG, abyLate, sizeof abyLate );
  }
}

/* The machine switched on ( nKind 0 ), switched on with a disk that takes
   over by NMI ( 1 ), or reset with a game running ( 2: $0102/$0103 say so,
   and nothing is loaded ), until the game has it. Memory is random before. */
static void fds_boot_run( int nKind, unsigned nSeed, FdsOutcome *pOut, int nMaxFrames = 3000 )
{
  int nFrames = -1;

  disk_boot( nKind == 1 );
  if ( fds_machine() != 0 )
  {
    memset( pOut, 0, sizeof *pOut );
    pOut->nFrames = -2;
    return;
  }
  fds_rand_seed( nSeed );
  pad_fixed = 0;
  fds_rand_bytes( RAM, 0x800 );
  fds_rand_bytes( SRAM, 0x2000 );
  fds_rand_bytes( DRAM, 0x6000 );
  if ( nKind == 2 )
  {
    static const BYTE abyProgram[] = { 0x4c, 0x00, 0x60, 0x4c, 0x03, 0x60, 0x4c, 0x06, 0x60 };
    static const BYTE abyVectors[] = { 0x03, 0x60, 0x03, 0x60, 0x03, 0x60, 0x00, 0x60, 0x06, 0x60 };
    fds_poke_bytes( BOOT_RESET_AT, abyProgram, sizeof abyProgram );
    fds_poke_bytes( 0xdff6, abyVectors, sizeof abyVectors );
    RAM[ 0x102 ] = 0x35;
    RAM[ 0x103 ] = (BYTE)( nSeed & 1 ? 0x53 : 0xac );
  }
  else
  if ( RAM[ 0x102 ] == 0x35 )
    RAM[ 0x102 ] = 0x36;
  fds_log_count = 0;
  fds_log_reading = 1;
  fds_marks = 0;
  fds_mark_clocks = 0;
  for ( int n = 1; n <= nMaxFrames; ++n )
  {
    fds_frames( 1 );
    if ( PC == BOOT_RESET_AT || PC == BOOT_NMI_AT || PC == BOOT_IRQ_AT )
    {
      nFrames = n;
      break;
    }
  }
  fds_outcome( pOut, nFrames );
}

/*
 *  What of a power on or a reset is held against a real BIOS ( pOut is cut
 *  down to it in place; the rest is zero ). After a reset with a game
 *  running ( nKind 2 ): everything but the disk. After power on: the registers, the zero
 *  page ( but $18-$1F, the rows of the BIOS' last letter, which is another
 *  shape in the emulator's ), $0100-$0103, $0300-$0302, the 32K of the
 *  game's memory, the colours, the PPU's registers and the first plane of
 *  the 41 letters' tiles ( all set in both ). What a real BIOS' own screens
 *  leave in the rest of the memory, in the name tables, the pattern tables
 *  and the sprites is not in the emulator's, and the writes on the way are
 *  others. A disk that takes over by NMI: the registers, $00-$0F, $F9-$FF,
 *  $0100-$0103, the game's memory.
 */
static void fds_boot_mask( int nKind, FdsOutcome *pOut )
{
  static FdsOutcome kept;

  if ( nKind == 2 )
  {
    /* ( but the disk, which a reset does not read: its first file has the text a real BIOS wants, which
       only a test with a real BIOS has ) */
    memset( pOut->abyDisk, 0, sizeof pOut->abyDisk );
    return;
  }
  memset( &kept, 0, sizeof kept );
  kept.nFrames = pOut->nFrames;
  kept.wPc = pOut->wPc;
  kept.a = pOut->a;
  kept.x = pOut->x;
  kept.y = pOut->y;
  kept.p = pOut->p;
  kept.s = pOut->s;
  kept.byPpuR0 = pOut->byPpuR0;
  kept.byPpuR1 = pOut->byPpuR1;
  memcpy( kept.abyRam + 0x100, pOut->abyRam + 0x100, 4 );
  memcpy( kept.abySram, pOut->abySram, sizeof kept.abySram );
  memcpy( kept.abyDram, pOut->abyDram, sizeof kept.abyDram );
  if ( nKind == 0 )
  {
    kept.wPpuAddr = pOut->wPpuAddr;
    kept.wPpuTemp = pOut->wPpuTemp;
    kept.byPpuLatch = pOut->byPpuLatch;
    memcpy( kept.abyRam, pOut->abyRam, 0x18 );
    memcpy( kept.abyRam + 0x20, pOut->abyRam + 0x20, 0xe0 );
    memcpy( kept.abyRam + 0x300, pOut->abyRam + 0x300, 3 );
    /* ( not the zero page a real BIOS' moving picture and its look at the disk leave, nor its colours:
       the emulator leaves them as power on has them, src/mapper/InfoNES_Mapper_020_Bios.cpp, Bios_Boot() ) */
    static const BYTE abyLeft[][ 2 ] = {
      { 0x00, 14 }, { 0x10, 8 }, { 0x21, 4 }, { 0x40, 8 }, { 0x60, 9 }, { 0x80, 1 }, { 0xa1, 1 },
      { 0xb1, 1 }, { 0xc0, 2 }, { 0xc8, 3 }, { 0xce, 1 }, { 0xd0, 4 }, { 0xd9, 3 }, { 0xde, 1 },
    };
    for ( unsigned n = 0; n < sizeof abyLeft / sizeof abyLeft[ 0 ]; ++n )
      memset( kept.abyRam + abyLeft[ n ][ 0 ], 0, abyLeft[ n ][ 1 ] );
    for ( int n = 0; n < 41 * 16; ++n )
      if ( !( n & 8 ) )
        kept.abyPpu[ 0x1000 + n ] = pOut->abyPpu[ 0x1000 + n ];
  }
  else
  {
    memcpy( kept.abyRam, pOut->abyRam, 0x10 );
    memcpy( kept.abyRam + 0xf9, pOut->abyRam + 0xf9, 7 );
  }
  memcpy( pOut, &kept, sizeof kept );
}

static const char *const fds_boot_kinds[ 3 ] =
{
  "power on: to the game by its reset vector",
  "power on: a disk that takes over by NMI",
  "reset with a game running",
};

static const FdsCase fds_cases[] =
{
  { "DisPFObj", case_e161 },
  { "EnPFObj", case_e16b },
  { "DisObj", case_e171 },
  { "EnObj", case_e178 },
  { "DisPF", case_e17e },
  { "EnPF", case_e185 },
  { "VINTWait", case_vintwait },
  { "Delay131", case_delay131 },
  { "Delayms", case_delayms },
  { "VRAMStructWrite", case_vramstruct },
  { "FetchDirectPtr", case_fetchptr },
  { "WriteVRAMBuffer", case_writevrambuf },
  { "ReadVRAMBuffer", case_readvrambuf },
  { "PrepareVRAMString", case_preparestring },
  { "PrepareVRAMStrings", case_preparestrings },
  { "GetVRAMBufferByte", case_getvrambyte },
  { "Pixel2NamConv", case_pixel2nam },
  { "Nam2PixelConv", case_nam2pixel },
  { "Random", case_random },
  { "SpriteDMA", case_spritedma },
  { "CounterLogic", case_counterlogic },
  { "ReadPads", case_readpads },
  { "OrPads", case_orpads },
  { "ReadDownPads", case_readdownpads },
  { "ReadOrDownPads", case_readordownpads },
  { "ReadDownVerifyPads", case_readdownverify },
  { "ReadOrDownVerifyPads", case_readordownverify },
  { "ReadDownExpPads", case_readdownexp },
  { "ReadKeyboard", case_readkeyboard },
  { "VRAMFill", case_vramfill },
  { "MemFill", case_memfill },
  { "SetScroll", case_setscroll },
  { "JumpEngine", case_jumpengine },
  { "LoadTileset", case_loadtileset },
  { "UploadObject ( $EC22 )", case_uploadobject },
  { "LoadFiles: three files by their IDs, any disk", case_load_some },
  { "LoadFiles: two files with one ID, one of them to below $0200", case_load_same_id },
  { "LoadFiles: the power on files ( list starts with $FF )", case_load_boot },
  { "LoadFiles: another disk than is asked for", case_load_wrong_disk },
  { "LoadFiles: a list of 20 IDs without an end", case_load_list20 },
  { "LoadFiles: a file past the top of memory, a big one", case_load_big_and_wrap },
  { "LoadFiles: IDs that are not there", case_load_none_there },
  { "LoadFiles: a random list", case_load_random },
  { "LoadFiles: side B", case_load_random, NULL, 1 },
  { "LoadFiles: no disk in the drive", case_load_some, NULL, -1 },
  { "LoadFiles: a side that ends inside a file", case_load_damaged, disk_cut_in_file },
  { "LoadFiles: a file header that is a data block", case_load_damaged, disk_wrong_block },
  { "LoadFiles: no block with the number of files", case_load_damaged, disk_no_count },
  { "LoadFiles: a file longer than the rest of the side", case_load_damaged, disk_file_past_end },
  { "LoadFiles: the disk's first block is not a disk's", case_load_changed_text, disk_not_a_disk },
  { "AppendFile", case_append },
  { "WriteFile: in the place of the file past the last", case_write_last },
  { "WriteFile: in the place of one in the middle", case_write_middle },
  { "WriteFile: A = $FF appends", case_write_ff },
  { "WriteFile: from the picture memory", case_write_from_ppu },
  { "WriteFile: another disk than is asked for", case_write_wrong_disk },
  { "WriteFile: a side with little room left", case_write_too_big, disk_nearly_full },
  { "WriteFile: no disk in the drive", case_append, NULL, -1 },
  { "AppendFile: side B", case_append, NULL, 1 },
  { "AppendFile: a side that ends inside a file", case_append_damaged, disk_cut_in_file },
  { "CheckFileCount", case_checkfilecount },
  { "AdjustFileCount", case_adjustfilecount },
  { "SetFileCount1", case_setfilecount1 },
  { "SetFileCount", case_setfilecount },
  { "the file count routines: another disk", case_count_wrong_disk },
  { "the file count routines: no disk", case_count_wrong_disk, NULL, -1 },
  { "GetDiskInfo", case_getdiskinfo },
  { "GetDiskInfo: side B", case_getdiskinfo, NULL, 1 },
  { "GetDiskInfo: no disk", case_getdiskinfo, NULL, -1 },
  { "GetDiskInfo: a side that ends inside a file", case_getdiskinfo, disk_cut_in_file },
  { "GetParams ( $E3E7, $E3EA )", case_getparams },
  { "GetParams: no disk", case_getparams, NULL, -1 },
  { "WaitReady ( $E64D ), XferDone ( $E778 )", case_waitready },
  { "WaitReady: no disk", case_waitready, NULL, -1 },
  { "StartXfer ( $E6E3 )", case_startxfer },
  { "CheckDiskHeader ( $E445 ), GetNumFiles ( $E484 )", case_checkdiskheader },
  { "CheckDiskHeader: another disk, the error exit", case_checkdiskheader_wrong },
  { "CheckBlockType ( $E68F ), FileMatchTest ( $E4A0 ), LoadData ( $E4F9 )", case_pieces_load },
  { "SkipFiles ( $E4DA ), XferByte ( $E7A3 )", case_pieces_skip },
  { "CheckBlockType: another kind of block, the error exit", case_pieces_wrong_block },
  { "SetNumFiles ( $E492 )", case_pieces_setcount },
  { "WriteBlockType ( $E6B0 ), SaveData ( $E5B5 )", case_pieces_save },
  { "the size counters ( $E7A7, $E7AD )", case_sizes },
  { "the error exits ( $E77C, $E77F, $E781 )", case_error_exits },
  { "NMI: $0100 = $40, the game's first vector", case_nmi_40 },
  { "NMI: $0100 = $80, the game's second vector", case_nmi_80 },
  { "NMI: $0100 = $C0, the game's third vector", case_nmi_c0 },
  { "IRQ: the timer, $0101 = $C0 ( the game's vector )", case_timer_c0 },
  { "IRQ: the timer, $0101 = $80 ( the BIOS takes it back )", case_timer_80 },
  { "IRQ: a game's own transfer, $0101 = $40", case_own_transfer_40 },
  { "IRQ: a game's own transfer, five bytes skipped ( $0101 = 5 ), then $40", case_own_transfer_skip },
  { "clocks: Delay131", case_clocks_delay131 },
  { "clocks: Delayms", case_clocks_delayms },
  { "clocks: the marks on a loop of 505", case_clocks_loop },
  { "clocks: the marks on loops over five frames", case_clocks_loops },
};

#define FDS_CASES   ( (int)( sizeof fds_cases / sizeof fds_cases[ 0 ] ) )

/* One case from one seed, on the BIOS fds_bios says; what came of it */
static void fds_case_run( const FdsCase *pCase, unsigned nSeed, FdsOutcome *pOut )
{
  FdsCall call;
  int nFrames;

  if ( pCase->pDisk )
    pCase->pDisk();
  else
    fds_test_disk();
  if ( fds_machine() != 0 )
  {
    memset( pOut, 0, sizeof *pOut );
    pOut->nFrames = -2;
    return;
  }
  if ( pCase->nSide != 0 )
  {
    NesDisk_Insert( pCase->nSide );
    PC = FDS_IDLE_AT;
    fds_poke( FDS_IDLE_AT, 0x4c );
    fds_poke( FDS_IDLE_AT + 1, (BYTE)FDS_IDLE_AT );
    fds_poke( FDS_IDLE_AT + 2, (BYTE)( FDS_IDLE_AT >> 8 ) );
    fds_frames( 100 );
  }
  fds_rand_seed( nSeed );
  pad_fixed = (long)( fds_rand() & 0xffff );
  fds_state( nSeed ^ 0x5a5a5a5a );

  memset( &call, 0, sizeof call );
  call.a = (BYTE)fds_rand();
  call.x = (BYTE)fds_rand();
  call.y = (BYTE)fds_rand();
  call.p = (BYTE)( fds_rand() & 0xc7 );         /* N V . . . I Z C */
  call.s = (BYTE)( 0x60 + fds_rand() % 0xa0 );
  pCase->pSetup( &call );
  nFrames = fds_call( &call, pCase->nMaxFrames ? pCase->nMaxFrames : 900 );
  fds_outcome( pOut, nFrames );
}

#endif /* !FDS_CASES_H_INCLUDED */
