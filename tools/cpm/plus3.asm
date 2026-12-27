; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; A CP/M 2.2 BIOS for the Sinclair Spectrum +3. (z80asm; mkdisc.py puts it on
; the disc.) The hardware is as the +3's manual describes it.
;
; Memory, in 16K banks: CP/M has banks 4, 7, 6 and 3. Bank 5 is the screen, and
; above it the console's program and font and a copy of the CCP and BDOS for
; warm starts; it comes in at 4000h in place of bank 7 while a character is
; drawn. Banks 0, 1 and 2 are drive M:. Interrupts, stacks and buffers are all
; in bank 3, which is always there.
;
; The disc: three system tracks. Sector 1 starts everything, the next 18 are
; bank 5 from 5C00h, and the 6 after those the BIOS at F200h.

ccp:    equ 0dc00h
bdos:   equ ccp+0806h
bios:   equ ccp+1600h
cons:   equ 5c00h               ; the console's program, in bank 5
saved:  equ 6a00h               ; the CCP and BDOS's copy, in bank 5
rows:   equ 24
cols:   equ 51                  ; five pixels each

; ================================================================ sector 1
        org 0fe00h
        db 0,0,40,9,2,3,3,2,2ah,52h     ; the disc's format: three system tracks
        db 0,0,0,0,0,0                  ; (mkdisc.py makes the bytes add up)
        di                      ; the ROM comes here, with banks 4, 7, 6 and 3 in
        ld sp,0fff0h
        ld bc,7ffdh             ; bank 5 on the screen
        ld a,10h
        out (c),a
        ld b,1fh                ; and at 4000h; the drives' motors on
        ld a,1dh
        out (c),a
        ld hl,5800h             ; nothing to see yet
        ld de,5801h
        ld bc,767
        ld (hl),0
        ldir
        xor a
        out (0feh),a
        ld hl,0                 ; while the motor gets up to speed
bwait:  dec hl
        ex (sp),hl
        ex (sp),hl
        ld a,h
        or l
        jr nz,bwait
        ld hl,cons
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
bfail:  ld a,r                  ; no use: a coloured border
        out (0feh),a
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
bseek:  ld a,8                  ; sense interrupt status
        call bout
        call bin
        ld h,a
        cp 80h
        jr z,bseek
        call bin
        bit 5,h
        jr z,bseek
        pop de
        ld hl,2500              ; the head settles
bset:   dec hl
        ld a,h
        or l
        jr nz,bset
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
        pop hl
brd:    ld b,2fh
        in a,(c)
        jp p,brd
        and 20h                 ; no longer in the execution phase
        jr z,brd2
        ld b,3fh
        ini
        jr brd
brd2:   call bin
        ld e,a
        call bin
        ld d,a
        ld b,5
b3:     push bc
        call bin
        pop bc
        djnz b3
        ld a,e
        and 0c8h
        ret z
        ld a,d                  ; "end of cylinder" is how it ends with no terminal count
        cp 80h
        ret
bout:   push af
        ld bc,2ffdh
bo1:    in a,(c)
        jp p,bo1
        pop af
        ld b,3fh
        out (c),a
        ret
bin:    ld bc,2ffdh
bi1:    in a,(c)
        jp p,bi1
        ld b,3fh
        in a,(c)
        ret
bootend:
        ds 10000h-bootend

; ================================================================ bank 5: the console, and what's rarely wanted
        org cons
        jp coninit
        jp putc
        jp login

coninit:
        ld hl,4000h
        ld de,4001h
        ld bc,6143
        ld (hl),0
        ldir
        inc hl
        inc de
        ld bc,767
        ld (hl),47h             ; white on black
        ldir
        ld hl,vars
        ld de,vars+1
        ld bc,varsend-vars-1
        ld (hl),0
        ldir
        ld a,1
        ld (curson),a
        ld (wrap),a
        jr curflip

; The character in C on the screen.
putc:   push bc
        call curflip
        pop bc
        call putc1
curflip:
        ld a,(curson)
        or a
        ret z
        call cell
        call mask
        ld b,8
cf1:    ld a,(hl)
        xor d
        ld (hl),a
        inc l
        ld a,(hl)
        xor e
        ld (hl),a
        dec l
        inc h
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
pr2:    pop af
        sub 32
        ld l,a
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,font
        add hl,de
        push hl
        call cell
        call mask
        ld a,d                  ; DE: what to keep of the two bytes
        cpl
        ld d,a
        ld a,e
        cpl
        ld e,a
        ld b,8
pr3:    ex (sp),hl
        ld a,(under)            ; (it's the last line's)
        dec b
        jr z,pr4
        xor a
pr4:    inc b
        or a
        ld a,(hl)
        jr z,pr5
        ld a,0f8h
