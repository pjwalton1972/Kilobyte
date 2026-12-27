; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; A CP/M 2.2 BIOS for the Kaypro II. (z80asm; mkdisc.py puts it on the disc.)
; The Kaypro's own ROM does the work: it has routines for the screen, keyboard,
; ports and discs (blocking and all) at fixed places from 0000h, which it keeps
; while it's switched in over the bottom 16K. This is what goes between.
;
; The disc is as the ROM wants it: single sided, 40 tracks of ten 512-byte
; sectors. The first record says where the system goes, where it starts and how
; many records it has; they follow it to the end of track 0, and go on from
; record 16 of track 1, after the directory, in two blocks kept from files.

ccp:    equ 0e200h
bdos:   equ ccp+0806h
bios:   equ ccp+1600h
romram: equ 0fc00h              ; from here up is the ROM's

; the ROM's routines
rdskin: equ 03h                 ; start afresh with the discs
rhome:  equ 0ch
rsel:   equ 0fh
rtrk:   equ 12h
rsec:   equ 15h
rdma:   equ 18h
rread:  equ 1bh
rwrite: equ 1eh
rtran:  equ 21h
roff:   equ 27h                 ; the drives' motors off
rkstat: equ 2ah
rkey:   equ 2dh
rtstat: equ 33h                 ; the serial port
rtin:   equ 36h
rtout:  equ 39h
rlstat: equ 3ch                 ; the printer
rlist:  equ 3fh
rvideo: equ 45h

; ================================================================ record 0
        org 0fa00h
        db 18h,0feh
        dw ccp,bios,52
        ds 0fa80h-$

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
        ld sp,mystk
        xor a
        ld (3),a
        ld (4),a
        ld hl,banner
        call print
        jr go

; Warm start: the discs afresh (one may have changed, and its density), and the
; CCP and BDOS again from drive A
wboot:  ld sp,mystk
        ld l,rdskin
        call rom
        ld c,0
        call seldsk
        ld hl,ccp
        ld (addr),hl
        ld bc,1                 ; B the track, C the record
wb1:    push bc
        ld c,b
        ld b,0
        call settrk
        pop bc
        push bc
        ld b,0
        call setsec
        ld bc,(addr)
        call setdma
        call read
        pop bc
        or a
        jr nz,wberr
        ld hl,(addr)
        ld de,128
        add hl,de
        ld (addr),hl
        inc c
        ld a,c
        cp 40
        jr nz,wb2
        ld bc,110h
wb2:    ld a,h
        cp bios/256
        jr c,wb1
        ld a,(ccp)              ; (a blank disc reads well enough)
        cp 0c3h
        jp nz,wberr
go:     ld a,0c3h
        ld (0),a
        ld (5),a
        ld hl,wboote
        ld (1),hl
        ld hl,bdos
        ld (6),hl
        ld bc,80h
        call setdma
        ld a,(4)
        and 0fh
        cp 2
        jr c,go1
        xor a
        ld (4),a
go1:    ld a,(4)
        ld c,a
        ei
        jp ccp
wberr:  ld hl,nosys
        call print
        call conin
        jp wboot

print:  ld a,(hl)
        or a
        ret z
        push hl
        ld c,a
        call conout
        pop hl
        inc hl
        jr print

; Each of these: the ROM's
const:  ld l,rkstat
        jr rom
list:   ld l,rlist
        jr rom
listst: ld l,rlstat
        jr rom
punch:  ld l,rtout
        jr rom
home:   ld l,rhome
        jr rom
settrk: ld l,rtrk
        jr rom
setsec: ld l,rsec
        jr rom
setdma: ld l,rdma
        jr rom
read:   ld l,rread
        jr rom
write:  ld l,rwrite
        jr rom
sectran:
        ld l,rtran
        jr rom
conout: ld l,rvideo

; the ROM's routine at L, with a stack of ours, as the ROM hides the bottom 16K
rom:    ld (usersp),sp
        ld sp,romstk
        ld h,0
        in a,(1ch)
        set 7,a
        out (1ch),a
        call jphl
        push af
        in a,(1ch)
        res 7,a
        out (1ch),a
        pop af
        ld sp,(usersp)
        ret
jphl:   jp (hl)

seldsk: ld l,rsel
        call rom
        ld a,h
        or l
        ret z
        push hl                 ; no disc, or it can't be read: the ROM hasn't given it a format
        ld de,10
        add hl,de
        ld a,(hl)
        inc hl
        or (hl)
        pop hl
        ret nz
        ld h,a
        ld l,a
        ret

conin:  ld de,0                 ; the motors go off if there's no key for a while
        ld b,3
ci1:    push bc
        push de
        call const
        pop de
        pop bc
        or a
        jr nz,ci2
        ld a,b
        or a
        jr z,ci1
        dec de
        ld a,d
        or e
        jr nz,ci1
        djnz ci1
        push bc
        ld l,roff
        call rom
        pop bc
        jr ci1
ci2:    ld l,rkey
        call rom
        or a
        ret p
        sub 80h                 ; the cursor keys and the keypad come as 80h up
        cp keysn
        ld hl,keys
        jr nc,conin
        ld e,a
        ld d,0
        add hl,de
        ld a,(hl)
        ret
keys:   db 5,24,19,4            ; up, down, left, right, as WordStar has them
        db "0123456789-,",13,"."
keysn:  equ $-keys

reader: ld de,0                 ; the serial port, or the end of the file if nothing comes
        ld b,3
rd1:    push bc
        push de
        ld l,rtstat
        call rom
        pop de
        pop bc
        or a
        ld l,rtin
        jp nz,rom
        dec de
        ld a,d
        or e
        jr nz,rd1
        djnz rd1
        ld a,1ah
        ret

banner: db 1ah,"CP/M 2.2 (C) 1979 Digital Research",13,10
        db "63K, for the Kaypro II",13,10,0
nosys:  db 13,10,"No system on drive A: press a key",0
codeend:

addr:   ds 2
usersp: ds 2
        ds 40
romstk: ds 40
mystk:
        if mystk > romram
        error "Too big"
        endif
