/*===================================================================*/
/*                                                                   */
/*  K6502_arm.S : K6502_Step() for the ARM builds ( -DK6502_ASM )    */
/*                                                                   */
/*===================================================================*/

/*
 *  The same core as K6502_Step() in K6502.cpp, which is its specification:
 *  registers, flags, clocks and every memory access in the same order.
 *  ARM mode, ARMv5TE, for the ARM926EJ-S: no branch prediction ( a taken
 *  branch is three cycles, a load into the PC five ) and a byte loaded is
 *  late by two cycles. So every handler ends in its own dispatch, the
 *  handlers are 64 bytes apart and the dispatch is an addition to the PC
 *  ( no table of addresses to load from ), and the byte after the opcode
 *  is loaded while the opcode is on its way.
 *
 *  Registers while instructions run
 *    r4  rpc    pointer into the program: at a handler's start two past
 *               the opcode
 *    r5  ra     A
 *    r6  rx     X
 *    r7  ry     Y
 *    r8  rnz    N and Z as the last result: Z is a zero low byte, N is bit 7
 *               or bit 8 ( bit 8: N set apart from the byte, by PLP, RTI and
 *               BIT ); the bits above are zero
 *    r9  rcyc   ( clocks left - 1 ) << 8, and in the low byte the flags
 *               C, I, D, B, R and V where they are in F ( never N or Z ).
 *               Not negative while there is an instruction to run.
 *    r10 rram   RAM
 *    r11 rs     S << 24, and in the low 24 bits the length of the window
 *               ( see below; 0: none )
 *    r12 rlast  the last address in the window an instruction may start at
 *    lr  rtab   .Lslots: the handler of opcode n is at rtab + 64 * n, and
 *               the addresses of the variables are in the 32 bytes below
 *               ( one line of the data cache )
 *    r0-r3      free in a handler. At its start r0 is the opcode and r1 the
 *               byte after it ( an operand, or the next opcode ).
 *  r12 and lr are loaded again after a call into C, r4-r11 live through it.
 *
 *  The end of a handler ( NEXT, NEXT1, NEXT_JUMP ) takes the clocks, loads
 *  the next opcode and the byte after it and jumps. Between the two loads
 *  and the jump there is room for one instruction of the handler for free
 *  ( the opcode is not there yet ): the "fill", which may not use r0 or r1
 *  or change the ARM flags.
 *
 *  The program counter is a pointer ( the instruction's bytes are read
 *  through it ) into a window: a ROM bank, RAM or the cartridge RAM less
 *  the last two bytes, where three bytes can be read in a row. F_OFF is
 *  the pointer less the address. After an instruction that goes on to the
 *  next one, the pointer is compared with rlast only; after a jump it must
 *  be in rlast - length < pointer <= rlast. Outside the window the
 *  instruction is looked up again ( .Lremap ): a ROM bank here, anything
 *  else by K6502_AsmMap() in K6502.cpp, which near a bank's end or in the
 *  registers gives a copy of one instruction and no window.
 *
 *  A window's first byte has an address that ends in 00, and its length
 *  ends in FE, so rlast is at an address that ends in FD: the low byte of
 *  an address is found from the pointer and rlast alone ( the branches
 *  need it to count a clock when the page changes ). With no window rlast
 *  is set as far below a page's end, and below the copy.
 *
 *  A far write ( and a read at $4000-$5FFF ) may switch a bank. K6502.cpp
 *  looks the instruction up again after every one; here the window stays
 *  if the bank pointer it was made from is still the same ( F_SLOT,
 *  F_LO ), which comes to the same thing. A read below $4000 does neither
 *  there nor here.
 *
 *  The layout: K6502_Step() and the calls into C first, then the
 *  addresses, then the 256 slots of 64 bytes ( subsection n + 1 is opcode
 *  n's ), then what is seldom run ( subsection 300 ). The slots are as
 *  large as the instruction cache ( 16 KB, four ways ), so the handlers of
 *  opcodes n, n + 64, n + 128 and n + 192 share two of its sets and no
 *  others do. What is run often and does not fit in its slot ( a ROM bank
 *  read, an operation after a long address, the common ends ) is put in
 *  the slots of opcodes that programs do not use ( SPARE ), not after the
 *  slots, where it would be in the sets of some handler: five lines that
 *  a loop uses in one set are a miss or more on every turn. A handler too long for its slot is an error when
 *  the slots are filled ( SLOT_END ).
 */

        .arch   armv5te
        .syntax divided
        .arm

rpc     .req    r4
ra      .req    r5
rx      .req    r6
ry      .req    r7
rnz     .req    r8
rcyc    .req    r9
rram    .req    r10
rs      .req    r11
rlast   .req    r12
rtab    .req    lr

/* The stack frame. The first five are a K6502_Window ( K6502.cpp ). */
#define F_LO      0     /* the window's first byte */
#define F_SLOT    4     /* where F_LO was read from */
#define F_OFF     8     /* pointer - address */
#define F_LAST    12    /* rlast ( kept here for after a call ) */
#define F_LEN     16    /* the length, from K6502_AsmMap() only */
#define F_CLOCKS  20    /* wClocks - 1 */
#define F_RET     24    /* where .Lread_any, .Lwrite_any go back to after a call */
#define F_TMP     28    /* an address kept over a read ( read, change, write ) */
#define F_TMP2    32    /* the address of a far read */
#define FRAME     36    /* with the nine registers pushed: 72 bytes */

/* The registers, the interrupt pins, the clock and the ROM banks, in
   one block */
#define R_PC          0
#define R_CLOCKS      2
#define R_A           4
#define R_X           5
#define R_Y           6
#define R_SP          7
#define R_F           8
#define R_NMI_STATE   9
#define R_NMI_WIRING  10
#define R_IRQ_STATE   11
#define R_IRQ_WIRING  12
#define R_ROMBANK     16

/* The addresses below .Lslots */
#define L_ROMBANK   -4
#define L_REGS      -8
#define L_RAM       -12
#define L_ROM_SRAM  -16
#define L_SRAMBANK  -20
#define L_SRAM      -24
#define L_THIRD     -28

#define FLAG_C  0x01
#define FLAG_Z  0x02
#define FLAG_I  0x04
#define FLAG_D  0x08
#define FLAG_B  0x10
#define FLAG_R  0x20
#define FLAG_V  0x40
#define FLAG_N  0x80
#define FLAGS_F 0x7d    /* what rcyc holds */

#define S_ONE   0x01000000
#define S_MASK  0xff000000

#define VEC_NMI 0xfa    /* the vectors' places in the last bank, less 0x1f00 */
#define VEC_IRQ 0xfe