pr5:    inc hl
        ex (sp),hl
        push bc
        push hl
        ld hl,inv
        xor (hl)
        pop hl
        ld b,c
        ld c,0
        inc b
        dec b
        jr z,pr7
pr6:    srl a
        rr c
        djnz pr6
pr7:    ld b,a
        ld a,(hl)
        and d
        or b
        ld (hl),a
        inc l
        ld a,(hl)
        and e
        or c
        ld (hl),a
        dec l
        inc h
        pop bc
        djnz pr3
        pop hl
        ld hl,col
        inc (hl)
        ld a,(hl)
        cp cols
        ret c
        ld a,(wrap)             ; (it goes on to the next line with the next character)
        or a
        ret nz
        ld (hl),cols-1
        ret

; HL: the byte where the cursor's character starts, and C: the bit (0 the
; leftmost). mask: DE: the character's five bits in that byte and the next.
cell:   ld a,(row)
        call rowadr
        ld a,(col)
        cp cols
        jr c,ce1
        ld a,cols-1
ce1:    ld c,a
        add a,a
        add a,a
        add a,c
        ld c,a
        rrca
        rrca
        rrca
        and 1fh
        or l
        ld l,a
        ld a,c
        and 7
        ld c,a
        ret
mask:   ld de,0f800h
shr:    ld a,c                  ; DE to the right, C bits
        or a
        ret z
mk1:    srl d
        rr e
        dec a
        jr nz,mk1
        ret
rowadr: ld l,a                  ; HL: where row A starts
        and 18h
        or 40h
        ld h,a
        ld a,l
        rrca
        rrca
        rrca
        and 0e0h
        ld l,a
        ret

bell:   ld de,60*256+10h
bl1:    ld a,e
        xor 10h
        ld e,a
        out (0feh),a
        ld b,180
bl2:    djnz bl2
        dec d
        jr nz,bl1
        xor a
        out (0feh),a
        ret

        include "vt52.asm"

; up from row B: each row the one below, and the last cleared
delln:  xor a
        ld (col),a
        ld a,(row)
        jr up1
scrlup: xor a
up1:    ld b,a
up2:    ld a,b
        cp rows-1
        jr nc,clrrow
        push bc
        call rowadr
        ex de,hl
        ld a,b
        inc a
        call rowadr
        call cprow
        pop bc
        inc b
        jr up2
revlf:  ld a,(row)
        or a
        jp nz,cup
        jr in1
insln:  xor a
        ld (col),a
in1:    ld b,rows-1             ; from the bottom, each row the one above
in2:    ld a,(row)
        cp b
        jr nc,clrrow
        push bc
        ld a,b
        call rowadr
        ex de,hl
        ld a,b
        dec a
        call rowadr
        call cprow
        pop bc
        djnz in2
        xor a
clrrow: call rowadr             ; row A cleared
        ld b,8
cr1:    push bc
        push hl
        ld d,h
        ld e,l
        inc e
        ld (hl),0
        ld bc,31
        ldir
        pop hl
        inc h
        pop bc
        djnz cr1
        ret
cprow:  ld a,8                  ; a row from HL to DE
cp1:    push hl
        push de
        ld bc,32
cp2:    ldi
        ldi
        ldi
        ldi
        ldi
        ldi
        ldi
        ldi
        jp pe,cp2
        pop de
        pop hl
        inc h
        inc d
        dec a
        jr nz,cp1
        ret

cleol:  call cell
        ld de,0ff00h
        call shr
        ld a,d
        cpl
        ld d,a                  ; what's left of the cursor stays
        ld c,8
cl1:    push hl
        ld a,(hl)
        and d
        ld (hl),a
        ld a,l
        cpl
        and 1fh
        jr z,cl3
        ld b,a
cl2:    inc l
        ld (hl),0
        djnz cl2
cl3:    pop hl
        inc h
        dec c
        jr nz,cl1
        ret
clbol:  call cell
        ld de,07ffh             ; what's right of the cursor's character stays
        call shr
        ld c,8
cb2:    push hl
        ld a,(hl)
        and d
        ld (hl),a
        inc l
        ld a,(hl)
        and e
        ld (hl),a
        dec l
        ld a,l
        and 1fh
        jr z,cb4
        ld b,a
cb3:    dec l
        ld (hl),0
        djnz cb3
cb4:    pop hl
        inc h
        dec c
        jr nz,cb2
        ret
delch:  call cell               ; the rest of the line five pixels left
        ld de,0ff00h
        call shr
        ld a,d
        cpl
        ld d,a
        ld b,8
dc1:    push bc
        push hl
        push de
        ld a,l
        cpl
        and 1fh
        ld b,a                  ; bytes after this one
        inc b
        ld a,(hl)
        and d
        ld e,a
