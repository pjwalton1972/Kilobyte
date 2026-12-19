; Console routines for North Star DOS on the Sol-20, through SOLOS: the boot
; points DOS's console jumps (its page + 0Dh, 10h, 13h, 16h) at these, so a
; DOS set up for any machine talks to this one.
COUT:   PUSH H           ; the character in B
        PUSH D
        PUSH B
        CALL 0C019h      ; SOLOS SOUT
        POP B
        POP D
        POP H
        MOV A,B          ; (DOS wants the character back)
        ANI 7Fh
        RET
CIN:    PUSH H           ; a key, in A
        PUSH D
        PUSH B
CI1:    CALL 0C01Fh      ; SOLOS SINP
        JZ CI1
        JMP CRET
CONTC:  PUSH H           ; Z if Control-C has been typed
        PUSH D
        PUSH B
        CALL 0C01Fh
        JNZ CC2
        MVI A,0FFh
CC2:    ANI 7Fh
        CPI 03h
        POP B
        POP D
        POP H
        RET
CRET:   POP B
        POP D
        POP H
        ANI 7Fh
TINIT:  RET
; PATCH: HL = DOS's page + 0Dh. If its four console jumps are there, point them here.
PATCH:  PUSH H
        MVI B,4
PCHK:   MOV A,M
        CPI 0C3h
        JNZ PNO
        INX H
        INX H
        INX H
        DCR B
        JNZ PCHK
        POP H
        INX H
        MVI M,COUT_LO
        INX H
        MVI M,COUT_HI
        INX H
        INX H
        MVI M,CIN_LO
        INX H
        MVI M,CIN_HI
        INX H
        INX H
        MVI M,TINIT_LO
        INX H
        MVI M,TINIT_HI
        INX H
        INX H
        MVI M,CONTC_LO
        INX H
        MVI M,CONTC_HI
        RET
PNO:    POP H
        RET
