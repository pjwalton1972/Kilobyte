; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; A CP/M 2.2 BIOS for the Amstrad PCW8256 and PCW8512. (z80asm; mkdisc.py puts
; it on the disc.) The hardware is as John Elliott's and Jacob Nevins's PCW
; notes describe it.
;
; Memory, in 16K banks: CP/M has banks 4, 5, 6 and 3. Banks 1 and 2 are the
; screen's: the picture, its line table, the console's program and font, and a
; copy of the CCP and BDOS for warm starts; they come in at 4000h to BFFFh while
; a character is drawn. Banks from 8 up are drive M:.
;
; The disc: three system tracks. Sector 1 starts everything, the next 18 are
; bank 2 from 9C00h, and the 6 after those the BIOS at F200h.

ccp:    equ 0dc00h
bdos:   equ ccp+0806h
bios:   equ ccp+1600h
cons:   equ 9c00h              ; the console's program, in bank 2
saved:  equ 0aa00h              ; the CCP and BDOS's copy, in bank 2
roller: equ 9a00h
screen: equ 4000h
matrix: equ 0fff0h              ; the keyboard, at the top of bank 3
rows:   equ 32
cols:   equ 90

; ================================================================ sector 1
        org 0f000h
        db 0,0,40,9,2,3,3,2,2ah,52h     ; the disc's format: three system tracks
        db 0,0,0,0,0,0                  ; (mkdisc.py makes the bytes add up)
        di
        ld sp,0fff0h
        ld a,9                  ; the drives' motors on
        out (0f8h),a
        ld hl,9c00h
        ld de,0002h             ; track 0, sector 2
        ld b,24
bload:  push bc
        push de
        push hl
        ld b,10
btry:   push bc
        push de
        push hl
        call bread
        pop hl
        pop de
        pop bc
        jr z,bok
        djnz btry
bfail:  ld a,11                 ; no use: beep for ever
        out (0f8h),a
        jr bfail
bok:    pop hl
        pop de
        pop bc
        inc h
        inc h
        ld a,b
        cp 7                    ; 18 done: now the BIOS
        jr nz,b1
        ld hl,bios
b1:     inc e
        ld a,e
        cp 10
        jr c,b2
        ld e,1
        inc d
b2:     djnz bload
        jp bios

bread:  push hl
        push de
        ld a,0fh                ; seek
        call bout
        xor a
        call bout
        ld a,d
        call bout
bseek:  in a,(0f8h)
        and 20h
        jr z,bseek
        ld a,8                  ; sense interrupt status
        call bout
        call bin
        ld c,a
        cp 80h
        jr z,bseek
        call bin
        bit 5,c
        jr z,bseek
        pop de
        pop hl
        ld a,46h                ; read data
        call bout
        xor a
        call bout
        ld a,d
        call bout
        xor a
        call bout
        ld a,e
        call bout
        ld a,2
        call bout
        ld a,e
        call bout
        ld a,2ah
        call bout
        ld a,0ffh
        call bout
        ld bc,1                 ; 256 bytes from port 1, twice
        call bhalf
        call bhalf
        ld a,5                  ; terminal count
        out (0f8h),a
        inc a
        out (0f8h),a
        call bin
        and 0c0h
        push af
        ld b,6
b3:     call bin
        djnz b3
        pop af
        ret
bhalf:  in a,(0)
        add a,a
        jr nc,bhalf
        bit 6,a                 ; no longer in the execution phase
        ret z
        ini
        jr nz,bhalf
        ret
bout:   push af
bo1:    in a,(0)
        add a,a
        jr nc,bo1
        pop af
        out (1),a
        ret
bin:    in a,(0)
        add a,a
        jr nc,bin
        in a,(1)
        ret
bootend:
        ds 0f200h-bootend

; ================================================================ bank 2: the console, and what's rarely wanted
        org cons
        jp coninit
        jp putc
        jp login

; The screen cleared, its line table made, and the memory's drive M: emptied.
coninit:
        ld hl,screen
        ld de,screen+1
        ld bc,rows*cols*8-1
        ld (hl),0
        ldir
        ; a line's entry is its address / 2, but the low three bits as they are
        ld ix,roller
        ld hl,screen
        ld b,rows
