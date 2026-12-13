/*===================================================================*/
/*                                                                   */
/*                Mapper 238 (Contra Fighter)                        */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* An MMC3 ( mapper 4, all of it ) and a copy protection: a write to
   $4020-$7FFF keeps a number made from the two low bits written, and a
   read of that range gives it back. The NESdev wiki has no description
   of this board: this is what FCEUX and Mesen do.
   The core reads $6000-$7FFF from memory, so that memory ( the board
   has no RAM ) is filled with the number. */

BYTE Map238_Reg;

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 238                                            */
/*-------------------------------------------------------------------*/
void Map238_Init()
{
  Map4_Init();
  MapperInit = Map238_Init;
  MapperSram = Map238_Apu;
  MapperApu = Map238_Apu;
  MapperReadApu = Map238_ReadApu;

  Map238_Apu( 0x4020, 0 );
}

/*-------------------------------------------------------------------*/
/*  Mapper 238 Write to APU and to SRAM Function                     */
/*-------------------------------------------------------------------*/
void Map238_Apu( WORD wAddr, BYTE byData )
{
  static const BYTE abyAnswer[ 4 ] = { 0x00, 0x02, 0x02, 0x03 };

  /* ( $4016 comes here too ) */
  if ( wAddr < 0x4020 )
    return;

  Map238_Reg = abyAnswer[ byData & 0x03 ];
  InfoNES_MemorySet( SRAM, Map238_Reg, SRAM_SIZE );
}

/*-------------------------------------------------------------------*/
/*  Mapper 238 Read from APU Function                                */
/*-------------------------------------------------------------------*/
BYTE Map238_ReadApu( WORD wAddr )
{
  return ( wAddr >= 0x4020 ) ? Map238_Reg : (BYTE)( wAddr >> 8 );
}

#pragma GCC pop_options