dc2:    ld a,(hl)
        rrca
        rrca
        rrca
        and 0e0h
        ld c,a
        dec b
        jr z,dc3
        inc l
        ld a,(hl)
        dec l
        rrca
        rrca
        rrca
        and 1fh
        or c
        ld c,a
dc3:    inc b
        ld a,d
        cpl
        and c
        or e
        ld (hl),a
        ld de,0
        inc l
        djnz dc2
        pop de
        pop hl
        inc h
        pop bc
        djnz dc1
        ret

; ---------------------------------------------------------------- what kind of disc is it?
        include "amslogin.asm"

font:
        include "font5.asm"

vars:
row:    db 0                    ; (row and col together)
col:    db 0
savpos: dw 0
escst:  db 0
escrow: db 0
inv:    db 0
under:  db 0
wrap:   db 0
curson: db 0
varsend:
        ds saved-varsend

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
        ld hl,0fa01h            ; (the motors are on)
        ld (motor),hl
        call scrbnk
        call cons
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
        ld a,1                  ; drive M:'s directory, empty
        call setpg
        ld hl,0
        ld de,1
        ld bc,1023
        ld (hl),0e5h
        ldir
        call tpa
        xor a
        ld (3),a
        ld (4),a
        jp go

        include "amsbios.asm"

scrbnk: ld a,5                  ; banks 4, 5, 6 and 3: the screen's in
        jr setpg
tpa:    ld a,7                  ; banks 4, 7, 6 and 3: CP/M's
setpg:  push bc
        ld (p1cfg),a
        ld c,a
        ld a,(motor)
        or a
        ld a,c
        jr z,sp2
        or 8
