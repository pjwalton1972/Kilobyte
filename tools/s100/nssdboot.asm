; Our own boot PROM for North Star's single-density controller (MDS-A),
; E800h-E9FFh. The boot reads track 0 sector 4 of drive 1 to 2000h and starts
; it at 2004h, as North Star's did. DOS uses the PROM's disc routine at E91Eh:
; A = sectors, B = track, C = drive (1-3), D = sector, E = 1 to read (0 and 2+
; go on to DOS's own write and verify at 200Ah and 2007h once the sector is
; found), HL = the buffer. Z on success, else NZ with A = 1 (no data) or 2 (a
; checksum error); E is kept. 2000h-2002h hold each drive's track (59h: not
; known) and 2003h the last drive, as DOS expects. DOS also uses E9CEh (wait
; for the next sector; Z) and E9D0h (wait for D sectors).
        ORG 0E800h
BOOT:   LXI SP,2200h
        MVI A,59h
        STA 2000h
        STA 2001h
        STA 2002h
        STA 2003h
        LXI B,0001h      ; track 0, drive 1
        LXI D,0401h      ; sector 4, read
        LXI H,2000h
        MVI A,1
        CALL 0E91Eh
        JNZ BOOT
        LXI H,200Dh      ; DOS's console jumps: to ours
        CALL PATCH
        JMP 2004h
#CON
        ORG 0E91Eh
DISK:   PUSH PSW
        PUSH H
        PUSH D
        PUSH B
        MOV A,C          ; select the drive, motors on
        ORI 80h
        MOV L,A
        MVI H,0EBh
        MOV A,M
        MOV A,C
        STA 2003h
        DCR A            ; HL: the drive's track
        MOV L,A
        MVI H,20h
        MOV A,B
        SUB M
        MOV M,B
        JZ SEEKED
        MVI E,1Dh        ; in
        JP DIRSET
        CMA
        INR A
        MVI E,1Ch        ; out
DIRSET: MOV C,A          ; the steps
        MVI D,0EBh
        LDAX D           ; the direction
STEP:   MOV A,E
        CPI 1Ch
        JNZ STEP1
        LDA 0EB10h       ; going out, stop at track 0
        ANI 01h
        JNZ AT0
STEP1:  LDA 0EB09h       ; the step line up
        LDA 0EB08h       ; and down
        DCR C
        JNZ STEP
        JMP SEEKED
AT0:    MVI M,0          ; at track 0 sooner than thought: seek again from there
        POP B
        POP D
        POP H
        POP PSW
        JMP DISK
SEEKED: POP B
        POP D
        MOV B,D          ; B = the sector, C = what to do
        MOV C,E
        POP H
FIND:   LDA 0EB94h       ; reset the sector flag
FW:     LDA 0EBB0h       ; B status: wait for the flag
        ORA A
        JP FW
        ANI 0Fh
        CMP B
        JNZ FIND
        DCR C
        JM 200Ah         ; (DOS writes)
        JNZ 2007h        ; (DOS verifies)
BODY:   MVI D,70
BW:     LDA 0EB10h       ; A status: the sector's body
        ANI 04h
        JNZ RDS
        DCR D
        JNZ BW
        MVI A,1
ERR:    POP B
        ORA A
        RET
RDS:    MVI C,0          ; 256 bytes and their checksum
        MVI B,0
RL:     LDA 0EB40h
        MOV M,A
        XRA B
        RLC
        MOV B,A
        INX H
        DCR C
        JNZ RL
        LDA 0EB40h
        CMP B
        JZ RDOK
        MVI A,2
        JMP ERR
RDOK:   POP PSW
        DCR A
        RZ
        PUSH PSW
        CALL WAIT1       ; on to the next sector
        JMP BODY
        ORG 0E9CEh
WAIT1:  MVI D,1
WAITD:  LDA 0EB94h       ; reset the sector flag
WW:     LDA 0EB90h       ; and wait for it
        ORA A
        JP WW
        DCR D
        RZ
        JMP WAITD
        ORG 0E9FFh
        DB 0
