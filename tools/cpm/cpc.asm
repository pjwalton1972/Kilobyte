; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; The boot sector of our CP/M 2.2 disc for the Amstrad CPC. The BIOS itself is
; in the computer's disc ROM: |CPM loads this sector at 0100h and jumps to it
; with BC at the ROM's BIOS jumps, and its warm boot loads the CCP and BDOS.
; (z80asm; mkdisc.py puts it on the disc)

firm:   equ 0be9bh              ; ENTER FIRMWARE: call it, with the routine's address after
kmtran: equ 0bb27h              ; KM SET TRANSLATE: key A gives character B
txtout: equ 0bb5ah
setmod: equ 0bc0eh              ; SCR SET MODE

        org 0100h
        push bc
        ld a,2                  ; 80 columns
        call firm
        dw setmod
        ld hl,keys              ; the keys CP/M's programs want
k1:     ld a,(hl)
        inc a
        jr z,k2
        dec a
        inc hl
        ld b,(hl)
        inc hl
        push hl
        call firm
        dw kmtran
        pop hl
        jr k1
k2:     ld hl,banner
p1:     ld a,(hl)
        or a
        jr z,p2
        push hl
        call firm
        dw txtout
        pop hl
        inc hl
        jr p1
p2:     pop hl                  ; the BIOS's second jump: warm boot
        inc hl
        inc hl
        inc hl
        jp (hl)

keys:   db 79,8                 ; DEL is the backspace
        db 66,27                ; ESC
        db 0,5, 1,4, 2,24, 8,19 ; the cursor keys, as WordStar has them: ^E ^D ^X ^S
        db 255
banner: db "CP/M 2.2 (C) 1979 Digital Research",13,10
        db "44K, for the Amstrad CPC",13,10,0
