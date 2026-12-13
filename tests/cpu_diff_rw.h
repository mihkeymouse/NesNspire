// tests/cpu_diff_rw.h: the memory of the machine tests/cpu_diff.cpp runs the two CPU cores on, in the
// place of src/K6502_rw.h (src/K6502.cpp is compiled with -include of this file, which takes the other's
// include guard). RAM, the cartridge RAM and the ROM banks are as in K6502_rw.h; the registers
// ($2000-$5FFF) and whatever a mapper would see go to the test, which writes down every call with the
// clock it came at and answers with numbers of its own (and switches banks, asks for interrupts).
#ifndef K6502_RW_H_INCLUDED
#define K6502_RW_H_INCLUDED

#include "K6502.h"

extern BYTE RAM[];
extern BYTE SRAM[];
extern BYTE *SRAMBANK;
extern BYTE *ROMBANK[ 4 ];
extern BYTE SRAM_PLAIN;

extern "C" unsigned cpudiff_io_read( unsigned wAddr );
extern "C" void cpudiff_io_write( unsigned wAddr, unsigned byData );

static inline BYTE K6502_Read( WORD wAddr )
{
  switch ( wAddr & 0xe000 )
  {
    case 0x0000:
      return RAM[ wAddr & 0x7ff ];
    case 0x2000:
    case 0x4000:
      return cpudiff_io_read( wAddr );
    case 0x6000:
      return SRAMBANK[ wAddr & 0x1fff ];
    default:
      return ROMBANK[ ( wAddr >> 13 ) & 3 ][ wAddr & 0x1fff ];
  }
}

static inline void K6502_Write( WORD wAddr, BYTE byData )
{
  switch ( wAddr & 0xe000 )
  {
    case 0x0000:
      RAM[ wAddr & 0x7ff ] = byData;
      break;
    case 0x6000:
      if ( SRAM_PLAIN || SRAMBANK == SRAM )
        SRAM[ wAddr & 0x1fff ] = byData;
      if ( !SRAM_PLAIN )   // (a mapper with nothing here: K6502_rw.h's call is to Map0_Sram, which does nothing)
        cpudiff_io_write( wAddr, byData );
      break;
    default:
      cpudiff_io_write( wAddr, byData );
      break;
  }
}

static inline WORD K6502_ReadW( WORD wAddr ) { return K6502_Read( wAddr ) | (WORD)K6502_Read( wAddr + 1 ) << 8; }

#endif