ci1:    push bc
        push hl
        srl h
        rr l
        ld b,8
ci2:    ld (ix+0),l
        ld (ix+1),h
        inc ix
        inc ix
        inc hl
        djnz ci2
        pop hl
        ld de,cols*8
        add hl,de
        pop bc
        djnz ci1
        xor a
        ld (top),a
        ld (row),a
        ld (col),a
        ld (escst),a
        ld (inv),a
        ld (under),a
        ld (savpos),a
        ld (savpos+1),a
        inc a
        ld (curson),a
        ld (wrap),a
        ld a,04dh               ; the line table: bank 2, 1A00h
        out (0f5h),a
        xor a
        out (0f6h),a
        ld a,40h                ; the screen on, light on dark
        out (0f7h),a
        jp curflip

; The character in C on the screen.
putc:   call curflip
        call putc1
curflip:
        ld a,(curson)
        or a
        ret z
        call cell
        ld b,8
cf1:    ld a,(hl)
        cpl
        ld (hl),a
        inc hl
        djnz cf1
        ret

putc1:  ld a,(escst)
        or a
        jp nz,escape
        ld a,c
        cp 32
        jp c,control
        cp 127
        ret z
        jr c,pr1
        ld a,'?'
pr1:    push af
        ld a,(col)
        cp cols
        jr c,pr2
        xor a                   ; the last one filled the line
        ld (col),a
        call linefd
pr2:    call cell
        pop af
        sub 32
        ex de,hl
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        ld bc,font
        add hl,bc
        ld a,(inv)
        ld c,a
        ld b,8
pr3:    ld a,(hl)
        xor c
        ld (de),a
        inc hl
        inc de
        djnz pr3
        ld a,(under)
        or a
        jr z,pr4
        dec de
        ld a,c
        cpl
        ld (de),a
pr4:    ld hl,col
        inc (hl)
        ld a,(hl)
        cp cols
        ret c
        ld a,(wrap)             ; (it goes on to the next line with the next character)
        or a
        ret nz
        ld (hl),cols-1
        ret

; up a line: the line table starts a row on, and the new bottom row is cleared
scrlup: ld a,(top)
        inc a
        and rows-1
        ld (top),a
        call settop
        ld a,rows-1
clrrow: call rowadr             ; row A cleared
        ld bc,cols*8
clr:    push hl                 ; BC bytes from HL
        pop de
        inc de
        dec bc
        ld (hl),0
        ld a,b
        or c
        ret z
        ldir
        ret
settop: ld a,(top)
        add a,a
        add a,a
        add a,a
        out (0f6h),a
        ret

; HL: where the cursor's character is; where row A starts.
cell:   ld a,(row)
        call rowadr
        ld a,(col)
        cp cols
        jr c,ce1
        ld a,cols-1
ce1:    ld e,a
        ld d,0
        ex de,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,de
        ret
rowadr: push de
        ld e,a
        ld a,(top)
        add a,e
        and rows-1
        ld l,a                  ; x 720 = x 45 x 16
        ld h,0
        ld d,h
        ld e,l
        add hl,hl
        add hl,hl
        add hl,de               ; 5
        ld d,h
        ld e,l
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,de               ; 45
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,screen
        add hl,de
        pop de
        ret

bell:   ld a,11
        out (0f8h),a
        ld bc,8000
bl1:    dec bc
        ld a,b
        or c
        jr nz,bl1
        ld a,12
        out (0f8h),a
        ret

        include "vt52.asm"

revlf:  ld a,(row)
        or a
        jp nz,cup
        ld a,(top)
        dec a
        and rows-1
        ld (top),a
        call settop
        xor a
        jp clrrow
cleol:  call cell
        ld a,(col)
        ld c,a
        ld a,cols
        sub c
        jr c,cl0
        jr nz,cl1
cl0:    ld a,1
cl1:    ld e,a                  ; A characters from HL
        ld d,0
        push hl
        ex de,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld b,h
        ld c,l
        pop hl
        jp clr
clbol:  ld a,(row)
        call rowadr
        ld a,(col)
        cp cols
        jr nc,cl2
        inc a
        jr cl1
