/*===================================================================*/
/*                                                                   */
/*              Mapper 237 (Teletubbies 420-in-1)                    */
/*                                                                   */
/*===================================================================*/

/* Compiled for size, to the end of this file: nothing here is run often,
   and -O3 makes three times the code of it ( every loop unrolled, every
   function it calls copied in ). */
#pragma GCC push_options
#pragma GCC optimize ( "Os" )

/* One register, written with address and data at once. Data bits 0-2:
   the 16K bank; bits 3-4 and address bit 2: the 128K block; bit 5:
   horizontal mirroring; bits 6-7: what is at $8000 and at $C000 ( see
   Map237_Sync ). Address bit 1 locks everything but data bits 0-2.
   Address bit 0 makes the real board give the menu a number for how
   many games to pretend it has, in place of the ROM: not done ( the
   core reads ROM directly ), the menu gets what the ROM holds there.
   The mirroring bit is as FCEUmm and puNES have it; the NESdev wiki
   says the opposite. */

BYTE Map237_Regs[ 2 ];     /* the address' low bits, the data */

/*-------------------------------------------------------------------*/
/*  Set the banks                                                    */
/*-------------------------------------------------------------------*/
void Map237_Sync()
{
  const BYTE byData = Map237_Regs[ 1 ];
  const DWORD dwBlock = ( byData & 0x18 ) | ( ( Map237_Regs[ 0 ] & 0x04 ) << 3 );
  DWORD dwLow = byData & 0x07;
  DWORD dwHigh = 0x07;

  /* Bit 7: the bank at $C000 too, not the block's last. Bit 6: bit 0 of
     the bank is 0 at $8000 ( and with bit 7, 1 at $C000: a 32K bank ) */
  if ( byData & 0x80 )
    dwHigh = dwLow | ( ( byData >> 6 ) & 0x01 );
  if ( byData & 0x40 )
    dwLow &= 0x06;

  Map203_Prg16( dwBlock | dwLow, dwBlock | dwHigh );
  InfoNES_Mirroring( ( byData & 0x20 ) ? 0 : 1 );
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 237                                            */
/*-------------------------------------------------------------------*/
void Map237_Init()
{
  Map0_Init();
  MapperInit = Map237_Init;
  MapperWrite = Map237_Write;

  Map237_Regs[ 0 ] = Map237_Regs[ 1 ] = 0;
  Map237_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 237 Write Function                                        */
/*-------------------------------------------------------------------*/
void Map237_Write( WORD wAddr, BYTE byData )
{
  if ( Map237_Regs[ 0 ] & 0x02 )
  {
    Map237_Regs[ 1 ] = ( Map237_Regs[ 1 ] & 0xf8 ) | ( byData & 0x07 );
  }
  else
  {
    Map237_Regs[ 0 ] = wAddr & 0x07;
    Map237_Regs[ 1 ] = byData;
  }
  Map237_Sync();
}

#pragma GCC pop_options