#define K6502_DATA_AT 1920   /* the registers' line: its place in the 2K */
#define SUB_FAR 300     /* the subsection after the slots */

        .bss
        .p2align 11     /* at a place of its own in the data cache's 2K ( InfoNES_Types.h, NES_DATA_AT ) */
        .space K6502_DATA_AT
        .balign 32      /* the 32 bytes are one line of the data cache */
        .global PC, g_wPassedClocks, A, X, Y, SP, F
        .global NMI_State, NMI_Wiring, IRQ_State, IRQ_Wiring
        .global ROMBANK
        .type   PC, %object
        .type   g_wPassedClocks, %object
        .type   A, %object
        .type   X, %object
        .type   Y, %object
        .type   SP, %object
        .type   F, %object
        .type   NMI_State, %object
        .type   NMI_Wiring, %object
        .type   IRQ_State, %object
        .type   IRQ_Wiring, %object
        .type   ROMBANK, %object
K6502_regs:
PC:              .space 2
g_wPassedClocks: .space 2
A:               .space 1
X:               .space 1
Y:               .space 1
SP:              .space 1
F:               .space 1
NMI_State:       .space 1
NMI_Wiring:      .space 1
IRQ_State:       .space 1
IRQ_Wiring:      .space 1
                 .space 3
ROMBANK:         .space 16      /* BYTE *ROMBANK[ 4 ]: read at every call, so with the registers */
        .size   PC, 2
        .size   g_wPassedClocks, 2
        .size   A, 1
        .size   X, 1
        .size   Y, 1
        .size   SP, 1
        .size   F, 1
        .size   NMI_State, 1
        .size   NMI_Wiring, 1
        .size   IRQ_State, 1
        .size   IRQ_Wiring, 1
        .size   ROMBANK, 16

        /* With the other code of every scanline ( InfoNES_Types.h, NES_HOT_PIECE ):
           4K aligned, so that the opcodes' slots lie the same against that code
           in the calculator's program and in the speed model's */
        .section .text.hot.nes.k6502, "ax", %progbits
        .p2align 12

/*-------------------------------------------------------------------*/
/*  Where the code goes                                               */
/*-------------------------------------------------------------------*/

/* An opcode's handler, in its slot ( with -DK6502_ASM_PROFILE under a
   name the speed tools list it by ) */
.macro OP code
        .subsection 0x\code + 1
.Lop_\code:
#ifdef K6502_ASM_PROFILE
op_\code:
#endif
.endm

/* What follows is after the slots */
.macro FAR code
        .subsection SUB_FAR
#ifdef K6502_ASM_PROFILE
op_\code\()_far\@:
#endif
.endm

/* The handler goes on after the slots */
.macro CONT code
        b       4f
        FAR     \code
4:
.endm

/* What follows goes into slot n, of an opcode that no program uses, after
   that opcode's own handler ( a branch to .Lunknown ): what is run often
   and has no room in its own slot. There it shares lines of the
   instruction cache with other such pieces only, never with the handlers
   of the opcodes in use ( see the layout above ). */
.macro SPARE n
        .subsection (\n) + 1
.endm

/* The handler goes on in slot n */
.macro CONT_SPARE n
        b       4f
        SPARE   \n
4:
.endm

/* A handler that is all after the slots */
.macro OPX code
        OP      \code
        CONT    \code
.endm

/* A part of K6502_Step() that is not an opcode's handler, named for the
   speed tools too */
.macro PART name
.L\name:
#ifdef K6502_ASM_PROFILE
k6502_\name:
#endif
.endm

/*-------------------------------------------------------------------*/
/*  The end of a handler                                             */
/*-------------------------------------------------------------------*/

.macro NOFILL
.endm

/* clk clocks, then the next instruction, which is at rpc: it follows
   this one ( or is a branch's target in the page of the branch's own
   operand: not below the window ). N is set by the first two when the
   clocks are used up or the pointer is past rlast, and then .Lseq_out
   sees which. */
.macro NEXT clk, fill=NOFILL
        subs    rcyc, rcyc, #(\clk << 8)
        cmppl   rlast, rpc
        ldrplb  r0, [rpc], #1
        ldrplb  r1, [rpc], #1
        \fill
        addpl   pc, rtab, r0, lsl #6
        b       .Lseq_out
.endm

/* The same after an instruction of one byte: the next one is at rpc - 1
   and the byte after it has been loaded once already. With the next one
   at rlast itself this goes to .Lseq_out1 too, which sees that. */
.macro NEXT1 clk, fill=NOFILL
        subs    rcyc, rcyc, #(\clk << 8)
        cmppl   rlast, rpc
        ldrplb  r0, [rpc, #-1]
        ldrplb  r1, [rpc], #1
        \fill
        addpl   pc, rtab, r0, lsl #6
        b       .Lseq_out1
.endm

/* clk clocks, then the next instruction, which is at rpc and may be
   anywhere. rcyc must come here not negative ( all the clocks of the
   instruction taken at once ): with the clocks used up the subtraction
   borrows, C is clear and HI fails as it does when the pointer is not in
   the window. */
.macro NEXT_JUMP clk
        subs    rcyc, rcyc, #(\clk << 8)
        rsbpl   r1, rpc, rlast
        movpl   r2, rs, lsl #8
        cmppl   r2, r1, lsl #8
        ldrhib  r0, [rpc], #1
        ldrhib  r1, [rpc], #1
        addhi   pc, rtab, r0, lsl #6
        b       .Ljump_out
.endm

/* The fills that set N and Z from a register */
.macro FNZ_A
        mov     rnz, ra
.endm

.macro FNZ_X
        mov     rnz, rx
.endm

.macro FNZ_Y
        mov     rnz, ry
.endm

.macro FNZ_3
        mov     rnz, r3
.endm

/*-------------------------------------------------------------------*/
/*  Flags and the stack                                              */
/*-------------------------------------------------------------------*/

/* F as it is pushed and stored */
.macro GETF dst
        and     \dst, rcyc, #FLAGS_F
        tst     rnz, #0x180
        orrne   \dst, \dst, #FLAG_N
        tst     rnz, #0xff
        orreq   \dst, \dst, #FLAG_Z
.endm

/* The flags from a byte: rnz is N in bit 8 and "not Z" in bit 2
   ( r2 destroyed ) */
.macro PUTF src
        and     r2, \src, #FLAGS_F
        bic     rcyc, rcyc, #0xff
        orr     rcyc, rcyc, r2
        and     rnz, \src, #(FLAG_N | FLAG_Z)
        eor     rnz, rnz, #FLAG_Z
        mov     rnz, rnz, lsl #1
.endm

/* C from the ARM carry */
.macro PUTC
        orrcs   rcyc, rcyc, #FLAG_C
        biccc   rcyc, rcyc, #FLAG_C
.endm

/* The stack ( r3 destroyed ). S is the top byte of rs: it wraps by itself. */
.macro SPUSH reg
        add     r3, rram, rs, lsr #24
        strb    \reg, [r3, #0x100]
        sub     rs, rs, #S_ONE
.endm

.macro SPULL reg
        add     rs, rs, #S_ONE
        add     r3, rram, rs, lsr #24
        ldrb    \reg, [r3, #0x100]
.endm

/*-------------------------------------------------------------------*/
/*  Addresses, from the operand's first byte in r1. A zero page       */
/*  address stays in r1; the others go to r0 ( r1, r2 destroyed ) and */
/*  may come with bit 16 set ( an index over the top ), which the     */
/*  slow paths take off.                                              */
/*-------------------------------------------------------------------*/

.macro EA_ZP
.endm

.macro EA_ZPX
        add     r1, r1, rx
        and     r1, r1, #0xff
.endm

.macro EA_ZPY
        add     r1, r1, ry
        and     r1, r1, #0xff
.endm

.macro EA_ABS
        ldrb    r2, [rpc], #1
        orr     r0, r1, r2, lsl #8
.endm

.macro EA_ABSX
        ldrb    r2, [rpc], #1
        add     r1, r1, rx
        add     r0, r1, r2, lsl #8
.endm

.macro EA_ABSY
        ldrb    r2, [rpc], #1
        add     r1, r1, ry
        add     r0, r1, r2, lsl #8
.endm

/* The same with a clock more when the index crosses a page ( the reads ) */
.macro EA_ABSX_R
        ldrb    r2, [rpc], #1
        add     r1, r1, rx
        cmp     r1, #0x100
        subhs   rcyc, rcyc, #0x100
        add     r0, r1, r2, lsl #8
.endm

.macro EA_ABSY_R
        ldrb    r2, [rpc], #1
        add     r1, r1, ry
        cmp     r1, #0x100
        subhs   rcyc, rcyc, #0x100
        add     r0, r1, r2, lsl #8
.endm

.macro EA_IX
        add     r1, r1, rx
        and     r1, r1, #0xff
        ldrb    r0, [rram, r1]
        add     r1, r1, #1
        and     r1, r1, #0xff
        ldrb    r1, [rram, r1]
        orr     r0, r0, r1, lsl #8
.endm

.macro EA_IY
        ldrb    r0, [rram, r1]
        add     r1, r1, #1
        and     r1, r1, #0xff
        ldrb    r1, [rram, r1]
        add     r0, r0, ry
        add     r0, r0, r1, lsl #8
.endm

.macro EA_IY_R
        ldrb    r0, [rram, r1]
        add     r1, r1, #1
        and     r1, r1, #0xff
        ldrb    r1, [rram, r1]
        add     r0, r0, ry
        cmp     r0, #0x100
        subhs   rcyc, rcyc, #0x100
        add     r0, r0, r1, lsl #8
.endm

/*-------------------------------------------------------------------*/
/*  What the instructions do: X_ m on the operand in register m       */
/*  ( r0 or r1; r2 destroyed ), and X_F its last instruction, the     */
/*  fill.                                                             */
/*-------------------------------------------------------------------*/

.macro LDA_ m
.ifnc \m, ra
        mov     ra, \m
.endif
.endm

.macro LDA_F
        mov     rnz, ra
.endm

.macro LDX_ m
.ifnc \m, rx
        mov     rx, \m
.endif
.endm

.macro LDX_F
        mov     rnz, rx
.endm

.macro LDY_ m
.ifnc \m, ry
        mov     ry, \m
.endif
.endm

.macro LDY_F
        mov     rnz, ry
.endm

.macro ORA_ m
        orr     ra, ra, \m
.endm

.macro ORA_F
        mov     rnz, ra
.endm

.macro AND_ m
        and     ra, ra, \m
.endm

.macro AND_F
        mov     rnz, ra
.endm

.macro EOR_ m
        eor     ra, ra, \m
.endm

.macro EOR_F
        mov     rnz, ra
.endm

/* A, the operand and the carry are added in the top byte, where the ARM
   flags come out as the 6502's: with the carry set the operand has ones
   below it, which pass the carry up ( the decimal flag is not looked at ) */
.macro ADC_ m
        movs    r2, rcyc, lsr #1
        subcs   \m, \m, #0x100
        mov     r2, ra, lsl #24
        adcs    r2, r2, \m, ror #8
        bic     rcyc, rcyc, #(FLAG_C | FLAG_V)
        orrcs   rcyc, rcyc, #FLAG_C
        orrvs   rcyc, rcyc, #FLAG_V
        mov     ra, r2, lsr #24
.endm

.macro ADC_F
        mov     rnz, ra
.endm

.macro SBC_ m
        movs    r2, rcyc, lsr #1
        mov     r2, ra, lsl #24
        sbcs    r2, r2, \m, lsl #24
        bic     rcyc, rcyc, #(FLAG_C | FLAG_V)
        orrcs   rcyc, rcyc, #FLAG_C
        orrvs   rcyc, rcyc, #FLAG_V
        mov     ra, r2, lsr #24
.endm

.macro SBC_F
        mov     rnz, ra
.endm

.macro CMP_ m
        subs    rnz, ra, \m
        PUTC
.endm

.macro CMP_F
        and     rnz, rnz, #0xff
.endm

.macro CPX_ m
        subs    rnz, rx, \m
        PUTC
.endm

.macro CPX_F
        and     rnz, rnz, #0xff
.endm

.macro CPY_ m
        subs    rnz, ry, \m
        PUTC
.endm

.macro CPY_F
        and     rnz, rnz, #0xff
.endm

/* V from bit 6, N from bit 7, Z from the operand and A */
.macro BIT_ m
        and     r2, \m, #FLAG_V
        bic     rcyc, rcyc, #FLAG_V
        orr     rcyc, rcyc, r2
        and     r2, \m, #0x80
        and     rnz, \m, ra
.endm

.macro BIT_F
        orr     rnz, rnz, r2, lsl #1
.endm

/* Read, change, write: on reg ( r2 destroyed ). N and Z are the fill's. */
.macro ASL_ reg
        mov     \reg, \reg, lsl #1
        bic     rcyc, rcyc, #FLAG_C
        orr     rcyc, rcyc, \reg, lsr #8
        and     \reg, \reg, #0xff
.endm

.macro LSR_ reg
        movs    \reg, \reg, lsr #1
        PUTC
.endm

.macro ROL_ reg
        and     r2, rcyc, #FLAG_C
        orr     \reg, r2, \reg, lsl #1
        bic     rcyc, rcyc, #FLAG_C
        orr     rcyc, rcyc, \reg, lsr #8
        and     \reg, \reg, #0xff
.endm

.macro ROR_ reg
        and     r2, rcyc, #FLAG_C
        orr     \reg, \reg, r2, lsl #8
        movs    \reg, \reg, lsr #1
        PUTC
.endm

.macro INC_ reg
        add     \reg, \reg, #1
        and     \reg, \reg, #0xff
.endm

.macro DEC_ reg
        sub     \reg, \reg, #1
        and     \reg, \reg, #0xff
.endm

/*-------------------------------------------------------------------*/
/*  The handlers by kind                                              */
/*-------------------------------------------------------------------*/

/* An operand read, then op: the byte after the opcode itself */
.macro RDOP_IMM code, op, clk
        OP      \code
        \op     r1
        NEXT    \clk, \op\()F
.endm

/* The zero page. split: op does not fit in the slot, and goes two slots on. */
.macro RDOP_ZP code, ea, op, clk, dst=r0, split=0
        OP      \code
        \ea
        ldrb    \dst, [rram, r1]
.if \split
        CONT_SPARE (0x\code+2)
.endif
        \op     \dst
        NEXT    \clk, \op\()F
.endm

/* Anywhere: RAM in the slot, a ROM bank in slot sp, the rest by
   .Lread_any. split: op does not fit in the slot, and RAM goes on with
   the ROM bank's. big: op is so long that it has slot sp to itself, and
   the ROM bank is read after the slots. */
.macro RDOP_MEM code, ea, op, clk, dst=r0, split=0, big=0, sp=0
        OP      \code
        \ea
        cmp     r0, #0x800
        ldrlob  \dst, [rram, r0]
        bhs     8f
.if \split
        b       5f
.else
        \op     \dst
        NEXT    \clk, \op\()F
.endif
.if \big
        SPARE   \sp
5:      \op     \dst
        NEXT    \clk, \op\()F
        FAR     \code
8:      tst     r0, #0x8000
        beq     7f
        ldr     r2, [rtab, #L_ROMBANK]
        and     r1, r0, #0x6000
        ldr     r2, [r2, r1, lsr #11]
        mov     r3, r0, lsl #19
        ldrb    \dst, [r2, r3, lsr #19]
        b       5b
.else
        SPARE   \sp
8:      tst     r0, #0x8000
        beq     7f
        ldr     r2, [rtab, #L_ROMBANK]
        and     r1, r0, #0x6000
        ldr     r2, [r2, r1, lsr #11]
        mov     r3, r0, lsl #19
        ldrb    \dst, [r2, r3, lsr #19]
5:      \op     \dst
        NEXT    \clk, \op\()F
        FAR     \code
.endif
.ifc \dst, r0
7:      add     r3, rtab, #((\sp) << 6)        @ back to 5 in slot sp
        add     r3, r3, #(5b - .Lslots - ((\sp) << 6))
        b       .Lread_any
.else
7:      adr     r3, 6f
        b       .Lread_any
6:      mov     \dst, r0
        b       5b
.endif
.endm

/* ORA, AND, EOR, ADC, LDA, CMP and SBC, by the opcodes of their eight
   ways to address. s_: the ones where it does not fit in the slot. The
   spare slot is the one two on ( an opcode ending in 3, 7, B or F ). */
.macro ALU op, dst, c_ix, c_zp, c_imm, c_abs, c_iy, c_zpx, c_absy, c_absx, s_abs=0, s_idx=0, s_zpx=0, big=0
        RDOP_MEM \c_ix, EA_IX, \op, 6, \dst, 1, \big, (0x\c_ix+2)
        RDOP_ZP  \c_zp, EA_ZP, \op, 3, \dst
        RDOP_IMM \c_imm, \op, 2
        RDOP_MEM \c_abs, EA_ABS, \op, 4, \dst, \s_abs, \big, (0x\c_abs+2)
        RDOP_MEM \c_iy, EA_IY_R, \op, 5, \dst, 1, \big, (0x\c_iy+2)
        RDOP_ZP  \c_zpx, EA_ZPX, \op, 4, \dst, \s_zpx
        RDOP_MEM \c_absy, EA_ABSY_R, \op, 4, \dst, \s_idx, \big, (0x\c_absy+2)
        RDOP_MEM \c_absx, EA_ABSX_R, \op, 4, \dst, \s_idx, \big, (0x\c_absx+2)
.endm

/* A register stored: RAM in the slot, the rest from slot sp by
   .Lwrite_any */
.macro STOP_ZP code, ea, src, clk
        OP      \code
        \ea
        strb    \src, [rram, r1]
        NEXT    \clk
.endm

.macro STOP_MEM code, ea, src, clk, sp
        OP      \code
        \ea
        cmp     r0, #0x800
        strlob  \src, [rram, r0]
        bhs     8f
        NEXT    \clk
        SPARE   \sp
8:      mov     r1, \src
        adr     r3, 9f
        b       .Lwrite_any
9:      NEXT    \clk
.endm

/* Read, change, write: the byte is in r3, which the end of a handler
   leaves alone */
.macro RMW_ACC code, op
        OP      \code
        \op     ra
        NEXT1   2, FNZ_A
.endm

.macro RMW_ZP code, ea, op, clk
        OP      \code
        \ea
        ldrb    r3, [rram, r1]
        \op     r3
        strb    r3, [rram, r1]
        NEXT    \clk, FNZ_3
.endm

.macro RMW_MEM code, ea, op, clk, split=0
        OP      \code
        \ea
        cmp     r0, #0x800
        bhs     8f
        ldrb    r3, [rram, r0]
.if \split
        CONT    \code
.endif
        \op     r3
        strb    r3, [rram, r0]
        NEXT    \clk, FNZ_3
        FAR     \code
8:      str     r0, [sp, #F_TMP]
        adr     r3, 7f
        b       .Lread_any
7:      mov     r3, r0
        \op     r3
        mov     rnz, r3
        mov     r1, r3
        ldr     r0, [sp, #F_TMP]
        adr     r3, 6f
        b       .Lwrite_any
6:      NEXT    \clk
.endm

/* ASL, ROL, LSR, ROR, DEC and INC, by the opcodes of their ways to
   address */
.macro RMW op, c_zp, c_abs, c_zpx, c_absx, s_abs=0, s_absx=0
        RMW_ZP  \c_zp, EA_ZP, \op, 5
        RMW_MEM \c_abs, EA_ABS, \op, 6, \s_abs
        RMW_ZP  \c_zpx, EA_ZPX, \op, 6
        RMW_MEM \c_absx, EA_ABSX, \op, 7, \s_absx
.endm

/* A branch: test sets the ARM flags, skip is the ARM condition on which
   the 6502 branch is not taken. Taken: 3 clocks, 4 when the target less
   one is not in the page of the operand's own address ( as K6502.cpp
   counts ). rpc is one past the operand and rlast at an address ending in
   FD, so their difference less 0x84 has in its low byte the operand's
   address's low byte less 128; the offset is added to that in the top
   byte, which overflows when the page is left. A branch four back may be
   a program waiting ( .Lidle ). */
.macro BRANCH code, skip, test:vararg
        OP      \code
        \test
        b\skip  .Lbranch_skip
        cmp     r1, #0xfc
        beq     .Lidle
        sub     r2, rpc, rlast
        mov     r0, r1, lsl #24
        sub     r2, r2, #0x84
        adds    r2, r0, r2, lsl #24
        add     rpc, rpc, r0, asr #24
        bvs     .Lbranch_cross
        NEXT    3
.endm

/*===================================================================*/
/*                                                                   */
/*  K6502_Step() :                                                   */
/*          Only the specified number of the clocks execute Op.      */
/*                                                                   */
/*===================================================================*/

        .subsection 0
        .global _Z10K6502_Stept
        .type   _Z10K6502_Stept, %function
_Z10K6502_Stept:
        push    {r4-r11, lr}
        adr     rtab, .Lslots
        sub     sp, sp, #FRAME
        ldr     r12, [rtab, #L_REGS]
        ldr     rram, [rtab, #L_RAM]
        ldmia   r12, {r1, r2, r3}       @ PC, clocks | A, X, Y, S | F, NMI_State, NMI_Wiring, IRQ_State
        sub     r0, r0, #1              @ wClocks has 16 bits ( the caller's duty in the AAPCS )
        str     r0, [sp, #F_CLOCKS]
        sub     rcyc, r0, r1, lsr #16   @ the clocks left to run, less 1
        and     r0, r3, #FLAGS_F
        orr     rcyc, r0, rcyc, lsl #8
        and     rnz, r3, #(FLAG_N | FLAG_Z)
        eor     rnz, rnz, #FLAG_Z       @ as PUTF
        mov     rnz, rnz, lsl #1
        ldrb    rx, [r12, #R_X]
        ldrb    ry, [r12, #R_Y]
        and     ra, r2, #0xff
        and     rs, r2, #S_MASK         @ no window
        ldrh    r0, [r12, #R_PC]        @ the address of the first instruction

        @ Dispose of it if there is an interrupt requirement
        ldrb    r2, [r12, #R_IRQ_WIRING]
        eor     r1, r3, r3, lsr #8
        tst     r1, #0xff00             @ NMI_State != NMI_Wiring
        bne     .Lentry_nmi
        cmp     r2, r3, lsr #24         @ IRQ_State != IRQ_Wiring
        bne     .Lentry_irq
.Lentry_run:
        cmp     rcyc, #0
        bge     .Lremap_addr
        mov     rpc, r0                 @ no clocks to run: the pointer is the address itself
        mov     r1, #0
        str     r1, [sp, #F_OFF]
        b       .Lexit

/* After an instruction of one byte: the next one is at rpc - 1 */
        PART    seq_out1
        sub     rpc, rpc, #1

/* The clocks used up, or the next instruction ( at rpc ) past rlast, or
   neither ( from .Lseq_out1 ) */
        PART    seq_out
        cmp     rcyc, #0
        blt     .Lexit
        cmp     rlast, rpc
        bmi     .Lremap
        ldrb    r0, [rpc], #1
        ldrb    r1, [rpc], #1
        add     pc, rtab, r0, lsl #6

/* After a jump: the clocks used up, or the target not in the window */
        PART    jump_out
        cmp     rcyc, #0
        blt     .Lexit

/* The instruction at rpc is looked up: in a ROM bank here ( if it is not
   in its last two bytes ) */
        PART    remap
        ldr     r1, [sp, #F_OFF]
        sub     r0, rpc, r1
        mov     r0, r0, lsl #16
        mov     r0, r0, lsr #16
.Lremap_addr:                           @ r0: its address
        tst     r0, #0x8000
        beq     .Lremap_far
        ldr     r2, [rtab, #L_ROMBANK]
        and     r1, r0, #0x6000
        ldr     r1, [r2, r1, lsr #11]!  @ r1: the bank, r2: where its pointer is
        mov     r3, r0, lsl #19
        cmp     r1, #0
        beq     .Lremap_far
        add     rpc, r1, r3, lsr #19
        add     rlast, r1, #0x1fc0
        add     rlast, rlast, #0x3d
        cmp     rpc, rlast
        bhi     .Lremap_far
        sub     r3, rpc, r0
        stmia   sp, {r1, r2, r3, r12}   @ F_LO, F_SLOT, F_OFF, F_LAST
        and     rs, rs, #S_MASK
        orr     rs, rs, #0x1f00
        orr     rs, rs, #0xfe
        ldrb    r0, [rpc], #1
        ldrb    r1, [rpc], #1
        add     pc, rtab, r0, lsl #6

        PART    remap_far
        add     r1, sp, #F_LO
        bl      K6502_AsmMap            @ r0: the address
        mov     rpc, r0
        ldr     rlast, [sp, #F_LAST]
        ldr     r1, [sp, #F_LEN]
        adr     rtab, .Lslots
        and     rs, rs, #S_MASK
        orr     rs, rs, r1
        ldrb    r0, [rpc], #1
        ldrb    r1, [rpc], #1
        add     pc, rtab, r0, lsl #6

/*-------------------------------------------------------------------*/
/*  Memory that is not RAM below $0800, by a call into C ( the rest   */
/*  of .Lread_any and .Lwrite_any, which are in spare slots )         */
/*-------------------------------------------------------------------*/

/* The registers read by K6502_Read() with the clock set; after one at
   $4000-$5FFF the window is checked */
        PART    read_io
        str     r3, [sp, #F_RET]
        ldr     r1, [sp, #F_CLOCKS]
        str     r0, [sp, #F_TMP2]
        sub     r1, r1, rcyc, asr #8    @ the clocks run so far
        bl      K6502_AsmRead
        ldr     r1, [sp, #F_TMP2]
        ldr     rlast, [sp, #F_LAST]
        adr     rtab, .Lslots
        cmp     r1, #0x4000
        ldrlo   pc, [sp, #F_RET]
        b       .Lrevalidate

/* Written by K6502_Write() with the clock set, and then the window is
   checked */
        PART    write_io
        str     r3, [sp, #F_RET]
        ldr     r2, [sp, #F_CLOCKS]
        sub     r2, r2, rcyc, asr #8    @ the clocks run so far
        bl      K6502_AsmWrite
        ldr     rlast, [sp, #F_LAST]
        adr     rtab, .Lslots

/* After a call that may have switched a bank: the window is good while
   its bank pointer is where it was read from. If not, no window, and
   rlast below the rest of this instruction. r0 is kept. */
        PART    revalidate
        ldr     r1, [sp, #F_SLOT]
        ldr     r2, [sp, #F_LO]
        ldr     r1, [r1]
        cmp     r1, r2
        ldreq   pc, [sp, #F_RET]
        and     rs, rs, #S_MASK
        sub     rlast, rpc, #0x100
        str     rlast, [sp, #F_LAST]
        ldr     pc, [sp, #F_RET]

/* The addresses, in the line of the data cache below the slots */
        .balign 64
        .space  32
        .word   0
        .word   0xaaaaaaab              @ L_THIRD: 2 / 3 as a fraction of 2^32
        .word   SRAM
        .word   SRAMBANK
        .word   ROM_SRAM
        .word   RAM
        .word   K6502_regs
        .word   ROMBANK
        .subsection 1
.Lslots:
        OP      00                      @ here, so that the assembler marks the
        b       .Lbrk                   @ slots as code again after the addresses

/*-------------------------------------------------------------------*/
/*  The ways in and out                                               */
/*-------------------------------------------------------------------*/

        .subsection SUB_FAR

/* The registers back, and the clocks run too many. rpc is at the next
   instruction. */
        PART    exit
        ldr     r1, [sp, #F_OFF]
        ldr     r12, [rtab, #L_REGS]
        mvn     r2, rcyc, asr #8        @ - clocks left
        sub     r0, rpc, r1             @ the address
        strh    r2, [r12, #R_CLOCKS]
        strh    r0, [r12, #R_PC]
        orr     r1, ra, rx, lsl #8
        orr     r1, r1, ry, lsl #16
        and     r2, rs, #S_MASK
        orr     r1, r1, r2
        GETF    r2
        str     r1, [r12, #R_A]
        strb    r2, [r12, #R_F]
        add     sp, sp, #FRAME
        pop     {r4-r11, pc}

/* An interrupt before the first instruction. r0: the address,
   r12: K6502_regs, r2: IRQ_Wiring */
        PART    entry_nmi
        ldrb    r1, [r12, #R_NMI_WIRING]
        mov     r2, #VEC_NMI
        strb    r1, [r12, #R_NMI_STATE]
        b       1f

        PART    entry_irq
        tst     rcyc, #FLAG_I           @ only if the I flag is clear
        bne     .Lentry_run
        strb    r2, [r12, #R_IRQ_STATE]
        mov     r2, #VEC_IRQ
1:      mov     rpc, r0                 @ the pointer is the address itself
        mov     r1, #0
        str     r1, [sp, #F_OFF]
        sub     rcyc, rcyc, #(7 << 8)

/* An interrupt: to the vector with the address ( of rpc ) and the flags
   on the stack. r2: the vector ( VEC_ ). The clocks are the caller's. */
        PART    interrupt
        ldr     r1, [sp, #F_OFF]
        sub     r0, rpc, r1             @ the address ( only its two low bytes are stored )
        mov     r1, r0, lsr #8
        SPUSH   r1
        SPUSH   r0
        GETF    r0
        bic     r0, r0, #FLAG_B
        SPUSH   r0
        bic     rcyc, rcyc, #FLAG_D
        orr     rcyc, rcyc, #FLAG_I
        PART    vector
        ldr     r1, [rtab, #L_ROMBANK]
        add     r2, r2, #0x1f00
        ldr     r1, [r1, #12]
        ldr     r3, [sp, #F_OFF]
        add     r1, r1, r2
        ldrb    r0, [r1]
        ldrb    r1, [r1, #1]
        orr     r0, r0, r1, lsl #8
        add     rpc, r3, r0
        cmp     rcyc, #0
        blt     .Lexit
        rsb     r1, rpc, rlast          @ in the window, as NEXT_JUMP ( at the
        mov     r2, rs, lsl #8          @ first instruction there is none: the
        cmp     r2, r1, lsl #8          @ length is 0 )
        bls     .Lremap
        ldrb    r0, [rpc], #1
        ldrb    r1, [rpc], #1
        add     pc, rtab, r0, lsl #6

/* A branch four back, taken ( r1 is 0xFC ): as BRANCH does it, but if
   it goes to LDA Zpg in the window and A, N and Z are already what that
   will load, the two go round until the clocks end with nothing changing
   ( nothing else runs inside one K6502_Step() ): 6 clocks a turn. The
   turns are left out except the last, whole or not; the instructions run
   from here on end the clocks where all of them would have. */
        PART    idle
        mov     r0, #0xfc000000
        sub     r2, rpc, rlast
        sub     r2, r2, #0x84
        adds    r2, r0, r2, lsl #24
        sub     rpc, rpc, #4            @ the target
        bvs     .Lbranch_cross
        movs    r2, rs, lsl #8          @ the page is not left: the target is in the
        beq     2f                      @ window, if there is one
        ldrb    r0, [rpc]
        cmp     r0, #0xa5
        bne     2f
        ldrb    r0, [rpc, #1]
        ldrb    r0, [rram, r0]
        cmp     r0, ra
        cmpeq   rnz, ra
        bne     2f
        mov     r0, rcyc, asr #8
        subs    r0, r0, #3              @ the clocks left after this branch, less 1
        ble     2f
        ldr     r1, [rtab, #L_THIRD]
        umull   r2, r3, r0, r1
        mov     r3, r3, lsr #2          @ / 6: the turns left out
        add     r3, r3, r3, lsl #1
        sub     rcyc, rcyc, r3, lsl #9  @ 6 clocks each
2:      NEXT    3

/* A jump to itself ( waiting for an interrupt ): all the jumps left.
   nLeft -= ( ( nLeft + 2 ) / 3 ) * 3 leaves ( clocks left - 1 ) % 3 - 3
   in rcyc's clocks. rpc is at the jump. */
        PART    jmp_self
        sub     rcyc, rcyc, #(3 << 8)
        movs    r0, rcyc, asr #8
        bmi     .Lexit
        ldr     r1, [rtab, #L_THIRD]
        umull   r2, r3, r0, r1
        mov     r3, r3, lsr #1          @ / 3
        add     r3, r3, r3, lsl #1
        sub     r0, r0, r3
        sub     r0, r0, #3
        and     r1, rcyc, #0xff
        orr     rcyc, r1, r0, lsl #8
        b       .Lexit

/*-------------------------------------------------------------------*/
/*  The spare slots: the 64 opcodes that end in 3, 7, B or F, which   */
/*  no program uses ( one byte and two clocks, as any unknown one ).  */
/*  Fifteen instructions of something else fit after the branch.      */
/*-------------------------------------------------------------------*/

.irp hi, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, A, B, C, D, E, F
.irp lo, 3, 7, B, F
        OP      \hi\lo
        b       .Lunknown
.endr
.endr

/* The byte at r0 ( bit 16 may be set ) into r0, then to r3. r1, r2
   destroyed. As RD() in K6502.cpp: the cartridge RAM, the ROM banks and
   the RAM's mirrors here, the registers by .Lread_io. */
        SPARE   0x07
        PART    read_any
        mov     r0, r0, lsl #16
        mov     r0, r0, lsr #16
        cmp     r0, #0x6000
        bhs     .Lread_cart
        cmp     r0, #0x2000
        biclo   r0, r0, #0x1800
        ldrlob  r0, [rram, r0]
        bxlo    r3
        b       .Lread_io
.Lread_rom:
        ldr     r2, [rtab, #L_ROMBANK]
        and     r1, r0, #0x6000
        ldr     r2, [r2, r1, lsr #11]
        mov     r0, r0, lsl #19
        ldrb    r0, [r2, r0, lsr #19]
        bx      r3

        SPARE   0x17
        PART    read_cart
        tst     r0, #0x8000
        bne     .Lread_rom
        ldr     r1, [rtab, #L_ROM_SRAM] @ ( ROM_SRAM ? SRAM : SRAMBANK )[ r0 & 0x1fff ]
        ldr     r2, [rtab, #L_SRAMBANK]
        ldrb    r1, [r1]
        ldr     r2, [r2]
        cmp     r1, #0
        ldrne   r2, [rtab, #L_SRAM]
        mov     r0, r0, lsl #19
        ldrb    r0, [r2, r0, lsr #19]
        bx      r3

/* r1 to the byte at r0 ( bit 16 may be set ), then to r3. r0-r2
   destroyed. As WR() in K6502.cpp: the battery RAM and the RAM's mirrors
   here, the rest by .Lwrite_io. */
        SPARE   0x37
        PART    write_any
        mov     r0, r0, lsl #16
        mov     r0, r0, lsr #16
        and     r2, r0, #0xe000
        cmp     r2, #0x6000
        beq     .Lwrite_cart
        cmp     r0, #0x2000
        biclo   r0, r0, #0x1800
        strlob  r1, [rram, r0]
        bxlo    r3
        b       .Lwrite_io

        SPARE   0x47
        PART    write_cart
        ldr     r2, [rtab, #L_ROM_SRAM]
        ldrb    r2, [r2]
        cmp     r2, #0
        beq     .Lwrite_io
        ldr     r2, [rtab, #L_SRAM]
        mov     r0, r0, lsl #19
        mov     r0, r0, lsr #19
        strb    r1, [r2, r0]
        bx      r3

/* A branch not taken */
        SPARE   0x57
        PART    branch_skip
        NEXT    2

/* The end of JSR and RTS */
        PART    jump_6
        NEXT_JUMP 6

/* A branch taken out of its page: the target may be outside the window */
        SPARE   0x67
        PART    branch_cross
        NEXT_JUMP 4

/* An opcode that is not known */
        PART    unknown
        NEXT1   2

/*-------------------------------------------------------------------*/
/*  The instructions                                                  */
/*-------------------------------------------------------------------*/

        FAR     00                      @ BRK: rpc is two past it
.Lbrk:
        ldr     r2, [sp, #F_OFF]
        sub     r0, rpc, r2
        mov     r1, r0, lsr #8
        SPUSH   r1
        SPUSH   r0
        orr     rcyc, rcyc, #FLAG_B
        GETF    r0
        SPUSH   r0
        orr     rcyc, rcyc, #FLAG_I
        bic     rcyc, rcyc, #FLAG_D
        sub     rcyc, rcyc, #(7 << 8)
        mov     r2, #VEC_IRQ
        b       .Lvector

        ALU     ORA_, r0, 01, 05, 09, 0D, 11, 15, 19, 1D
        RMW     ASL_, 06, 0E, 16, 1E, 1, 1
        RMW_ACC 0A, ASL_

        OP      08                      @ PHP
        orr     rcyc, rcyc, #FLAG_B
        GETF    r0
        SPUSH   r0
        NEXT1   3

        BRANCH  10, ne, tst rnz, #0x180                 @ BPL

        OP      18                      @ CLC
        bic     rcyc, rcyc, #FLAG_C
        NEXT1   2

        OP      20                      @ JSR Abs: rpc is at the operand's second byte
        ldrb    r0, [rpc]
        ldr     r2, [sp, #F_OFF]
        add     r3, rram, rs, lsr #24
        orr     r0, r1, r0, lsl #8
        sub     r1, rpc, r2             @ its address
        add     rpc, r2, r0
        mov     r2, r1, lsr #8
        strb    r2, [r3, #0x100]
        sub     rs, rs, #S_ONE
        add     r3, rram, rs, lsr #24
        strb    r1, [r3, #0x100]
        sub     rs, rs, #S_ONE
        b       .Ljump_6

        ALU     AND_, r0, 21, 25, 29, 2D, 31, 35, 39, 3D
        RMW     ROL_, 26, 2E, 36, 3E, 1, 1
        RMW_ACC 2A, ROL_
        RDOP_ZP  24, EA_ZP, BIT_, 3
        RDOP_MEM 2C, EA_ABS, BIT_, 4, r0, 1, 1, 0x27

        OP      28                      @ PLP
        SPULL   r0
        orr     r0, r0, #FLAG_R
        PUTF    r0
        NEXT1   4

        BRANCH  30, eq, tst rnz, #0x180                 @ BMI

        OP      38                      @ SEC
        orr     rcyc, rcyc, #FLAG_C
        NEXT1   2

        OPX     40                      @ RTI
        SPULL   r0
        orr     r0, r0, #FLAG_R
        PUTF    r0
        SPULL   r0
        SPULL   r1
        ldr     r2, [sp, #F_OFF]
        orr     r0, r0, r1, lsl #8
        add     rpc, r2, r0
        NEXT_JUMP 6

        ALU     EOR_, r0, 41, 45, 49, 4D, 51, 55, 59, 5D
        RMW     LSR_, 46, 4E, 56, 5E, 0, 1
        RMW_ACC 4A, LSR_

        OP      48                      @ PHA
        SPUSH   ra
        NEXT1   3

        OP      4C                      @ JMP Abs: rpc is at the operand's second byte
        ldrb    r0, [rpc]
        ldr     r2, [sp, #F_OFF]
        sub     r3, rpc, #2             @ this instruction
        orr     r0, r1, r0, lsl #8
        add     rpc, r2, r0
        cmp     rpc, r3
        beq     .Ljmp_self
        NEXT_JUMP 3

        BRANCH  50, ne, tst rcyc, #FLAG_V               @ BVC

        OP      58                      @ CLI
        tst     rcyc, #FLAG_I
        bic     rcyc, rcyc, #FLAG_I
        bne     1f
        NEXT1   2
        FAR     58
1:      ldr     r2, [rtab, #L_REGS]     @ I was set: an IRQ that waited comes now
        ldrb    r0, [r2, #R_IRQ_STATE]
        ldrb    r3, [r2, #R_IRQ_WIRING]
        cmp     r0, r3
        beq     2f
        strb    r3, [r2, #R_IRQ_STATE]
        sub     rpc, rpc, #1            @ the next instruction
        sub     rcyc, rcyc, #(9 << 8)
        mov     r2, #VEC_IRQ
        b       .Linterrupt
2:      NEXT1   2

        OP      60                      @ RTS
        SPULL   r0
        SPULL   r1
        ldr     r2, [sp, #F_OFF]
        orr     r0, r0, r1, lsl #8
        add     r0, r0, #1              @ over the top: not in a window, and looked up from its low 16 bits
        add     rpc, r2, r0
        b       .Ljump_6

        ALU     ADC_, r0, 61, 65, 69, 6D, 71, 75, 79, 7D, 1, 1, 1, 1
        RMW     ROR_, 66, 6E, 76, 7E, 1, 1
        RMW_ACC 6A, ROR_

        OP      68                      @ PLA
        SPULL   ra
        NEXT1   4, FNZ_A

        OPX     6C                      @ JMP (Abs): the high byte from the same page
        EA_ABS
        str     r0, [sp, #F_TMP]
        adr     r3, 1f
        b       .Lread_any
1:      ldr     r1, [sp, #F_TMP]
        str     r0, [sp, #F_TMP]
        and     r2, r1, #0xff
        cmp     r2, #0xff
        addne   r0, r1, #1
        subeq   r0, r1, #0xff
        adr     r3, 2f
        b       .Lread_any
2:      ldr     r1, [sp, #F_TMP]
        ldr     r2, [sp, #F_OFF]
        orr     r0, r1, r0, lsl #8
        add     rpc, r2, r0
        NEXT_JUMP 5

        BRANCH  70, eq, tst rcyc, #FLAG_V               @ BVS

        OP      78                      @ SEI
        orr     rcyc, rcyc, #FLAG_I
        NEXT1   2

        STOP_MEM 81, EA_IX, ra, 6, 0x83 @ STA
        STOP_ZP  85, EA_ZP, ra, 3
        STOP_MEM 8D, EA_ABS, ra, 4, 0x8F
        STOP_MEM 91, EA_IY, ra, 6, 0x93
        STOP_ZP  95, EA_ZPX, ra, 4
        STOP_MEM 99, EA_ABSY, ra, 5, 0x9B
        STOP_MEM 9D, EA_ABSX, ra, 5, 0x9F
        STOP_ZP  84, EA_ZP, ry, 3       @ STY
        STOP_MEM 8C, EA_ABS, ry, 4, 0x87
        STOP_ZP  94, EA_ZPX, ry, 4
        STOP_ZP  86, EA_ZP, rx, 3       @ STX
        STOP_MEM 8E, EA_ABS, rx, 4, 0x97
        STOP_ZP  96, EA_ZPY, rx, 4

        OP      88                      @ DEY
        DEC_    ry
        NEXT1   2, FNZ_Y

        OP      8A                      @ TXA
        mov     ra, rx
        NEXT1   2, FNZ_A

        BRANCH  90, ne, tst rcyc, #FLAG_C               @ BCC

        OP      98                      @ TYA
        mov     ra, ry
        NEXT1   2, FNZ_A

        OP      9A                      @ TXS
        bic     rs, rs, #S_MASK
        orr     rs, rs, rx, lsl #24
        NEXT1   2

        ALU     LDA_, ra, A1, A5, A9, AD, B1, B5, B9, BD
        RDOP_IMM A0, LDY_, 2            @ LDY
        RDOP_ZP  A4, EA_ZP, LDY_, 3, ry
        RDOP_MEM AC, EA_ABS, LDY_, 4, ry, 0, 0, 0xA7
        RDOP_ZP  B4, EA_ZPX, LDY_, 4, ry
        RDOP_MEM BC, EA_ABSX_R, LDY_, 4, ry, 0, 0, 0xB7
        RDOP_IMM A2, LDX_, 2            @ LDX
        RDOP_ZP  A6, EA_ZP, LDX_, 3, rx
        RDOP_MEM AE, EA_ABS, LDX_, 4, rx, 0, 0, 0xAB
        RDOP_ZP  B6, EA_ZPY, LDX_, 4, rx
        RDOP_MEM BE, EA_ABSY_R, LDX_, 4, rx, 0, 0, 0x8B

        OP      A8                      @ TAY
        mov     ry, ra
        NEXT1   2, FNZ_A

        OP      AA                      @ TAX
        mov     rx, ra
        NEXT1   2, FNZ_A

        BRANCH  B0, eq, tst rcyc, #FLAG_C               @ BCS

        OP      B8                      @ CLV
        bic     rcyc, rcyc, #FLAG_V
        NEXT1   2

        OP      BA                      @ TSX
        mov     rx, rs, lsr #24
        NEXT1   2, FNZ_X

        ALU     CMP_, r0, C1, C5, C9, CD, D1, D5, D9, DD, 0, 1, 0, 1
        RMW     DEC_, C6, CE, D6, DE
        RDOP_IMM C0, CPY_, 2            @ CPY
        RDOP_ZP  C4, EA_ZP, CPY_, 3
        RDOP_MEM CC, EA_ABS, CPY_, 4, r0, 0, 1, 0xC7

        OP      C8                      @ INY
        INC_    ry
        NEXT1   2, FNZ_Y

        OP      CA                      @ DEX
        DEC_    rx
        NEXT1   2, FNZ_X

        BRANCH  D0, eq, tst rnz, #0xff                  @ BNE

        OP      D8                      @ CLD
        bic     rcyc, rcyc, #FLAG_D
        NEXT1   2

        ALU     SBC_, r0, E1, E5, E9, ED, F1, F5, F9, FD, 1, 1, 1, 1
        RMW     INC_, E6, EE, F6, FE
        RDOP_IMM E0, CPX_, 2            @ CPX
        RDOP_ZP  E4, EA_ZP, CPX_, 3
        RDOP_MEM EC, EA_ABS, CPX_, 4, r0, 0, 1, 0xE7

        OP      E8                      @ INX
        INC_    rx
        NEXT1   2, FNZ_X

        BRANCH  F0, ne, tst rnz, #0xff                  @ BEQ

        OP      F8                      @ SED
        orr     rcyc, rcyc, #FLAG_D
        NEXT1   2

        /* The unlisted instructions that do nothing with an operand byte... */
.irp code, 80, 82, 89, C2, E2
        OP      \code
        NEXT    2
.endr
.irp code, 04, 44, 64
        OP      \code
        NEXT    3
.endr
.irp code, 14, 34, 54, 74, D4, F4
        OP      \code
        NEXT    4
.endr
        /* ...and with two */
.irp code, 0C, 1C, 3C, 5C, 7C, DC, FC
        OP      \code
        add     rpc, rpc, #1
        NEXT    4
.endr

/*-------------------------------------------------------------------*/
/*  Every slot filled to its 64 bytes. NOP, the unlisted ones of one  */
/*  byte and any other opcode: one byte and two clocks.               */
/*-------------------------------------------------------------------*/

.macro SLOT_END code
        .subsection 0x\code + 1
.ifndef .Lop_\code
        OP      \code
        NEXT1   2
.endif
.if . - .Lop_\code > 64
        .error "the handler of \code does not fit in its slot"
.endif
        .balign 64
.endm

.irp hi, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, A, B, C, D, E, F
.irp lo, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, A, B, C, D, E, F
        SLOT_END \hi\lo
.endr
.endr

        .subsection SUB_FAR
#ifdef K6502_ASM_PROFILE
k6502_end:
#endif
        .size   _Z10K6502_Stept, . - _Z10K6502_Stept
