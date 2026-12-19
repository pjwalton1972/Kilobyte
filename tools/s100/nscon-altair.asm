; Console routines for North Star DOS on an Altair or IMSAI, on the 88-2SIO
; at 10h: the boot points DOS's console jumps (its page + 0Dh, 10h, 13h, 16h)
; at these, so a DOS set up for any machine talks to this one.
COUT:   IN 10h           ; the character in B
        ANI 02h
        JZ COUT
        MOV A,B
        OUT 11h
        ANI 7Fh
        RET
CIN:    IN 10h           ; a key, in A
        RRC
        JNC CIN
        IN 11h
        ANI 7Fh
        RET
CONTC:  IN 10h           ; Z if Control-C has been typed
        RRC
        MVI A,0FFh
        JNC CC2
        IN 11h
        ANI 7Fh
CC2:    CPI 03h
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
