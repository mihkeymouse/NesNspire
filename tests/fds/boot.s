; tests/fds/boot.s: the least a disk can do: started by the BIOS, it turns the screen blue.
        .org $6000
reset:  LDA #$00
        STA $2000
        STA $2001
        LDA $2002
        LDA #$3F
        STA $2006
        LDA #$00
        STA $2006
        LDA #$11                ; the background colour
        STA $2007
        LDA #$00
        STA $2006
        STA $2006
        LDA #$0A
        STA $2001
.here:  JMP .here
nmi:
irq:    RTI
end:
