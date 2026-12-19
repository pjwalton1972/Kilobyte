        ORG 0E800h
        LXI SP,1000h
        LDA 0EB15h       ; motors on
        LDA 0EA81h       ; drive 1 (the first), double density, step low
HOME:   LDA 0EB20h       ; B status: track 0?
        ANI 01h
        JNZ ONT0
        LDA 0EA91h       ; the step line up
        LDA 0EA81h       ; and down: a step out
        JMP HOME
ONT0:   LDA 0EB01h       ; reset the sector flag
WSEC:   LDA 0EB30h       ; C status: the sector flag and the sector
        MOV B,A
        ANI 80h
        JZ WSEC
        MOV A,B
        ANI 0Fh
        CPI 4
        JZ GOT
        LDA 0EB01h
        JMP WSEC
GOT:    LDA 0EB01h       ; reset the flag (and the byte count)
WBODY:  LDA 0EB10h       ; A status: the body of the sector
        ANI 01h
        JZ WBODY
        LDA 0EB10h       ; the density: 512 or 256 bytes
        ANI 20h
        LXI B,511
        JNZ DBL
        LXI B,255
DBL:    LDA 0EB40h       ; the first byte: the page it loads at
        MOV D,A
        MOV H,A
        MVI L,0
        MOV M,A
        INX H
RD:     LDA 0EB40h
        MOV M,A
        INX H
        DCX B
        MOV A,B
        ORA C
        JNZ RD
        MOV H,D          ; as North Star's PROM: 59h in bytes 0-2,
        MVI L,0          ; the boot drive's select bit in byte 3
        MVI M,59h
        INR L
        MVI M,59h
        INR L
        MVI M,59h
        INR L
        MVI M,01h
        MVI L,0Dh        ; DOS's console jumps: to ours
        PUSH H
        CALL PATCH
        POP H
        MVI L,0Ah
        LXI D,0EB40h     ; (as North Star's PROM leaves it: loaders find the card from D)
        PCHL
#CON
