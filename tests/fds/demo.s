; tests/fds/demo.s: the program of the Disk System test disk (tests/fds/mkdisk.py makes the disk from it).
; It does what a disk game does, through the BIOS: loads files by their IDs, asks what is on the disk, keeps
; a count of its runs in a file it writes and reads back, takes interrupts from the adapter's timer, asks
; for the disk's other side and loads from it. What came of each step is on the screen at the end, which
; then stands still: the same picture whichever BIOS ran it. START goes on to moving sprites over a
; scrolling screen with sound from the Disk System's channel, for the speed table and the state test.

LoadFiles     = $E1F8
WriteFile     = $E239
GetDiskInfo   = $E32A
VINTWait      = $E1B2
VRAMStruct    = $E7BB
WriteVRAMBuf  = $E86A
PrepareString = $E8D2
ReadPads      = $E9EB
VRAMFill      = $EA84
MemFill       = $EAD2
SetScroll     = $EAEA
SpriteDMA     = $E9C8
Random        = $E9B1
EnPFObj       = $E16B
DisPFObj      = $E161

; the program's own memory
at_hi     = $10                 ; where hexout writes: picture memory address
at_lo     = $11
err       = $20
count     = $21
expect    = $24
irqs      = $30
wait      = $31
frame     = $32
note      = $33
seed      = $38                 ; two bytes
spr_x     = $40                 ; eight each
spr_dx    = $48
spr_y     = $50
spr_dy    = $58
line      = $0400               ; a picture memory structure made at run time
info      = $0500               ; GetDiskInfo's answer
save      = $6F00               ; the save file's 16 bytes: the first is the number of runs
SAVE_FILE = 6                   ; the save file's number: behind the six the disk is made with

        .org $6000
reset:  SEI
        LDX #$FF
        TXS
        LDA #$00
        STA $2000
        STA $FF
        STA $2001
        STA $FE
        STA $FD
        STA $FC

        ; all of the screen spaces, no sprite on it
        LDA #$20
        LDX #$20
        LDY #$00
        JSR VRAMFill
        LDA #$28
        LDX #$20
        LDY #$00
        JSR VRAMFill
        LDA #$F8
        LDX #$02
        LDY #$02
        JSR MemFill
        JSR VRAMStruct
        .dw colours
        JSR VRAMStruct
        .dw titles

        ; a file by its ID: text, which is a picture memory structure itself
        JSR LoadFiles
        .dw disk_a
        .dw list_text
        STA err
        STY count
        LDA #$20
        STA at_hi
        LDA #$8E
        STA at_lo
        JSR errcount
        LDA err
        BNE .notext
        JSR VRAMStruct
        .dw $7000
.notext:

        ; what the disk says of itself: the number of its files
        JSR GetDiskInfo
        .dw info
        STA err
        LDA info+10
        STA count
        LDA #$20
        STA at_hi
        LDA #$EE
        STA at_lo
        JSR errcount

        ; the save file: how often this disk has run; one more, written and read back
        LDA #$00
        STA save
        JSR LoadFiles
        .dw disk_a
        .dw list_save
        LDA #$21
        STA at_hi
        LDA #$2E
        STA at_lo
        LDA save
        JSR hexout
        INC save
        LDA save
        STA expect
        LDA #SAVE_FILE
        JSR WriteFile
        .dw disk_a
        .dw save_header
        STA err
        LDA #$21
        STA at_hi
        LDA #$6E
        STA at_lo
        LDA err
        JSR hexout
        LDA #$00
        STA save
        JSR LoadFiles
        .dw disk_a
        .dw list_save
        STA err
        STY count
        LDA #$21
        STA at_hi
        LDA #$AE
        STA at_lo
        JSR errcount
        LDA save
        CMP expect
        BNE .nosave
        JSR VRAMStruct
        .dw text_ok
.nosave:

        ; the adapter's timer: an interrupt every 21000 clocks for ten pictures
        LDA #$C0
        STA $0101               ; interrupts are the game's
        LDA #$00
        STA irqs
        LDA #10
        STA wait
        JSR VINTWait
        LDA #$08
        STA $4020
        LDA #$52
        STA $4021
        LDA #$03
        STA $4022
        CLI
.timer: JSR VINTWait
        CLI                     ; ( the BIOS comes back from its NMI with interrupts off )
        DEC wait
        BNE .timer
        SEI
        LDA #$00
        STA $4022
        LDA #$21
        STA at_hi
        LDA #$EE
        STA at_lo
        LDA irqs
        JSR hexout

        ; the other side: asked for until it is in the drive, the screen on meanwhile
        JSR VRAMStruct
        .dw text_side_b
        JSR SetScroll
        JSR EnPFObj
.side:  JSR LoadFiles
        .dw disk_b
        .dw list_b
        BEQ .sided
        LDA #30
        STA wait
.sidew: JSR VINTWait
        DEC wait
        BNE .sidew
        JMP .side
.sided: STA err
        STY count
        JSR VINTWait
        JSR DisPFObj
        LDA #$22
        STA at_hi
        LDA #$2E
        STA at_lo
        JSR errcount
        JSR VRAMStruct
        .dw $7100
        JSR VRAMStruct
        .dw text_done

        ; the screen stands until START
        JSR SetScroll
        JSR EnPFObj
.still: JSR VINTWait
        JSR ReadPads
        LDA $F5
        AND #$10
        BEQ .still

        ; sprites that fly about over the scrolling screen, a count of the pictures, notes
        LDX #7
