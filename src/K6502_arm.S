/*===================================================================*/
/*                                                                   */
/*  K6502_arm.S : K6502_Step() for the ARM builds ( -DK6502_ASM )    */
/*                                                                   */
/*===================================================================*/

/*
 *  The same core as K6502_Step() in K6502.cpp, which is its specification:
 *  registers, flags, clocks and every memory access in the same order.
 *  ARM mode, ARMv5TE, for the ARM926EJ-S ( no branch prediction: a taken
 *  branch is three cycles, so every handler ends in its own dispatch ).
 *
 *  Registers while instructions run
 *    r4  rpc    pointer to the next byte of the program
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
 *    lr  rtab   K6502_optable
 *    r0-r3      free in a handler; r0 is the opcode at its start
 *  r12 and lr are loaded again after a call into C, r4-r11 live through it.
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
 *  F_LO ), which comes to the same thing.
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

/* The registers, the interrupt pins and the clock, in one block */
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

        .bss
        .balign 4
        .global PC, g_wPassedClocks, A, X, Y, SP, F
        .global NMI_State, NMI_Wiring, IRQ_State, IRQ_Wiring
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

        .text

/*-------------------------------------------------------------------*/
/*  The end of a handler                                             */
/*-------------------------------------------------------------------*/

/* An opcode's handler ( with -DK6502_ASM_PROFILE under a name the
   speed tools list it by ) */
.macro OP code
.Lop_\code:
#ifdef K6502_ASM_PROFILE
op_\code:
#endif
.endm

/* A part of K6502_Step() that is not an opcode's handler, named for the
   speed tools too */
.macro PART name
.L\name:
#ifdef K6502_ASM_PROFILE
k6502_\name:
#endif
.endm

/* clk clocks, then the next instruction, which follows this one ( or is
   a branch's target in the page of the branch's own operand: not below
   the window ). N is set by the first two when the clocks are used up or
   the pointer is past rlast, and then .Lseq_out sees which. */
.macro NEXT clk
        subs    rcyc, rcyc, #(\clk << 8)
        cmppl   rlast, rpc
        ldrplb  r0, [rpc], #1
        ldrpl   pc, [rtab, r0, lsl #2]
        b       .Lseq_out
.endm

/* clk clocks, then the next instruction, which may be anywhere. rcyc
   must come here not negative ( all the clocks of the instruction taken
   at once ): with the clocks used up the subtraction borrows, C is clear
   and HI fails as it does when the pointer is not in the window. */
.macro NEXT_JUMP clk
        subs    rcyc, rcyc, #(\clk << 8)
        rsbpl   r1, rpc, rlast
        movpl   r2, rs, lsl #8
        cmppl   r2, r1, lsl #8
        ldrhib  r0, [rpc], #1
        ldrhi   pc, [rtab, r0, lsl #2]
        b       .Lseq_out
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

/* The flags from a byte ( r1 destroyed ) */
.macro PUTF src
        and     r1, \src, #FLAGS_F
        bic     rcyc, rcyc, #0xff
        orr     rcyc, rcyc, r1
        and     rnz, \src, #FLAG_N
        mov     rnz, rnz, lsl #1
        tst     \src, #FLAG_Z
        orreq   rnz, rnz, #1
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
/*  Addresses: into r0 ( r1 destroyed ). A zero page address is below */
/*  0x100; the others may come with bit 16 set ( an index over the    */
/*  top ), which the slow paths take off.                             */
/*-------------------------------------------------------------------*/

.macro EA_ZP
        ldrb    r0, [rpc], #1
.endm

.macro EA_ZPX
        ldrb    r0, [rpc], #1
        add     r0, r0, rx
        and     r0, r0, #0xff
.endm

.macro EA_ZPY
        ldrb    r0, [rpc], #1
        add     r0, r0, ry
        and     r0, r0, #0xff
.endm

.macro EA_ABS
        ldrb    r0, [rpc], #1
        ldrb    r1, [rpc], #1
        orr     r0, r0, r1, lsl #8
.endm

.macro EA_ABSX
        ldrb    r0, [rpc], #1
        ldrb    r1, [rpc], #1
        add     r0, r0, rx
        add     r0, r0, r1, lsl #8
.endm

.macro EA_ABSY
        ldrb    r0, [rpc], #1
        ldrb    r1, [rpc], #1
        add     r0, r0, ry
        add     r0, r0, r1, lsl #8
.endm

/* The same with a clock more when the index crosses a page ( the reads ) */
.macro EA_ABSX_R
        ldrb    r0, [rpc], #1
        ldrb    r1, [rpc], #1
        add     r0, r0, rx
        cmp     r0, #0x100
        subhs   rcyc, rcyc, #0x100
        add     r0, r0, r1, lsl #8
.endm

.macro EA_ABSY_R
        ldrb    r0, [rpc], #1
        ldrb    r1, [rpc], #1
        add     r0, r0, ry
        cmp     r0, #0x100
        subhs   rcyc, rcyc, #0x100
        add     r0, r0, r1, lsl #8
.endm

.macro EA_IX
        ldrb    r0, [rpc], #1
        add     r0, r0, rx
        and     r0, r0, #0xff
        ldrb    r1, [rram, r0]
        add     r0, r0, #1
        and     r0, r0, #0xff
        ldrb    r0, [rram, r0]
        orr     r0, r1, r0, lsl #8
.endm

.macro EA_IY
        ldrb    r0, [rpc], #1
        ldrb    r1, [rram, r0]
        add     r0, r0, #1
        and     r0, r0, #0xff
        ldrb    r0, [rram, r0]
        add     r1, r1, ry
        add     r0, r1, r0, lsl #8
.endm

.macro EA_IY_R
        ldrb    r0, [rpc], #1
        ldrb    r1, [rram, r0]
        add     r0, r0, #1
        and     r0, r0, #0xff
        ldrb    r0, [rram, r0]
        add     r1, r1, ry
        cmp     r1, #0x100
        subhs   rcyc, rcyc, #0x100
        add     r0, r1, r0, lsl #8
.endm

/*-------------------------------------------------------------------*/
/*  Memory                                                            */
/*-------------------------------------------------------------------*/

/* The byte at r0 into dst: RAM here, the rest at RD_FAR, which the
   handler puts after its end. r1-r3 destroyed. */
.macro RD_MEM dst
        cmp     r0, #0x800
        ldrlob  \dst, [rram, r0]
        bhs     8f
9:
.endm

.macro RD_FAR dst
8:      movs    r1, r0, lsl #17         @ C: $8000 and above
        bcc     7f
        ldr     r2, =ROMBANK
        mov     r3, r1, lsr #30
        ldr     r2, [r2, r3, lsl #2]
        mov     r1, r1, lsl #2
        ldrb    \dst, [r2, r1, lsr #19]
        b       9b
.ifc \dst, r0
7:      adr     r3, 9b
        b       .Lread_any
.else
7:      adr     r3, 6f
        b       .Lread_any
6:      mov     \dst, r0
        b       9b
.endif
.endm

/* src to the byte at r0, and clk clocks: RAM here, the rest by
   .Lwrite_any */
.macro WR_MEM_NEXT src, clk
        cmp     r0, #0x800
        strlob  \src, [rram, r0]
        bhs     8f
9:      NEXT    \clk
8:      mov     r1, \src
        adr     r3, 9b
        b       .Lwrite_any
.endm

/*-------------------------------------------------------------------*/
/*  What the instructions do                                          */
/*-------------------------------------------------------------------*/

/* On the operand in r0 ( LD: already in the register ) */
.macro LDA_
        mov     rnz, ra
.endm

.macro LDX_
        mov     rnz, rx
.endm

.macro LDY_
        mov     rnz, ry
.endm

.macro ORA_
        orr     ra, ra, r0
        mov     rnz, ra
.endm

.macro AND_
        and     ra, ra, r0
        mov     rnz, ra
.endm

.macro EOR_
        eor     ra, ra, r0
        mov     rnz, ra
.endm

/* A, the operand and the carry are added in the top byte, where the ARM
   flags come out as the 6502's: with the carry set the operand has ones
   below it, which pass the carry up ( the decimal flag is not looked at ) */
.macro ADC_
        movs    r1, rcyc, lsr #1
        subcs   r0, r0, #0x100
        mov     r1, ra, lsl #24
        adcs    r1, r1, r0, ror #8
        bic     rcyc, rcyc, #(FLAG_C | FLAG_V)
        orrcs   rcyc, rcyc, #FLAG_C
        orrvs   rcyc, rcyc, #FLAG_V
        mov     ra, r1, lsr #24
        mov     rnz, ra
.endm

.macro SBC_
        movs    r1, rcyc, lsr #1
        mov     r1, ra, lsl #24
        sbcs    r1, r1, r0, lsl #24
        bic     rcyc, rcyc, #(FLAG_C | FLAG_V)
        orrcs   rcyc, rcyc, #FLAG_C
        orrvs   rcyc, rcyc, #FLAG_V
        mov     ra, r1, lsr #24
        mov     rnz, ra
.endm

.macro CMP_
        subs    rnz, ra, r0
        and     rnz, rnz, #0xff
        PUTC
.endm

.macro CPX_
        subs    rnz, rx, r0
        and     rnz, rnz, #0xff
        PUTC
.endm

.macro CPY_
        subs    rnz, ry, r0
        and     rnz, rnz, #0xff
        PUTC
.endm

/* V from bit 6, N from bit 7, Z from the operand and A */
.macro BIT_
        and     r1, r0, #FLAG_V
        bic     rcyc, rcyc, #FLAG_V
        orr     rcyc, rcyc, r1
        and     r1, r0, #0x80
        and     rnz, r0, ra
        orr     rnz, rnz, r1, lsl #1
.endm

/* Read, change, write: on reg ( r2 destroyed; r0 is the address ) */
.macro ASL_ reg
        mov     \reg, \reg, lsl #1
        bic     rcyc, rcyc, #FLAG_C
        orr     rcyc, rcyc, \reg, lsr #8
        and     \reg, \reg, #0xff
        mov     rnz, \reg
.endm

.macro LSR_ reg
        movs    \reg, \reg, lsr #1
        PUTC
        mov     rnz, \reg
.endm

.macro ROL_ reg
        and     r2, rcyc, #FLAG_C
        orr     \reg, r2, \reg, lsl #1
        bic     rcyc, rcyc, #FLAG_C
        orr     rcyc, rcyc, \reg, lsr #8
        and     \reg, \reg, #0xff
        mov     rnz, \reg
.endm

.macro ROR_ reg
        and     r2, rcyc, #FLAG_C
        orr     \reg, \reg, r2, lsl #8
        movs    \reg, \reg, lsr #1
        PUTC
        mov     rnz, \reg
.endm

.macro INC_ reg
        add     \reg, \reg, #1
        and     \reg, \reg, #0xff
        mov     rnz, \reg
.endm

.macro DEC_ reg
        sub     \reg, \reg, #1
        and     \reg, \reg, #0xff
        mov     rnz, \reg
.endm

/*-------------------------------------------------------------------*/
/*  The handlers by kind                                              */
/*-------------------------------------------------------------------*/

/* An operand read into dst, then op */
.macro RDOP_IMM code, op, clk, dst=r0
        OP      \code
        ldrb    \dst, [rpc], #1
        \op
        NEXT    \clk
.endm

.macro RDOP_ZP code, ea, op, clk, dst=r0
        OP      \code
        \ea
        ldrb    \dst, [rram, r0]
        \op
        NEXT    \clk
.endm

.macro RDOP_MEM code, ea, op, clk, dst=r0
        OP      \code
        \ea
        RD_MEM  \dst
        \op
        NEXT    \clk
        RD_FAR  \dst
.endm

/* ORA, AND, EOR, ADC, LDA, CMP and SBC, by the opcodes of their eight
   ways to address */
.macro ALU op, dst, c_ix, c_zp, c_imm, c_abs, c_iy, c_zpx, c_absy, c_absx
        RDOP_MEM \c_ix, EA_IX, \op, 6, \dst
        RDOP_ZP  \c_zp, EA_ZP, \op, 3, \dst
        RDOP_IMM \c_imm, \op, 2, \dst
        RDOP_MEM \c_abs, EA_ABS, \op, 4, \dst
        RDOP_MEM \c_iy, EA_IY_R, \op, 5, \dst
        RDOP_ZP  \c_zpx, EA_ZPX, \op, 4, \dst
        RDOP_MEM \c_absy, EA_ABSY_R, \op, 4, \dst
        RDOP_MEM \c_absx, EA_ABSX_R, \op, 4, \dst
.endm

/* A register stored */
.macro STOP_ZP code, ea, src, clk
        OP      \code
        \ea
        strb    \src, [rram, r0]
        NEXT    \clk
.endm

.macro STOP_MEM code, ea, src, clk
        OP      \code
        \ea
        WR_MEM_NEXT \src, \clk
.endm

/* Read, change, write */
.macro RMW_ACC code, op
        OP      \code
        \op     ra
        NEXT    2
.endm

.macro RMW_ZP code, ea, op, clk
        OP      \code
        \ea
        ldrb    r1, [rram, r0]
        \op     r1
        strb    r1, [rram, r0]
        NEXT    \clk
.endm

.macro RMW_MEM code, ea, op, clk
        OP      \code
        \ea
        cmp     r0, #0x800
        bhs     8f
        ldrb    r1, [rram, r0]
        \op     r1
        strb    r1, [rram, r0]
        NEXT    \clk
8:      str     r0, [sp, #F_TMP]
        adr     r3, 7f
        b       .Lread_any
7:      mov     r1, r0
        \op     r1
        ldr     r0, [sp, #F_TMP]
        adr     r3, 6f
        b       .Lwrite_any
6:      NEXT    \clk
.endm

/* ASL, ROL, LSR, ROR, DEC and INC, by the opcodes of their ways to
   address */
.macro RMW op, c_zp, c_abs, c_zpx, c_absx
        RMW_ZP  \c_zp, EA_ZP, \op, 5
        RMW_MEM \c_abs, EA_ABS, \op, 6
        RMW_ZP  \c_zpx, EA_ZPX, \op, 6
        RMW_MEM \c_absx, EA_ABSX, \op, 7
.endm

/* A branch: test sets the ARM flags, skip is the ARM condition on which
   the 6502 branch is not taken. Taken: 3 clocks, 4 when the target less
   one is not in the page of the operand's own address ( as K6502.cpp
   counts ). The address's low byte less 128 is put in the top byte of r1
   ( rpc is one past the operand, rlast at an address ending in FD: 4 and
   128 off ), so that adding the offset there overflows when the page is
   left. */
.macro BRANCH code, skip, test:vararg
        OP      \code
        \test
        b\skip  .Lbranch_skip
        ldrsb   r0, [rpc], #1
        sub     r1, rpc, rlast
        mov     r1, r1, lsl #24
        sub     r1, r1, #0x84000000
        adds    r1, r1, r0, lsl #24
        add     rpc, rpc, r0
        bvs     .Lbranch_cross
        NEXT    3
.endm

/*===================================================================*/
/*                                                                   */
/*  K6502_Step() :                                                   */
/*          Only the specified number of the clocks execute Op.      */
/*                                                                   */
/*===================================================================*/

        .global _Z10K6502_Stept
        .type   _Z10K6502_Stept, %function
_Z10K6502_Stept:
        push    {r4-r11, lr}
        ldr     r12, =K6502_regs
        sub     sp, sp, #FRAME
        mov     r0, r0, lsl #16
        ldmia   r12, {r1, r2, r3}       @ PC, clocks | A, X, Y, S | F, NMI_State, NMI_Wiring, IRQ_State
        mov     r0, r0, lsr #16
        ldr     rram, =RAM
        sub     rcyc, r0, r1, lsr #16   @ the clocks left to run
        sub     r0, r0, #1
        str     r0, [sp, #F_CLOCKS]
        sub     rcyc, rcyc, #1
        and     r0, r3, #FLAGS_F
        orr     rcyc, r0, rcyc, lsl #8
        and     rnz, r3, #FLAG_N
        mov     rnz, rnz, lsl #1
        tst     r3, #FLAG_Z
        orreq   rnz, rnz, #1
        and     ra, r2, #0xff
        mov     rx, r2, lsr #8
        and     rx, rx, #0xff
        mov     ry, r2, lsr #16
        and     ry, ry, #0xff
        and     rs, r2, #S_MASK         @ no window
        mov     rpc, r1, lsl #16        @ the pointer is the address itself until
        mov     rpc, rpc, lsr #16       @ the first instruction is looked up
        mov     r0, #0
        str     r0, [sp, #F_OFF]
        ldr     rtab, =K6502_optable

        @ Dispose of it if there is an interrupt requirement
        ldrb    r0, [r12, #R_IRQ_WIRING]
        eor     r1, r3, r3, lsr #8
        tst     r1, #0xff00             @ NMI_State != NMI_Wiring
        bne     .Lentry_nmi
        cmp     r0, r3, lsr #24         @ IRQ_State != IRQ_Wiring
        bne     .Lentry_irq

/* The clocks used up, or the next instruction not in the window */
        PART    seq_out
        cmp     rcyc, #0
        blt     .Lexit

/* The instruction at rpc is looked up: in a ROM bank here ( if it is not
   in its last two bytes ) */
        PART    remap
        ldr     r1, [sp, #F_OFF]
        sub     r0, rpc, r1
        mov     r0, r0, lsl #16
        mov     r0, r0, lsr #16
        tst     r0, #0x8000
        beq     .Lremap_far
        ldr     r2, =ROMBANK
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
        ldr     pc, [rtab, r0, lsl #2]

        PART    remap_far
        add     r1, sp, #F_LO
        bl      K6502_AsmMap            @ r0: the address
        mov     rpc, r0
        ldr     rlast, [sp, #F_LAST]
        ldr     r1, [sp, #F_LEN]
        ldr     rtab, =K6502_optable
        and     rs, rs, #S_MASK
        orr     rs, rs, r1
        ldrb    r0, [rpc], #1
        ldr     pc, [rtab, r0, lsl #2]

/* The registers back, and the clocks run too many */
        PART    exit
        ldr     r1, [sp, #F_OFF]
        ldr     r12, =K6502_regs
        sub     r0, rpc, r1
        mov     r0, r0, lsl #16
        mvn     r1, rcyc, asr #8        @ - clocks left
        mov     r0, r0, lsr #16
        orr     r0, r0, r1, lsl #16
        orr     r1, ra, rx, lsl #8
        orr     r1, r1, ry, lsl #16
        and     r2, rs, #S_MASK
        orr     r1, r1, r2
        GETF    r2
        stmia   r12, {r0, r1}
        strb    r2, [r12, #R_F]
        add     sp, sp, #FRAME
        pop     {r4-r11, pc}

        PART    entry_nmi
        ldrb    r0, [r12, #R_NMI_WIRING]
        mov     r2, #VEC_NMI
        strb    r0, [r12, #R_NMI_STATE]
        sub     rcyc, rcyc, #(7 << 8)
        b       .Linterrupt

        PART    entry_irq
        tst     rcyc, #FLAG_I           @ only if the I flag is clear
        bne     .Lseq_out
        strb    r0, [r12, #R_IRQ_STATE]
        mov     r2, #VEC_IRQ
        sub     rcyc, rcyc, #(7 << 8)

/* An interrupt: to the vector with the address and the flags on the
   stack. r2: the vector ( VEC_ ). The clocks are the caller's. */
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
        ldr     r1, =ROMBANK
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
        rsb     r1, rpc, rlast          @ in the window, as NEXT_JUMP
        mov     r2, rs, lsl #8
        cmp     r2, r1, lsl #8
        ldrhib  r0, [rpc], #1
        ldrhi   pc, [rtab, r0, lsl #2]
        b       .Lremap

/* A branch not taken */
        PART    branch_skip
        add     rpc, rpc, #1
        NEXT    2

/* A branch taken out of its page: the target may be outside the window */
        PART    branch_cross
        NEXT_JUMP 4

/* A jump to itself ( waiting for an interrupt ): all the jumps left.
   nLeft -= ( ( nLeft + 2 ) / 3 ) * 3 leaves ( clocks left - 1 ) % 3 - 3
   in rcyc's clocks. */
        PART    jmp_self
        sub     rcyc, rcyc, #(3 << 8)
        movs    r0, rcyc, asr #8
        bmi     .Lexit
        ldr     r1, =0xaaaaaaab
        umull   r2, r3, r0, r1
        mov     r3, r3, lsr #1          @ / 3
        add     r3, r3, r3, lsl #1
        sub     r0, r0, r3
        sub     r0, r0, #3
        and     r1, rcyc, #0xff
        orr     rcyc, r1, r0, lsl #8
        b       .Lexit

/*-------------------------------------------------------------------*/
/*  Memory that is not RAM below $0800                                */
/*-------------------------------------------------------------------*/

/* The byte at r0 ( bit 16 may be set ) into r0, then to r3. r1, r2
   destroyed. As RD() in K6502.cpp: the RAM's mirrors, the ROM banks and
   the cartridge RAM here, the registers by K6502_Read() with the clock
   set; after one at $4000-$5FFF the window is checked. */
        PART    read_any
        mov     r0, r0, lsl #16
        mov     r0, r0, lsr #16
        tst     r0, #0x8000
        bne     2f
        cmp     r0, #0x2000
        biclo   r0, r0, #0x1800
        ldrlob  r0, [rram, r0]
        bxlo    r3
        cmp     r0, #0x6000
        bhs     1f
        str     r3, [sp, #F_RET]
        ldr     r1, [sp, #F_CLOCKS]
        str     r0, [sp, #F_TMP2]
        sub     r1, r1, rcyc, asr #8    @ the clocks run so far
        bl      K6502_AsmRead
        ldr     r1, [sp, #F_TMP2]
        ldr     rlast, [sp, #F_LAST]
        ldr     rtab, =K6502_optable
        cmp     r1, #0x4000
        ldrlo   pc, [sp, #F_RET]
        b       .Lrevalidate
1:      ldr     r1, =ROM_SRAM           @ ( ROM_SRAM ? SRAM : SRAMBANK )[ r0 & 0x1fff ]
        ldr     r2, =SRAMBANK
        ldrb    r1, [r1]
        ldr     r2, [r2]
        cmp     r1, #0
        ldrne   r2, =SRAM
        mov     r0, r0, lsl #19
        ldrb    r0, [r2, r0, lsr #19]
        bx      r3
2:      ldr     r2, =ROMBANK
        and     r1, r0, #0x6000
        ldr     r2, [r2, r1, lsr #11]
        mov     r0, r0, lsl #19
        ldrb    r0, [r2, r0, lsr #19]
        bx      r3

/* r1 to the byte at r0 ( bit 16 may be set ), then to r3. r0-r2
   destroyed. As WR() in K6502.cpp: the RAM's mirrors and the battery RAM
   here, the rest by K6502_Write() with the clock set, and then the window
   is checked. */
        PART    write_any
        mov     r0, r0, lsl #16
        mov     r0, r0, lsr #16
        cmp     r0, #0x2000
        biclo   r0, r0, #0x1800
        strlob  r1, [rram, r0]
        bxlo    r3
        and     r2, r0, #0xe000
        cmp     r2, #0x6000
        bne     1f
        ldr     r2, =ROM_SRAM
        ldrb    r2, [r2]
        cmp     r2, #0
        beq     1f
        ldr     r2, =SRAM
        mov     r0, r0, lsl #19
        mov     r0, r0, lsr #19
        strb    r1, [r2, r0]
        bx      r3
1:      str     r3, [sp, #F_RET]
        ldr     r2, [sp, #F_CLOCKS]
        sub     r2, r2, rcyc, asr #8    @ the clocks run so far
        bl      K6502_AsmWrite
        ldr     rlast, [sp, #F_LAST]
        ldr     rtab, =K6502_optable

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

        .ltorg

/*-------------------------------------------------------------------*/
/*  The instructions                                                  */
/*-------------------------------------------------------------------*/

        OP      00                      @ BRK
        ldr     r1, [sp, #F_OFF]
        sub     r0, rpc, r1
        add     r0, r0, #1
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
        RMW     ASL_, 06, 0E, 16, 1E
        RMW_ACC 0A, ASL_

        OP      08                      @ PHP
        orr     rcyc, rcyc, #FLAG_B
        GETF    r0
        SPUSH   r0
        NEXT    3

        BRANCH  10, ne, tst rnz, #0x180                 @ BPL

        OP      18                      @ CLC
        bic     rcyc, rcyc, #FLAG_C
        NEXT    2

        .ltorg

        OP      20                      @ JSR Abs
        ldrb    r0, [rpc], #1
        ldrb    r1, [rpc]
        ldr     r2, [sp, #F_OFF]
        orr     r0, r0, r1, lsl #8
        sub     r1, rpc, r2             @ the address of the operand's second byte
        add     rpc, r2, r0
        mov     r2, r1, lsr #8
        SPUSH   r2
        SPUSH   r1
        NEXT_JUMP 6

        ALU     AND_, r0, 21, 25, 29, 2D, 31, 35, 39, 3D
        RMW     ROL_, 26, 2E, 36, 3E
        RMW_ACC 2A, ROL_
        RDOP_ZP  24, EA_ZP, BIT_, 3
        RDOP_MEM 2C, EA_ABS, BIT_, 4

        OP      28                      @ PLP
        SPULL   r0
        orr     r0, r0, #FLAG_R
        PUTF    r0
        NEXT    4

        BRANCH  30, eq, tst rnz, #0x180                 @ BMI

        OP      38                      @ SEC
        orr     rcyc, rcyc, #FLAG_C
        NEXT    2

        .ltorg

        OP      40                      @ RTI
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
        RMW     LSR_, 46, 4E, 56, 5E
        RMW_ACC 4A, LSR_

        OP      48                      @ PHA
        SPUSH   ra
        NEXT    3

        OP      4C                      @ JMP Abs
        ldrb    r0, [rpc]
        ldrb    r1, [rpc, #1]
        ldr     r2, [sp, #F_OFF]
        sub     r3, rpc, #1             @ this instruction
        orr     r0, r0, r1, lsl #8
        add     rpc, r2, r0
        cmp     rpc, r3
        beq     .Ljmp_self
        NEXT_JUMP 3

        BRANCH  50, ne, tst rcyc, #FLAG_V               @ BVC

        OP      58                      @ CLI
        tst     rcyc, #FLAG_I
        bic     rcyc, rcyc, #FLAG_I
        bne     1f
        NEXT    2
1:      ldr     r2, =K6502_regs         @ I was set: an IRQ that waited comes now
        ldrb    r0, [r2, #R_IRQ_STATE]
        ldrb    r1, [r2, #R_IRQ_WIRING]
        cmp     r0, r1
        beq     2f
        strb    r1, [r2, #R_IRQ_STATE]
        sub     rcyc, rcyc, #(9 << 8)
        mov     r2, #VEC_IRQ
        b       .Linterrupt
2:      NEXT    2

        .ltorg

        OP      60                      @ RTS
        SPULL   r0
        SPULL   r1
        ldr     r2, [sp, #F_OFF]
        orr     r0, r0, r1, lsl #8
        add     r0, r0, #1              @ over the top: not in a window, and looked up from its low 16 bits
        add     rpc, r2, r0
        NEXT_JUMP 6

        ALU     ADC_, r0, 61, 65, 69, 6D, 71, 75, 79, 7D
        RMW     ROR_, 66, 6E, 76, 7E
        RMW_ACC 6A, ROR_

        OP      68                      @ PLA
        SPULL   ra
        mov     rnz, ra
        NEXT    4

        OP      6C                      @ JMP (Abs): the high byte from the same page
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
        NEXT    2

        .ltorg

        STOP_MEM 81, EA_IX, ra, 6       @ STA
        STOP_ZP  85, EA_ZP, ra, 3
        STOP_MEM 8D, EA_ABS, ra, 4
        STOP_MEM 91, EA_IY, ra, 6
        STOP_ZP  95, EA_ZPX, ra, 4
        STOP_MEM 99, EA_ABSY, ra, 5
        STOP_MEM 9D, EA_ABSX, ra, 5
        STOP_ZP  84, EA_ZP, ry, 3       @ STY
        STOP_MEM 8C, EA_ABS, ry, 4
        STOP_ZP  94, EA_ZPX, ry, 4
        STOP_ZP  86, EA_ZP, rx, 3       @ STX
        STOP_MEM 8E, EA_ABS, rx, 4
        STOP_ZP  96, EA_ZPY, rx, 4

        OP      88                      @ DEY
        DEC_    ry
        NEXT    2

        OP      8A                      @ TXA
        mov     ra, rx
        mov     rnz, rx
        NEXT    2

        BRANCH  90, ne, tst rcyc, #FLAG_C               @ BCC

        OP      98                      @ TYA
        mov     ra, ry
        mov     rnz, ry
        NEXT    2

        OP      9A                      @ TXS
        bic     rs, rs, #S_MASK
        orr     rs, rs, rx, lsl #24
        NEXT    2

        .ltorg

        ALU     LDA_, ra, A1, A5, A9, AD, B1, B5, B9, BD
        RDOP_IMM A0, LDY_, 2, ry        @ LDY
        RDOP_ZP  A4, EA_ZP, LDY_, 3, ry
        RDOP_MEM AC, EA_ABS, LDY_, 4, ry
        RDOP_ZP  B4, EA_ZPX, LDY_, 4, ry
        RDOP_MEM BC, EA_ABSX_R, LDY_, 4, ry
        RDOP_IMM A2, LDX_, 2, rx        @ LDX
        RDOP_ZP  A6, EA_ZP, LDX_, 3, rx
        RDOP_MEM AE, EA_ABS, LDX_, 4, rx
        RDOP_ZP  B6, EA_ZPY, LDX_, 4, rx
        RDOP_MEM BE, EA_ABSY_R, LDX_, 4, rx

        OP      A8                      @ TAY
        mov     ry, ra
        mov     rnz, ra
        NEXT    2

        OP      AA                      @ TAX
        mov     rx, ra
        mov     rnz, ra
        NEXT    2

        BRANCH  B0, eq, tst rcyc, #FLAG_C               @ BCS

        OP      B8                      @ CLV
        bic     rcyc, rcyc, #FLAG_V
        NEXT    2

        OP      BA                      @ TSX
        mov     rx, rs, lsr #24
        mov     rnz, rx
        NEXT    2

        .ltorg

        ALU     CMP_, r0, C1, C5, C9, CD, D1, D5, D9, DD
        RMW     DEC_, C6, CE, D6, DE
        RDOP_IMM C0, CPY_, 2            @ CPY
        RDOP_ZP  C4, EA_ZP, CPY_, 3
        RDOP_MEM CC, EA_ABS, CPY_, 4

        OP      C8                      @ INY
        INC_    ry
        NEXT    2

        OP      CA                      @ DEX
        DEC_    rx
        NEXT    2

        BRANCH  D0, eq, tst rnz, #0xff                  @ BNE

        OP      D8                      @ CLD
        bic     rcyc, rcyc, #FLAG_D
        NEXT    2

        .ltorg

        ALU     SBC_, r0, E1, E5, E9, ED, F1, F5, F9, FD
        RMW     INC_, E6, EE, F6, FE
        RDOP_IMM E0, CPX_, 2            @ CPX
        RDOP_ZP  E4, EA_ZP, CPX_, 3
        RDOP_MEM EC, EA_ABS, CPX_, 4

        OP      E8                      @ INX
        INC_    rx
        NEXT    2

        BRANCH  F0, ne, tst rnz, #0xff                  @ BEQ

        OP      F8                      @ SED
        orr     rcyc, rcyc, #FLAG_D
        NEXT    2

        /* The instructions that do nothing: NOP and the unlisted ones of
           one, two and three bytes. Any other opcode is two clocks too. */
        OP      EA                      @ NOP
        OP      1A
        OP      3A
        OP      5A
        OP      7A
        OP      DA
        OP      FA
.Lop_unknown:
        NEXT    2

        OP      80                      @ DOP: an operand byte skipped
        OP      82
        OP      89
        OP      C2
        OP      E2
        add     rpc, rpc, #1
        NEXT    2

        OP      04
        OP      44
        OP      64
        add     rpc, rpc, #1
        NEXT    3

        OP      14
        OP      34
        OP      54
        OP      74
        OP      D4
        OP      F4
        add     rpc, rpc, #1
        NEXT    4

        OP      0C                      @ TOP: two skipped
        OP      1C
        OP      3C
        OP      5C
        OP      7C
        OP      DC
        OP      FC
        add     rpc, rpc, #2
        NEXT    4

        .ltorg

/*-------------------------------------------------------------------*/
/*  The handler of every opcode                                       */
/*-------------------------------------------------------------------*/

.macro OPENTRY code
.ifdef .Lop_\code
        .word   .Lop_\code
.else
        .word   .Lop_unknown
.endif
.endm

        .balign 4
K6502_optable:
.irp hi, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, A, B, C, D, E, F
.irp lo, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, A, B, C, D, E, F
        OPENTRY \hi\lo
.endr
.endr

        .size   _Z10K6502_Stept, . - _Z10K6502_Stept