cl2:    ld a,cols
        jr cl1
insln:  ld b,rows-1             ; from the bottom, each row the one above
il1:    ld a,(row)
        cp b
        jr nc,il2
        push bc
        ld a,b
        call rowadr
        ex de,hl
        ld a,b
        dec a
        call rowadr
        ld bc,cols*8
        ldir
        pop bc
        djnz il1
il2:    jp clline
delln:  ld a,(row)
        ld b,a
dl1:    ld a,b
        cp rows-1
        jr nc,dl2
        push bc
        call rowadr
        ex de,hl
        ld a,b
        inc a
        call rowadr
        ld bc,cols*8
        ldir
        pop bc
        inc b
        jr dl1
dl2:    xor a
        ld (col),a
        ld a,rows-1
        jp clrrow
delch:  ld a,(col)
        cp cols-1
        jp nc,cleol
        ld c,a
        ld a,cols-1
        sub c
        push af
        call cell
        ld d,h
        ld e,l
        ld bc,8
        add hl,bc
        pop af
        push hl
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        ld b,h
        ld c,l
        pop hl
        ldir
        ex de,hl
        ld bc,8
        jp clr

; ---------------------------------------------------------------- what kind of disc is it?
        include "amslogin.asm"

font:
        include "font8.asm"

top:    db 0
row:    db 0                    ; (row and col together)
col:    db 0
savpos: dw 0
escst:  db 0
escrow: db 0
inv:    db 0
under:  db 0
wrap:   db 0
curson: db 0
bankend:
        ds saved-bankend

; ================================================================ the BIOS, in CP/M's own memory
        org bios
        jp boot
wboote: jp wboot
        jp const
        jp conin
        jp conout
        jp list
        jp punch
        jp reader
        jp home
        jp seldsk
        jp settrk
        jp setsec
        jp setdma
        jp read
        jp write
        jp listst
        jp sectran

boot:   di
        ld sp,stack
        ld hl,bss
        ld de,bss+1
        ld bc,bssend-bss-1
        ld (hl),0
        ldir
        ld a,4                  ; the disc controller's interrupts aren't wanted
        out (0f8h),a
        ld a,1
        ld (motor),a
        ld (count),a
        call cons               ; the screen (banks 1 and 2 are in from the start)
        ld hl,banner
bt1:    ld a,(hl)
        or a
        jr z,bt2
        push hl
        ld c,a
        call cons+3
        pop hl
        inc hl
        jr bt1
bt2:    ; interrupts through mode 2, so that 0038h is DDT's
        ld hl,0fe00h
        ld de,0fe01h
        ld bc,256
        ld (hl),0fdh
        ldir
        ld a,0c3h
        ld (0fdfdh),a
        ld hl,tick
        ld (0fdfeh),hl
        ld a,0feh
        ld i,a
        im 2
        ; how much memory is there for drive M:? bank 16 is bank 0 again in 256K
        ld a,80h
        out (0f0h),a
        ld a,90h
        out (0f1h),a
        xor a
        ld (0),a
        cpl
        ld (4000h),a
        ld a,(0)
        or a
        ld hl,63                ; 128K: 64 blocks of 2K
        jr nz,bt3
        ld hl,191               ; 384K
bt3:    ld (dpbm+5),hl
        ld a,88h                ; its directory, empty
        out (0f1h),a
        ld hl,4000h
        ld de,4001h
        ld bc,2047
        ld (hl),0e5h
        ldir
        ld a,84h                ; CP/M's memory
        out (0f0h),a
        call tpa
        xor a
        ld (3),a
        ld (4),a
        jr go

scrbnk: ld a,81h                ; the screen's banks in
        out (0f1h),a
        inc a
        out (0f2h),a
        ret
tpa:    ld a,85h                ; CP/M's
        out (0f1h),a
        inc a
        out (0f2h),a
        ret

banner: db "CP/M 2.2 (C) 1979 Digital Research",13,10
        db "62K, for the Amstrad PCW",13,10,0

; ---------------------------------------------------------------- the console
        include "amsbios.asm"