.init:  LDA starts,X
        STA spr_x,X
        ASL A
        STA spr_y,X
        LDA #$01
        STA spr_dx,X
        STA spr_dy,X
        DEX
        BPL .init
        LDA #$A5
        STA seed
        STA seed+1
        LDA #$00
        STA frame
        STA note
        JSR sound_on

.anim:  JSR VINTWait
        JSR SpriteDMA
        JSR WriteVRAMBuf
        INC $FD
        JSR SetScroll
        JSR ReadPads
        LDX #seed
        LDY #$02
        JSR Random

        LDX #7
.move:  LDA spr_x,X
        CLC
        ADC spr_dx,X
        STA spr_x,X
        CMP #$08
        BCC .turnx
        CMP #$F0
        BCC .movey
.turnx: LDA #$00
        SEC
        SBC spr_dx,X
        STA spr_dx,X
.movey: LDA spr_y,X
        CLC
        ADC spr_dy,X
        STA spr_y,X
        CMP #$10
        BCC .turny
        CMP #$D8
        BCC .put
.turny: LDA #$00
        SEC
        SBC spr_dy,X
        STA spr_dy,X
.put:   TXA
        ASL A
        ASL A
        TAY
        LDA spr_y,X
        STA $0200,Y
        TXA
        CLC
        ADC #$41                ; the letters A to H
        STA $0201,Y
        TXA
        AND #$03
        STA $0202,Y
        LDA spr_x,X
        STA $0203,Y
        DEX
        BPL .move

        ; the count of pictures, as two hex digits, for the next picture's end
        INC frame
        LDA frame
        JSR hexdigits
        LDA #$20
        LDX #$58
        LDY #$02
        JSR PrepareString
        .dw line+3

        ; a new note every 16 pictures
        LDA frame
        AND #$0F
        BEQ .newnote
        JMP .anim
.newnote:
        INC note
        LDA note
        AND #$07
        TAX
        LDA notes,X
        STA $4082
        STA $4002
        LDA #$02
        STA $4083
        STA $4003
        JMP .anim

; the game's interrupts: the timer's is counted and taken back; no NMI of its own
irq:    PHA
        INC irqs
        LDA $4030
        PLA
nmi:    RTI

; err and count as "EE CC" at at_hi/at_lo
errcount:
        LDA err
        JSR hexout
        LDA at_lo
        CLC
        ADC #$03
        STA at_lo
        LDA count
        JSR hexout
        RTS

; A as two hex digits to the screen at at_hi/at_lo ( the screen is off )
hexout: JSR hexdigits
        LDA at_hi
        STA line
        LDA at_lo
        STA line+1
        LDA #$02
        STA line+2
        LDA #$FF
        STA line+5
        JSR VRAMStruct
        .dw line
        RTS

; A as two hex digits at line+3
hexdigits:
        PHA
        LSR A
        LSR A
        LSR A
        LSR A
        TAX
        LDA digits,X
        STA line+3
        PLA
        AND #$0F
        TAX
        LDA digits,X
        STA line+4
        RTS

; the Disk System's sound channel: a triangle in its wave memory, the volume fixed, no modulation; and the
; first square channel an octave apart
sound_on:
        LDA #$80
        STA $4089               ; the wave memory can be written
        LDX #$00
.wave:  TXA
        CPX #$20
        BCC .up
        EOR #$3F
.up:    STA $4040,X
        INX
        CPX #$40
        BNE .wave
        LDA #$00
        STA $4089
        LDA #$A0
        STA $4080               ; volume 32, fixed
        LDA #$80
        STA $4084
        STA $4087               ; no modulation
        LDA #$E8
        STA $408A
        LDA #$01
        STA $4015
        LDA #$B4
        STA $4000
        LDA #$00
        STA $4001
        RTS

digits: .db "0123456789ABCDEF"
starts: .db $20, $38, $50, $68, $28, $40, $58, $70
notes:  .db $80, $A0, $C0, $E0, $FF, $E0, $C0, $A0

; picture memory structures: address high, low, count, bytes; $FF ends
colours:
        .db $3F, $00, $10
        .db $0F, $30, $10, $00,  $0F, $30, $10, $00,  $0F, $30, $10, $00,  $0F, $30, $10, $00
        .db $3F, $10, $10
        .db $0F, $16, $27, $30,  $0F, $1A, $2A, $30,  $0F, $12, $22, $30,  $0F, $14, $24, $30
        .db $FF
titles: .db $20, $42, 19, "NESNSPIRE DISK TEST"
        .db $20, $82, 10, "LOAD BY ID"
        .db $20, $E2, 9,  "DISK INFO"
        .db $21, $22, 11, "RUNS SO FAR"
        .db $21, $62, 5,  "WRITE"
        .db $21, $A2, 9,  "READ BACK"
        .db $21, $E2, 10, "TIMER IRQS"
        .db $22, $22, 6,  "SIDE B"
        .db $FF
text_ok:
        .db $21, $B4, 2, "OK", $FF
text_side_b:
        .db $22, $A2, 13, "PUT IN SIDE B", $FF
text_done:
        .db $22, $A2, 13, "PRESS START  ", $FF

; which disk: the maker, the game's name, its version, the side, the disk, two more; $FF: any
disk_a: .db $00, "NDT ", $00, $00, $00, $00, $00
disk_b: .db $00, "NDT ", $00, $01, $00, $00, $00
list_text:
        .db $10, $FF
list_save:
        .db $40, $FF
list_b: .db $20, $FF
; the save file as WriteFile wants it: ID, name, where it loads, size, kind; where the bytes are, their kind
save_header:
        .db $40, "SAVE    "
        .dw save, 16
        .db $00
        .dw save
        .db $00
end:
