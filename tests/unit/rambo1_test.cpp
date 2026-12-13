// unit-sources: src/InfoNES.cpp src/InfoNES_Mapper.cpp src/InfoNES_pAPU.cpp src/K6502.cpp src/NES_Video.cpp src/NES_State.cpp
// unit-flags: -Isrc -Itests
/* Mappers 64 and 158, Tengen's RAMBO-1: the banks, mapper 64's mirroring register (0 vertical, 1 horizontal,
   as the MMC3's), mapper 158's name tables from the pattern banks, and the interrupt counter that both have
   (reloaded as the latch ORed with 1 after a $C001 write, an interrupt when it comes to 0). */
#include "unit.h"
#define main host_main
#include "host_main.cpp"   /* the PC harness: the core's callbacks */
#undef main
#include "InfoNES_Mapper.h"
#include "K6502.h"

static BYTE image[ 16 + 8 * 0x4000 + 16 * 0x2000 ];

static void load( int nMapper, int bVertical )
{
  static const char *path = "build/unit/rambo1.nes";
  memset( image, 0, sizeof image );
  memcpy( image, "NES\x1a", 4 );
  image[ 4 ] = 8;
  image[ 5 ] = 16;
  image[ 6 ] = (BYTE)( ( nMapper & 0x0f ) << 4 | ( bVertical ? 1 : 0 ) );
  image[ 7 ] = (BYTE)( nMapper & 0xf0 );
  FILE *f = fopen( path, "wb" );
  fwrite( image, 1, sizeof image, f );
  fclose( f );
  CHECK_EQ( InfoNES_Load( path ), 0 );
}

static bool vertical() { return PPUBANK[ NAME_TABLE0 ] == PPUBANK[ NAME_TABLE2 ] && PPUBANK[ NAME_TABLE0 ] != PPUBANK[ NAME_TABLE1 ]; }
static bool horizontal() { return PPUBANK[ NAME_TABLE0 ] == PPUBANK[ NAME_TABLE1 ] && PPUBANK[ NAME_TABLE0 ] != PPUBANK[ NAME_TABLE2 ]; }

/* Scanlines with the picture on until the interrupt comes; how many (0: none within 300) */
static int lines_to_irq()
{
  PPU_R1 = R1_SHOW_SCR | R1_SHOW_SP;
  IRQ_State = 1;
  for ( int n = 1; n <= 300; ++n )
  {
    PPU_Scanline = n % 240;
    MapperHSync();
    if ( IRQ_State == 0 )
      return n;
  }
  return 0;
}

int main()
{
  /* Mapper 64: the header's mirroring at the start, then $A000's */
  load( 64, 1 );
  CHECK( vertical() );
  load( 64, 0 );
  CHECK( horizontal() );
  MapperWrite( 0xa000, 0 );
  CHECK( vertical() );
  MapperWrite( 0xa000, 1 );
  CHECK( horizontal() );
  MapperWrite( 0xa000, 0 );
  CHECK( vertical() );

  /* the banks: R6 at $8000, then at $C000 with bit 6; R7 at $A000; the last bank at $E000 */
  MapperWrite( 0x8000, 6 );
  MapperWrite( 0x8001, 3 );
  MapperWrite( 0x8000, 7 );
  MapperWrite( 0x8001, 9 );
  CHECK( ROMBANK0 == ROMPAGE( 3 ) );
  CHECK( ROMBANK1 == ROMPAGE( 9 ) );
  CHECK( ROMBANK3 == ROMLASTPAGE( 0 ) );
  MapperWrite( 0x8000, 0x46 );
  CHECK( ROMBANK2 == ROMPAGE( 3 ) );
  /* a pattern bank with bit 7 set does not move mapper 64's name tables */
  MapperWrite( 0x8000, 0x20 );
  MapperWrite( 0x8001, 0x85 );
  CHECK( vertical() );
  CHECK( PPUBANK[ 0 ] == VROMPAGE( 0x85 % VROM_1K_Banks ) );

  /* the interrupt: latch 5 ( ORed with 1: 5 ), on; it comes on the 6th counted line ( reload, then 5 down to
     0 ); $E000 takes it back and turns it off */
  MapperWrite( 0xc000, 5 );
  MapperWrite( 0xc001, 0 );
  MapperWrite( 0xe001, 0 );
  CHECK_EQ( lines_to_irq(), 6 );
  MapperWrite( 0xe000, 0 );
  CHECK_EQ( lines_to_irq(), 0 );
  /* an even latch is ORed with 1 at the reload: 4 counts as 5 */
  MapperWrite( 0xc000, 4 );
  MapperWrite( 0xc001, 0 );
  MapperWrite( 0xe001, 0 );
  CHECK_EQ( lines_to_irq(), 6 );
  /* no counting while the picture is off */
  MapperWrite( 0xe000, 0 );
  MapperWrite( 0xc001, 0 );
  MapperWrite( 0xe001, 0 );
  PPU_R1 = 0;
  for ( int n = 0; n < 50; ++n )
  {
    PPU_Scanline = n;
    MapperHSync();
  }
  CHECK_EQ( lines_to_irq(), 6 );

  /* Mapper 158: no mirroring register; the name tables follow bit 7 of the 1K pattern banks */
  load( 158, 1 );
  MapperWrite( 0x8000, 0x20 );
  MapperWrite( 0x8001, 0x80 );   /* R0: $0000, name table 1 */
  MapperWrite( 0x8000, 0x28 );
  MapperWrite( 0x8001, 0x00 );   /* R8: $0400, name table 0 */
  MapperWrite( 0x8000, 0x21 );
  MapperWrite( 0x8001, 0x80 );   /* R1: $0800, name table 1 */
  MapperWrite( 0x8000, 0x29 );
  MapperWrite( 0x8001, 0x00 );   /* R9: $0C00, name table 0 */
  CHECK( PPUBANK[ NAME_TABLE0 ] == PPUBANK[ NAME_TABLE2 ] && PPUBANK[ NAME_TABLE1 ] == PPUBANK[ NAME_TABLE3 ] );
  CHECK( PPUBANK[ NAME_TABLE0 ] != PPUBANK[ NAME_TABLE1 ] );
  BYTE *pbyBefore = PPUBANK[ NAME_TABLE0 ];
  MapperWrite( 0xa000, 1 );       /* (nothing on this board) */
  CHECK( PPUBANK[ NAME_TABLE0 ] == pbyBefore );

  InfoNES_ReleaseRom();
  return unit_done();
}
