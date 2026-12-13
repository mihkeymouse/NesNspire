/*===================================================================*/
/*                                                                   */
/*         Mapper 221 (NTDEC N625092: 400-in-1, 700-in-1)            */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* Two registers written by address. $8000-$BFFF: bit 0 horizontal
   mirroring, bits 5-7 and 9 a 128K block of the program, bits 1 and 8
   how the block is used: 16K at $8000 and again at $C000, a 32K bank,
   or 16K at $8000 with the block's last 16K at $C000. $C000-$FFFF:
   bits 0-2 the 16K bank in the block, bit 3 write-protects the 8K of
   pattern RAM.
   ( The block's bits are where FCEUX, Mesen and puNES have them; the
   NESdev wiki's drawing has them at bits 2-4. ) */

WORD Map221_Mode;
BYTE Map221_Bank;

/*-------------------------------------------------------------------*/
/*  Set the banks                                                    */
/*-------------------------------------------------------------------*/
void Map221_Sync()
{
  const DWORD dwOuter = ( ( Map221_Mode >> 2 ) & 0x38 ) | ( ( Map221_Mode >> 3 ) & 0x40 );
  DWORD dwLow = dwOuter | Map221_Bank;
  DWORD dwHigh = dwLow;

  if ( Map221_Mode & 0x0002 )
  {
    if ( Map221_Mode & 0x0100 )
    {
      dwHigh = dwOuter | 0x07;
    }
    else
    {
      dwLow &= ~1u;
      dwHigh = dwLow | 0x01;
    }
  }
  Map203_Prg16( dwLow, dwHigh );
  InfoNES_Mirroring( ( Map221_Mode & 0x0001 ) ? 0 : 1 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 221                                            */
/*-------------------------------------------------------------------*/
void Map221_Init()
{
  Map0_Init();
  MapperInit = Map221_Init;
  MapperWrite = Map221_Write;

  Map221_Mode = 0;
  Map221_Bank = 0;
  Map221_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 221 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map221_Write( WORD wAddr, BYTE byData )
{
  (void)byData;
  if ( wAddr < 0xc000 )
  {
    Map221_Mode = wAddr;
  }
  else
  {
    Map221_Bank = wAddr & 0x07;
    if ( NesHeader.byVRomSize == 0 )
      byVramWriteEnable = ( wAddr & 0x08 ) ? 0 : 1;
  }
  Map221_Sync();
}

#pragma GCC pop_options
