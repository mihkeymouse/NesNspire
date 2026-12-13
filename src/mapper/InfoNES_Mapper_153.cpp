/*===================================================================*/
/*                                                                   */
/*        Mapper 153 (Bandai LZ93D50 with battery RAM)               */
/*                                                                   */
/*===================================================================*/

/* Mapper 16's chip on the board of Famicom Jump II: 8K of battery RAM at
   $6000 in place of the EEPROM, 8K of pattern RAM that is not switched,
   and 512K of program. The chip's pattern bank outputs have nothing else
   to do: bit 0 of the pattern bank registers picks the 256K of program
   that all of $8000-$FFFF comes from ( the game writes the same value to
   all of them ). Mirroring and the interrupt counter are Map16's. */

/* ( Map16's functions are called where they are: at -O3 the compiler would
     copy them into this file's ) */
void Map16_Init() __attribute__((noinline));
void Map16_Write( WORD wAddr, BYTE byData ) __attribute__((noinline));

BYTE Map153_Outer;      /* 0 or 1: which 256K */
BYTE Map153_Prg;        /* 16K bank at $8000 inside it */

/*-------------------------------------------------------------------*/
/*  Set the program banks                                            */
/*-------------------------------------------------------------------*/
__attribute__((noinline)) void Map153_Sync()
{
  const DWORD dwBase = (DWORD)Map153_Outer << 5;

  ROMBANK0 = ROMPAGE( dwBase | ( Map153_Prg << 1 ) );
  ROMBANK1 = ROMPAGE( dwBase | ( Map153_Prg << 1 ) | 1 );
  ROMBANK2 = ROMPAGE( dwBase | 0x1e );
  ROMBANK3 = ROMPAGE( dwBase | 0x1f );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 153                                            */
/*-------------------------------------------------------------------*/
void Map153_Init()
{
  DWORD dwIdx;

  /* Mapper 16's hooks, but nothing listens at $6000-$7FFF */
  Map16_Init();
  MapperInit = Map153_Init;
  MapperWrite = Map153_Write;
  MapperSram = Map0_Sram;

  Map153_Outer = 0;
  Map153_Prg = 0;
  Map153_Sync();

  /* The game stops at a black screen when it is started with nothing but
     zeroes in its RAM ( NESdev wiki; started again it runs ). RAM that
     was never written to is not all zeroes in a cartridge either. */
  for ( dwIdx = 0; dwIdx < SRAM_SIZE && SRAM[ dwIdx ] == 0; ++dwIdx )
    ;
  if ( dwIdx == SRAM_SIZE )
    InfoNES_MemorySet( SRAM, 0xff, SRAM_SIZE );
}

/*-------------------------------------------------------------------*/
/*  Mapper 153 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map153_Write( WORD wAddr, BYTE byData )
{
  const BYTE byReg = wAddr & 0x0f;

  if ( byReg < 8 )
  {
    /* The pattern bank registers. PPU A12 and A13 are not connected to
       the chip, so it only ever puts out the first four. */
    if ( byReg < 4 )
    {
      Map153_Outer = byData & 0x01;
      Map153_Sync();
    }
  }
  else if ( byReg == 8 )
  {
    Map153_Prg = byData & 0x0f;
    Map153_Sync();
  }
  else
  {
    /* $x009 mirroring, $x00A-$x00C interrupt counter; $x00D is the RAM's
       enable here ( the RAM is always there in this emulator ) */
    Map16_Write( wAddr, byData );
  }
}