sp2:    or 10h                  ; (the printer's strobe, resting)
        ld bc,1ffdh
        out (c),a
        pop bc
        ret
motoron:
        ld a,(p1cfg)
        jr setpg

banner: db "CP/M 2.2 (C) 1979 Digital Research",13,10
        db "62K, for the Spectrum +3",13,10,0

; Fifty times a second.
tick:   ld (intsp),sp
        ld sp,istack
        push af
        push hl
        push bc
        push de
        call keys
        ld hl,(motor)           ; the motors stop after a few seconds' rest
        ld a,h
        or a
        jr z,tk2
        ld a,(busy)
        or a
        jr nz,tk2
        dec h
        ld (motor),hl
        jr nz,tk2
        xor a
        ld (motor),a
        call motoron            ; (off, now)
tk2:    pop de
        pop bc
        pop hl
        pop af
        ld sp,(intsp)
        ei
        ret

; Which keys have gone down since the last look? One with no shift counts once
; it's been down for two looks: the +3's own cursor keys press a shift too, and
; it may come second.
keys:   ld bc,0fefeh
        in a,(c)
        cpl
        and 1
        ld d,a
        ld b,7fh
        in a,(c)
        cpl
        and 2
        or d                    ; 1 CAPS SHIFT, 2 SYMBOL SHIFT
        ld hl,shifts
        ld b,(hl)
        ld (hl),a
        cp 3
        jr nz,ky0
        cp b
        jr z,ky0
        ld (ext),a              ; both: EXTENDED MODE, the next key is with control
ky0:    xor a
        ld (code),a
        ld hl,last
        ld de,held
        ld bc,0fefeh
ky1:    in a,(c)
        cpl
        and 1fh
        push bc
        ld b,(hl)
        ld (hl),a
        ld c,a
        ld a,(shifts)
        or a
        jr nz,ky3
        ld a,c
        and b
        ld c,a
ky3:
        ld a,(de)
        cpl
        and c
        ld b,a
        ld a,c
        ld (de),a
        ld a,(code)
        ld c,a
        ld a,b
        ld b,5
ky2:    rrca
        call c,newkey
        inc c
        djnz ky2
        ld a,c
        ld (code),a
        pop bc
        inc hl
        inc de
        rlc b
        jr c,ky1
        ld hl,(rptptr)          ; the last one, still held, repeats
        ld a,h
        or a
        ret z
        ld a,(rptbit)
        and (hl)
        ret z
        ld hl,rptcnt
        dec (hl)
        ret nz
        ld (hl),2
        ld a,(rptch)
        jr putch

newkey: push af                 ; key C has gone down; DE its line in held
        ld a,c
        or a
        jr z,nk0
        cp 36
        jr nz,nk1
nk0:    pop af                  ; the shifts by themselves
        ret
nk1:    push hl
        push de
        push bc
        ld (rptptr),de
        ld a,20h                ; B is 5 to 1 for bits 0 to 4
nk2:    rrca
        djnz nk2
        ld (rptbit),a
        ld hl,ext
        ld e,(hl)
        ld (hl),b
        ld a,(shifts)
        cp 3
        jr z,nkctl
        ld hl,symtab
        cp 2
        jr z,nk5
        inc e
        dec e
        jr nz,nkctl
        ld hl,shftab
        or a
        jr nz,nk5
        ld hl,keytab
        add hl,bc
        ld b,(hl)
        ld a,(caps)
        or a
        ld a,b
        jr z,nk6
        cp 'a'
        jr c,nk6
        and 5fh
        jr nk6
nkctl:  ld hl,keytab
        add hl,bc
        ld a,(hl)
        cp 'a'
        jr c,nk6
        and 1fh
        jr nk6
nk5:    add hl,bc
        ld a,(hl)
nk6:    or a
        jr z,nk9
        cp 0ffh                 ; CAPS LOCK
        jr nz,nk7
        ld hl,caps
        ld a,(hl)
        xor 1
        ld (hl),a
        xor a
        ld (rptptr+1),a
        jr nk9
nk7:    ld (rptch),a
        ld hl,rptcnt
        ld (hl),30
        call putch
nk9:    pop bc
        pop de
        pop hl
        pop af
        ret

putch:  ld hl,keysin            ; A into the buffer
        ld b,a
        ld a,(hl)
        cp keymax
        ret nc
        inc (hl)
        ld e,a
        ld d,0
        ld hl,keybuf
        add hl,de
        ld (hl),b
        ret

keytab: db 0,"zxcvasdfgqwert1234509876poiuy",13,"lkjh ",0,"mnb"
shftab: db 0,"ZXCVASDFGQWERT"
        db 27,0ffh,18,7,19      ; EDIT, CAPS LOCK, TRUE and INV VIDEO, left
        db 8,9,4,5,24           ; DELETE, GRAPH, right, up, down
        db "POIUY",13,"LKJH",3,0,"MNB"
symtab: db 0,":`?/~|",92,"{}",0,0,0,"<>!@#$%_)('&",34,";",0,"][",13,"=+-^ ",0,".,*"

; ---------------------------------------------------------------- the printer
list:   ld de,0                 ; give up if nothing's there
ls1:    call listst
        jr nz,ls3
        dec de
        ld a,d
        or e
        jr nz,ls1
        ret
ls3:    ld a,c
        ld bc,0ffdh
        out (c),a
        ld b,1fh                ; the strobe, down and up
        ld a,(motor)
        add a,a
        add a,a
        add a,a
        ld hl,p1cfg
        or (hl)
        out (c),a
        or 10h
        out (c),a
        ret
listst: push bc
        ld bc,0ffdh
        in a,(c)
        pop bc
        cpl
        and 1
        ret z
        ld a,0ffh
        or a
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
maddr:  ld a,1                  ; banks 0, 1, 2 and 3
        call setpg
        ld a,(sec)
        ld h,a
        ld l,0
        srl h
        rr l
        ld a,(trk)
        rrca
        rrca
        or h
        ld h,a
        ret

; a sector to HL, or from it with carry; then no more. (Nothing can say when to
; stop: the controller does, as it was told which sector was the last.)
xfer:   ld c,0fdh
        jr c,xw1
xr1:    ld b,2fh
        in a,(c)
        jp p,xr1
        and 20h
        ret z
        ld b,3fh
        ini
        jp xr1
xw1:    ld b,2fh
        in a,(c)
        jp p,xw1
        and 20h
        ret z
        ld b,40h
        outi
        jp xw1

seekwt: ret                     ; (no interrupt to see: ask the controller)
fdout:  push bc
        push af
        ld bc,2ffdh
fo1:    in a,(c)
        jp p,fo1
        pop af
        ld b,3fh
        out (c),a
        pop bc
        ret
fdin:   push bc
        ld bc,2ffdh
fi1:    in a,(c)
        jp p,fi1
        ld b,3fh
        in a,(c)
        pop bc
        ret

dpha:   dw 0,0,0,0,dirbuf,dpba,csva,alva
dphb:   dw 0,0,0,0,dirbuf,dpbb,csvb,alvb
dphm:   dw 0,0,0,0,dirbuf,dpbm,0,alvm
dpbm:   dw 128                  ; 1K blocks, 32 files; no system tracks, never changed
        db 3,7,0
        dw 47,31
        db 80h,0
        dw 0,0
codeend:

; ---------------------------------------------------------------- not on the disc
keymax: equ 16
bss:
keysin: ds 1
keybuf: ds keymax
last:   ds 8
held:   ds 8
shifts: ds 1
ext:    ds 1
code:   ds 1
caps:   ds 1
rptptr: ds 2
rptbit: ds 1
rptch:  ds 1
rptcnt: ds 1
p1cfg:  ds 1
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
alvm:   ds 6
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
