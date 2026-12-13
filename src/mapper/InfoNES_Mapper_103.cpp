/*===================================================================*/
/*                                                                   */
/*        Mapper 103 (Doki Doki Panic, a disk game on a cartridge)   */
/*                                                                   */
/*===================================================================*/

/* The last 32K of the ROM at $8000-$FFFF and, as the disk system had
   RAM where a cartridge has ROM, 8K of RAM at $6000 and 8K more over the
   ROM at $B800-$D7FF. A bit at $F000 shows ROM in both places instead:
   at $6000 the 8K bank that $8000 chose, at $B800 what the RAM covers.
   The RAM is written in either case. $E000 is the mirroring.

   $B800-$D7FF is not a bank of the core's: $A000-$DFFF with the RAM in
   it is kept in DRAM ( ROM, 8K of RAM, ROM ) and shown while the RAM is
   on. */

BYTE Map103_Bank;       /* $8000 */
BYTE Map103_Rom;        /* $F000 bit 4: ROM, not RAM */

/*-------------------------------------------------------------------*/
/*  Show RAM or ROM                                                  */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map103_Sync()
{
  if ( Map103_Rom )
  {
    SRAMBANK = ROMPAGE( Map103_Bank );
    ROMBANK1 = ROMLASTPAGE( 2 );
    ROMBANK2 = ROMLASTPAGE( 1 );
  }
  else
  {
    SRAMBANK = SRAM;
    ROMBANK1 = &DRAM[ 0x0000 ];
    ROMBANK2 = &DRAM[ 0x2000 ];
  }
}

/*-------------------------------------------------------------------*/
/*  Initialize Mapper 103                                            */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map103_Init()
{
  Map0_Init();

  MapperInit = Map103_Init;
  MapperWrite = Map103_Write;

  ROMBANK0 = ROMLASTPAGE( 3 );
  ROMBANK3 = ROMLASTPAGE( 0 );

  /* $A000-$DFFF of the ROM, and the RAM in the middle of it */
  InfoNES_MemoryCopy( &DRAM[ 0x0000 ], ROMLASTPAGE( 2 ), 0x2000 );
  InfoNES_MemoryCopy( &DRAM[ 0x2000 ], ROMLASTPAGE( 1 ), 0x2000 );
  InfoNES_MemorySet( &DRAM[ 0x1800 ], 0, 0x2000 );

  /* ( The board's registers start as they happen to: the RAM on ) */
  Map103_Bank = 0;
  Map103_Rom = 0;
  Map103_Sync();
}

/*-------------------------------------------------------------------*/
/*  Mapper 103 Write Function                                        */
/*-------------------------------------------------------------------*/
NES_MAPPER_SMALL void Map103_Write( WORD wAddr, BYTE byData )
{
  /* The RAM over the ROM */
  if ( wAddr >= 0xb800 && wAddr < 0xd800 )
    DRAM[ wAddr - 0xa000 ] = byData;

  switch ( wAddr & 0xf000 )
  {
    case 0x8000:
      Map103_Bank = byData & 0x0f;
      Map103_Sync();
      break;

    case 0xe000:
      InfoNES_Mirroring( ( byData & 0x08 ) ? 0 : 1 );
      break;

    case 0xf000:
      Map103_Rom = byData & 0x10;
      Map103_Sync();
      break;
  }
}
