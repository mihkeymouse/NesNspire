/*===================================================================*/
/*                                                                   */
/*  InfoNES_Types.h : Type definitions for InfoNES                   */
/*                                                                   */
/*  2000/5/4    InfoNES Project ( based on pNesX )                   */
/*                                                                   */
/*===================================================================*/

#ifndef InfoNES_TYPES_H_INCLUDED
#define InfoNES_TYPES_H_INCLUDED

/*-------------------------------------------------------------------*/
/*  Type definition                                                  */
/*-------------------------------------------------------------------*/
#ifndef DWORD
/* 32 bits on the PC too ( a long is 64 there ): the tests' pictures are
   then the calculator's ( InfoNES_GetSprHitY read sprite 0 two rows at a
   time through a 64-bit DWORD ) */
#ifdef __LP64__
typedef unsigned int   DWORD;
#else
typedef unsigned long  DWORD;
#endif
#endif /* !DWORD */

#ifndef WORD
typedef unsigned short WORD;
#endif /* !WORD */

#ifndef BYTE
typedef unsigned char  BYTE;
#endif /* !BYTE */

/*-------------------------------------------------------------------*/
/*  NULL definition                                                  */
/*-------------------------------------------------------------------*/
#ifndef NULL
#define NULL  0
#endif /* !NULL */

/*-------------------------------------------------------------------*/
/*  The code of every scanline, kept together                        */
/*-------------------------------------------------------------------*/

/* The calculator's instruction cache is 16K in four ways of 4K: code runs
   from it as long as no more than four lines in use are 4K ( or a
   multiple ) apart. The CPU core's handlers alone are 16K, one 64-byte
   slot an opcode ( K6502_arm.S ), so whatever else runs on every scanline
   competes with the four opcodes whose slots lie 4K apart from it. Left to
   the linker, that code lies scattered over 40K and where it falls changes
   with every edit anywhere: the same program was up to a fifth slower or
   faster for it.

   So the functions of every scanline are marked NES_HOT_IN( piece ) and
   each source file's piece starts at a place of its own in the 4K
   ( NES_HOT_PIECE( piece, offset ), once in the file ): together they
   cover the 4K as evenly as their sizes allow, and they lie the same in
   the calculator's program and in the speed model's
   ( tools/check_hot_layout.sh prints the map ). ARM builds only. */
#if defined( __arm__ ) && !defined( NES_NO_HOT )
#define NES_HOT_IN( piece )  __attribute__(( section( ".text.hot.nes." #piece ), aligned( 32 ) ))
#define NES_HOT_PIECE( piece, offset ) \
  __asm__( ".pushsection .text.hot.nes." #piece ",\"ax\",%progbits\n.p2align 12\n.space " #offset "\n.popsection\n" );
/* The data likewise: the data cache is 8K in four ways of 2K. A source file
   with data of every scanline starts its variables at a place of its own
   in the 2K ( NES_DATA_AT( offset ), once in the file, before any
   variable ), so that they lie against each other the same in the two
   programs. */
#define NES_DATA_AT( offset ) \
  __asm__( ".pushsection .bss\n.p2align 11\n.space " #offset "\n.popsection\n" \
           ".pushsection .data\n.p2align 11\n.space " #offset "\n.popsection\n" );
/* ( one variable at a place of its own ) */
#define NES_DATA_IN( piece )  __attribute__(( section( ".bss.nes." #piece ) ))
#define NES_DATA_PIECE( piece, offset ) \
  __asm__( ".pushsection .bss.nes." #piece ",\"aw\",%nobits\n.p2align 11\n.space " #offset "\n.popsection\n" );
#else
#define NES_HOT_IN( piece )
#define NES_HOT_PIECE( piece, offset )
#define NES_DATA_AT( offset )
#define NES_DATA_IN( piece )
#define NES_DATA_PIECE( piece, offset )
#endif

#endif /* !InfoNES_TYPES_H_INCLUDED */
