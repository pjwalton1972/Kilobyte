        ORG 0FF00h
        DI
        LXI SP,0FE00h
        XRA A
        OUT 08h          ; select drive 0, enabled
        MVI A,04h
        OUT 09h          ; load the head
SEEK:   IN 08h
        ANI 40h          ; track 0 (active low)
        JZ HOME
WMOV:   IN 08h
        ANI 02h          ; head may move (active low)
        JNZ WMOV
        MVI A,02h
        OUT 09h          ; step out
        JMP SEEK
HOME:   LXI D,0000h      ; load address
        MVI B,0          ; sector: the even ones, then the odd ones
NEXTS:  LXI H,0FE00h     ; buffer
        MVI C,134
WSEC:   IN 09h
        RAR
        JC WSEC          ; sector true (active low)
        ANI 1Fh
        CMP B
        JNZ WSEC
RD:     IN 08h
        ORA A
        JM RD            ; byte ready (active low)
        IN 0Ah
        MOV M,A
        INX H
        DCR C
        JNZ RD
        LXI H,0FE03h     ; the sector's 128 data bytes
        MVI C,128
CPY:    MOV A,M
        STAX D
        INX H
        INX D
        DCR C
        JNZ CPY
        MOV A,D
        CPI 5Ch          ; loaded up to 5C00h: start it
        JNC DONE
        INR B
        INR B
        MOV A,B
        CPI 32
        JC NEXTS
        MVI B,1
        JZ NEXTS
WMV2:   IN 08h
        ANI 02h
        JNZ WMV2
        MVI A,01h
        OUT 09h          ; step in
        MVI B,0
        JMP NEXTS
DONE:   MVI A,80h
        OUT 08h          ; deselect the drive
        JMP 0000h