; 300 times a second.
tick:   ld (intsp),sp
        ld sp,istack
        push af
        push hl
        in a,(0f4h)             ; the timer has been heard
        ld hl,count
        dec (hl)
        jr nz,tk1
        ld (hl),6
        push bc
        push de
        call keys
        ld hl,(motor)           ; the motors stop after a few seconds' rest
        ld a,h
        or l
        jr z,tk2
        ld a,(busy)
        or a
        jr nz,tk2
        ld a,h
        or a
        jr z,tk2
        dec h
        ld (motor),hl
        jr nz,tk2
        xor a
        ld (motor),a
        ld a,10
        out (0f8h),a
tk2:    pop de
        pop bc
tk1:    pop hl
        pop af
        ld sp,(intsp)
        ei
        ret

; Fifty times a second: which keys have gone down since the last look?
keys:   ld hl,matrix
        ld de,held
        ld bc,0b00h             ; 11 lines; C counts the keys
ky1:    ld a,(de)
        cpl
        and (hl)                ; down now, and not before
        push af
        ld a,(hl)
        ld (de),a
        pop af
        push bc
        ld b,8
ky2:    rrca
        call c,newkey
        inc c
        djnz ky2
        pop bc
        ld a,c
        add a,8
        ld c,a
        inc hl
        inc de
        djnz ky1
        ; the last one still held repeats
        ld a,(rptkey)
        ld c,a
        rrca
        rrca
        rrca
        and 1fh
        ld e,a
        ld d,0
        ld hl,held
        add hl,de
        ld a,c
        and 7
        ld b,a
        inc b
        ld a,(hl)
ky3:    rrca
        djnz ky3
        ret nc
        ld hl,rptcnt
        dec (hl)
        ret nz
        ld (hl),2
        jr putkey

newkey: push af
        ld a,c
        cp 8*8+6                ; SHIFT LOCK is for capitals
        jr nz,nk1
        ld a,(caps)
        xor 1
        ld (caps),a
        pop af
        ret
nk1:    ld (rptkey),a
        ld a,30
        ld (rptcnt),a
        call putkey
        pop af
        ret

putkey: push hl                 ; key C's character into the buffer
        push de
        push bc
        ld b,0
        ld hl,keytab
        ld a,(matrix+2)
        bit 5,a                 ; SHIFT
        jr z,pk1
        ld hl,shftab
pk1:    add hl,bc
        ld b,(hl)
        ld a,b
        or a
        jr z,pk9
        ld a,(matrix+10)
        and 82h                 ; EXTRA or ALT: control
        ld a,b
        jr z,pk2
        cp 40h
        jr c,pk3
        and 1fh
        jr pk3
pk2:    ld a,(caps)
        or a
        ld a,b
        jr z,pk3
        cp 'a'
        jr c,pk3
        cp 'z'+1
        jr nc,pk3
        and 5fh
pk3:    ld hl,keysin
        ld b,a
        ld a,(hl)
        cp keymax
        jr nc,pk9
        inc (hl)
        ld e,a
        ld d,0
        ld hl,keybuf
        add hl,de
        ld (hl),b
pk9:    pop bc
        pop de
        pop hl
        ret

keytab: db 0,0,0,0,0,0,4,0
        db 27,0,0,0,0,0,5,19
        db 7,93,13,35,0,0,124,0
        db 61,45,91,112,92,59,47,46
        db 48,57,111,105,108,107,109,44
        db 56,55,117,121,104,106,110,32
        db 54,53,114,116,103,102,98,118
        db 52,51,101,119,115,100,99,120
        db 49,50,3,113,9,97,0,122
        db 0,0,0,0,0,0,0,8
        db 0,0,0,0,0,13,24,0
shftab: db 0,0,0,0,0,0,4,0
        db 27,0,0,0,0,0,5,19
        db 7,125,13,62,0,0,64,0
        db 43,95,123,80,60,58,63,46
        db 41,40,79,73,76,75,77,44
        db 42,38,85,89,72,74,78,32
        db 39,37,82,84,71,70,66,86
        db 36,35,69,87,83,68,67,88
        db 33,34,3,81,9,65,0,90
        db 0,0,0,0,0,0,0,8
        db 0,0,0,0,0,13,24,0

