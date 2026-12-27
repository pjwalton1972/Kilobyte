; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; The machine-independent part of our CP/M consoles: a VT52's codes, with the
; Amstrad PCW's additions. (Included by pcw.asm and plus3.asm, which draw.)
; They supply rows, cols, clrrow (row A), cleol, clbol, insln, delln, delch,
; revlf, scrlup, and bell.

control:
        cp 13
        jr z,creturn
        cp 10
        jr z,linefd
        cp 8
        jr z,backsp
        cp 27
        jr z,setesc
        cp 7
        ret nz
        jp bell
setesc: ld a,1
        ld (escst),a
        ret
creturn:
        xor a
        ld (col),a
        ret
backsp: ld a,(col)
        or a
        ret z
        cp cols
        jr c,bs1
        dec a
bs1:    dec a
        ld (col),a
        ret
linefd: ld a,(row)
        cp rows-1
        jp z,scrlup
        inc a
        ld (row),a
        ret

; ---------------------------------------------------------------- ESC: a VT52's, with the PCW's own additions
escape: cp 2
        jr z,escy1
        cp 3
        jr z,escy2
        cp 4
        jr z,escsk
        xor a
        ld (escst),a
        ld a,c
        ld hl,esctab
es1:    ld b,(hl)
        inc b
        dec b
        ret z
        inc hl
        cp b
        jr z,es2
        inc hl
        inc hl
        jr es1
es2:    ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        jp (hl)
escsk:  xor a                   ; an argument that means nothing here
        ld (escst),a
        ret
escy1:  ld a,c
        sub 32
        ld (escrow),a
        ld a,3
        ld (escst),a
        ret
escy2:  xor a
        ld (escst),a
        ld a,(escrow)
        cp rows
        jr c,ey1
        ld a,rows-1
ey1:    ld (row),a
        ld a,c
        sub 32
        cp cols
        jr c,ey2
        ld a,cols-1
ey2:    ld (col),a
        ret

esctab: db 'A'
        dw cup
        db 'B'
        dw cdown
        db 'C'
        dw cright
        db 'D'
        dw backsp
        db 'E'
        dw clears
        db 'H'
        dw home1
        db 'I'
        dw revlf
        db 'J'
        dw cleos
        db 'K'
        dw cleol
        db 'L'
        dw insln
        db 'M'
        dw delln
        db 'N'
        dw delch
        db 'Y'
        dw setxy
        db 'b'
        dw setarg
        db 'c'
        dw setarg
        db 'd'
        dw clbos
        db 'e'
        dw curon
        db 'f'
        dw curoff
        db 'j'
        dw savcur
        db 'k'
        dw rstcur
        db 'l'
        dw clline
        db 'o'
        dw clbol
        db 'p'
        dw invon
        db 'q'
        dw invoff
        db 'r'
        dw undon
        db 'u'
        dw undoff
        db 'v'
        dw wrpon
        db 'w'
        dw wrpoff
        db 0

setxy:  ld a,2
        ld (escst),a
        ret
setarg: ld a,4
        ld (escst),a
        ret
cup:    ld a,(row)
        or a
        ret z
        dec a
        ld (row),a
        ret
cdown:  ld a,(row)
        cp rows-1
        ret z
        inc a
        ld (row),a
        ret
cright: ld a,(col)
        cp cols-1
        ret nc
        inc a
        ld (col),a
        ret
clears: ld b,rows
cs1:    push bc
        ld a,b
        dec a
        call clrrow
        pop bc
        djnz cs1
home1:  xor a
        ld (row),a
        ld (col),a
        ret
cleos:  call cleol
        ld a,(row)
ce2:    inc a
        cp rows
        ret nc
        push af
        call clrrow
        pop af
        jr ce2
clbos:  call clbol
        ld a,(row)
cb1:    or a
        ret z
        dec a
        push af
        call clrrow
        pop af
        jr cb1
clline: xor a
        ld (col),a
        ld a,(row)
        jp clrrow
curon:  ld a,1
        jr cu1
curoff: xor a
cu1:    ld (curson),a
        ret
savcur: ld hl,(row)
        ld (savpos),hl
        ret
rstcur: ld hl,(savpos)
        ld (row),hl
        ret
invon:  ld a,0ffh
        jr iv1
invoff: xor a
iv1:    ld (inv),a
        ret
undon:  ld a,1
        jr un1
undoff: xor a
un1:    ld (under),a
        ret
wrpon:  ld a,1
        jr wr1
wrpoff: xor a
wr1:    ld (wrap),a
        ret