; ---------------------------------------------------------------- the printer, on the parallel port (CPS8256)
list:   push bc
        ld b,0                  ; give up if nothing's there
ls1:    push bc
        ld b,0
ls2:    in a,(84h)
        rrca
        jr nc,ls3
        djnz ls2
        pop bc
        djnz ls1
        pop bc
        ret
ls3:    pop bc
        pop bc
        ld a,c
        out (87h),a
        out (85h),a             ; strobe
        ret
listst: in a,(84h)
        cpl
        and 1
        ret z
        ld a,0ffh
        ret
punch:  ret
reader: ld a,1ah
        ret

; ---------------------------------------------------------------- discs
; drive M: 128 records to a bank, by way of a buffer here
mread:  call maddr
        ld de,tmp
        ld bc,128
        ldir
        call tpa
        ld hl,tmp
        ld de,(dma)
        ld bc,128
        ldir
        xor a
        jp rdone
mwrite: ld hl,(dma)
        ld de,tmp
        ld bc,128
        ldir
        call maddr
        ex de,hl
        ld hl,tmp
        ld bc,128
        ldir
        call tpa
        xor a
        jp rdone
maddr:  ld a,(trk)              ; a track is a bank's 128 records
        add a,88h
        out (0f1h),a
        ld a,(sec)
        ld h,a
        ld l,0
        srl h
        rr l
        set 6,h
        ret

; a sector to HL, or from it with carry; then no more
xfer:   ld bc,1                 ; 256 bytes at port 1, twice
        jr c,on1
        call half
        call half
        jr on2
on1:    call whalf
        call whalf
on2:    ld a,5                  ; terminal count
        out (0f8h),a
        inc a
        out (0f8h),a
        ret
half:   in a,(0)
        add a,a
        jr nc,half
        bit 6,a
        ret z
        ini
        jr nz,half
        ret
whalf:  in a,(0)
        add a,a
        jr nc,whalf
        bit 6,a
        ret z
        outi
        jr nz,whalf
        ret

seekwt: in a,(0f8h)             ; the controller's interrupt
        and 20h
        jr z,seekwt
        ret
motoron:
        ld a,9
        out (0f8h),a
        ret
fdout:  push af
fo1:    in a,(0)
        add a,a
        jr nc,fo1
        pop af
        out (1),a
        ret
fdin:   in a,(0)
        add a,a
        jr nc,fdin
        in a,(1)
        ret

dpha:   dw 0,0,0,0,dirbuf,dpba,csva,alva
dphb:   dw 0,0,0,0,dirbuf,dpbb,csvb,alvb
dphm:   dw 0,0,0,0,dirbuf,dpbm,0,alvm
dpbm:   dw 128                  ; 2K blocks, 64 files; no system tracks, never changed
        db 4,15,1
        dw 63,63
        db 80h,0
        dw 0,0
codeend:

; ---------------------------------------------------------------- not on the disc
keymax: equ 16
bss:
keysin: ds 1
keybuf: ds keymax
held:   ds 11
rptkey: ds 1
rptcnt: ds 1
caps:   ds 1
count:  ds 1
motor:  ds 2                    ; are they on; and fiftieths of a second left
busy:   ds 1
usersp: ds 2
intsp:  ds 2
dsk:    ds 1
trk:    ds 2
sec:    ds 2
dma:    ds 2
wtype:  ds 1
hstval: ds 1
hstdrt: ds 1
hstsec: ds 2                    ; the buffer's sector (from 0) and track
hdrv:   ds 1                    ; and drive
fcmd:   ds 1
dstep:  ds 1                    ; the drive's geometry (these three together)
sides:  ds 1
secbas: ds 1
geoa:   ds 3
geob:   ds 3
curdpb: ds 2
spec:   ds 10
result: ds 7
dpba:   ds 15
dpbb:   ds 15
alva:   ds 46
alvb:   ds 46
alvm:   ds 24
csva:   ds 64
csvb:   ds 64
dirbuf: ds 128
tmp:    ds 128
hstbuf: ds 512
bssend:
        if bssend > 0fdfdh
        error "Too big"
        endif
istack: equ 0ff50h
stack:  equ 0ffe8h
