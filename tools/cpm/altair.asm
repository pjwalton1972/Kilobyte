; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; A CP/M 2.2 BIOS for the MITS Altair 8800, and an IMSAI 8080 with the same
; cards: 64K of RAM, an 88-2SIO with the terminal on its first port (the second
; is LST:, PUN: and RDR:) and an 88-DCDD with up to four 8-inch drives. Only
; the 8080's own instructions, for z80asm; mkdisc.py puts it on the disc.
;
; The disc is as other Altair CP/M 2.2s have it, so they read each other's:
; 77 tracks of 32 hard sectors, 137 bytes in each. On tracks 0 to 5 that's the
; track + 80h, two bytes for MITS's boot PROM (how much to load), 128 of data,
; FFh, their sum, and nulls. From track 6: the track + 80h, the sector, two
; bytes, the sum, two bytes, 128 of data, FFh and a null, and the sectors go 17
; apart. Two system tracks, read as the PROM does: the even sectors, then the
; odd ones.

ccp:    equ 0dc00h
bdos:   equ ccp+0806h
bios:   equ ccp+1600h
syslen: equ 2000h               ; what the PROM loads: two tracks

; the 88-DCDD (its flags are low when true)
sel:    equ 8                   ; out: the drive, or 80h for none
stat:   equ 8                   ; 1 ready to write, 2 the head may move, 4 head loaded, 40h track 0, 80h a byte's here
ctl:    equ 9                   ; 1 step in, 2 step out, 4 load the head, 8 unload it, 40h less current, 80h write
posn:   equ 9                   ; bit 0 low as a sector starts, and its number
data:   equ 10

; ================================================================ the first sector: at 0000h, the rest after it
        org 0
        di
        ld sp,100h
        ld hl,80h
        ld de,ccp
        ld bc,syslen-80h
move:   ld a,(hl)
        ld (de),a
        inc hl
        inc de
        dec bc
        ld a,b
        or c
        jp nz,move
        jp bios
        ds 80h-$

; ================================================================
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

boot:   ld sp,stack
        ld hl,bss
        ld de,bssend-bss
bt1:    ld (hl),0
        inc hl
        dec de
        ld a,d
        or e
        jp nz,bt1
        ld a,3                  ; the serial ports: 8 bits, one stop bit
        out (10h),a
        out (12h),a
        ld a,15h
        out (10h),a
        out (12h),a
        ld hl,trktab            ; no drive's head is anywhere known
        ld b,5
bt2:    ld (hl),0ffh
        inc hl
        dec b
        jp nz,bt2
        ld hl,banner
bt3:    ld a,(hl)
        or a
        jp z,bt4
        ld c,a
        call conout
        inc hl
        jp bt3
bt4:    xor a
        ld (3),a
        ld (4),a
        jp go

; Warm start: the CCP and BDOS again, from drive A
wboot:  ld sp,stack
        xor a
        ld (dsk),a
        ld hl,ccp
        ld (dma),hl
        ld bc,1                 ; B the track, C the sector, in the PROM's order
wb1:    push bc
        ld l,b
        ld h,0
        ld (trk),hl
        ld a,c                  ; 0 to 15 are the even ones
        rlca
        cp 32
        jp c,wb2
        sub 31
wb2:    inc a                   ; (CP/M counts them from 1)
        ld (sec),a
        call read
        pop bc
        or a
        jp nz,wberr
        ld hl,(dma)
        ld de,128
        add hl,de
        ld (dma),hl
        inc c
        ld a,c
        cp 32
        jp nz,wb3
        ld bc,100h
wb3:    ld a,h
        cp bios/256
        jp c,wb1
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
        cp 4
        jp c,go1
        xor a
        ld (4),a
go1:    ld a,(4)
        ld c,a
        jp ccp
wberr:  ld hl,nosys
wb4:    ld a,(hl)
        or a
        jp z,wb5
        ld c,a
        call conout
        inc hl
        jp wb4
wb5:    call conin
        jp wboot

; ---------------------------------------------------------------- the terminal, and the other serial port
const:  in a,(10h)
        rrca
        ld a,0
        ret nc
        dec a
        ret
conin:  in a,(10h)
        rrca
        jp c,ci2
        ld a,8                  ; nobody's typing: the head off the disc
        out (ctl),a
ci1:    in a,(10h)
        rrca
        jp nc,ci1
ci2:    in a,(11h)
        and 7fh
        ret
conout: in a,(10h)
        and 2
        jp z,conout
        ld a,c
        out (11h),a
        ret
list:
punch:  in a,(12h)
        and 2
        jp z,punch
        ld a,c
        out (13h),a
        ret
listst: in a,(12h)
        and 2
        ret z
        ld a,0ffh
        ret
reader: push hl                 ; what comes, or the end of the file after some seconds of nothing
        push bc
        ld hl,0
        ld c,8
rd1:    in a,(12h)
        rrca
        jp c,rd2
        dec hl
        ld a,h
        or l
        jp nz,rd1
        dec c
        jp nz,rd1
        ld a,1ah
        jp rd3
rd2:    in a,(13h)
rd3:    pop bc
        pop hl
        ret

; ---------------------------------------------------------------- discs
home:   ld bc,0
settrk: ld h,b
        ld l,c
        ld (trk),hl
        ret
setsec: ld a,c
        ld (sec),a
        ret
setdma: ld h,b
        ld l,c
        ld (dma),hl
        ret
seldsk: ld hl,0
        ld a,c
        cp 4
        ret nc
        ld (dsk),a
        ld l,a
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ld de,dph0
        add hl,de
        ret
sectran:
        ld a,d                  ; (no table: as it is)
        or e
        ld h,b
        ld l,c
        ret z
        ex de,hl
        add hl,bc
        ld l,(hl)
        ld h,0
        ret

read:   xor a
        jp rw
write:  ld a,1
rw:     ld (op),a
        ld hl,0
        add hl,sp
        ld (usersp),hl
        ld a,10
        ld (tries),a
rw1:    ld sp,stack2
        call onsec
        jp z,rw3                ; (A is 0)
; it didn't work: anything waiting on the drive in vain comes here too
rwfail: ld hl,tries
        dec (hl)
        ld a,(hl)
        jp z,rw2
        cp 5                    ; find track 0 again, half way
        jp nz,rw1
        call lost
        jp rw1
rw2:    ld a,1
rw3:    ld hl,(usersp)
        ld sp,hl
        or a
        ret

lost:   call trkof
        ld (hl),0ffh
        ret
trkof:  ld a,(dsk)              ; HL: where this drive's head is
        ld e,a
        ld d,0
        ld hl,trktab
        add hl,de
        ret

; One go at it: Z if it worked
onsec:  ld a,(dsk)
        ld hl,curdrv
        cp (hl)
        jp z,os1
        ld b,a
        ld a,80h                ; let go of the last drive
        out (sel),a
        ld a,b
        out (sel),a
        ld (hl),a
os1:    in a,(stat)
        inc a
        jp nz,os2
        ld (hl),0ffh            ; nothing there
        call lost
        inc a                   ; (NZ)
        or 1
        ret
os2:    call seek
        ld a,(trk)
        ld b,a
        ld a,(sec)
        dec a
        ld c,a                  ; C the sector, from 0
        ld a,b
        cp 6
        ld a,c
        jp c,os3
        rlca                    ; 17 times that: 16, and 1
        rlca
        rlca
        rlca
        and 10h
        xor c                   ; (the same as adding it, in five bits)
os3:    ld (phys),a
        ld a,(op)
        or a
        jp nz,wrsec

; read it
        ld hl,secbuf
        ld e,137
        ld a,(phys)
        call wsec
rs1:    in a,(stat)             ; a byte comes every 64 clock cycles, and this takes 61
        or a
        jp m,rs1
        in a,(data)
        ld (hl),a
        inc hl
        dec e
        jp nz,rs1
        ld a,(secbuf)
        and 7fh
        ld b,a
        ld a,(trk)
        cp b
        jp nz,wrong
        call place
        ld a,(hl)               ; the mark after the data
        inc a
        ret nz
        push de
        call sum
        ld c,a
        ld a,(de)
        cp c
        pop de
        ret nz
        ld hl,secbuf+3
        ld a,(trk)
        cp 6
        jp c,rs2
        ld hl,secbuf+7
rs2:    ex de,hl
        ld hl,(dma)
        ld b,128
rs3:    ld a,(de)
        ld (hl),a
        inc hl
        inc de
        dec b
        jp nz,rs3
        xor a
        ret
wrong:  call lost               ; this isn't the track it should be
        or 1
        ret

; HL: the mark after this track's sectors' data, and DE where the sum is
place:  ld a,(trk)
        cp 6
        ld hl,secbuf+131
        ld de,secbuf+132
        ret c
        ld hl,secbuf+135
        ld de,secbuf+4
        ret
; A: the sum there should be
sum:    ld hl,secbuf+3
        ld a,(trk)
        cp 6
        ld a,0
        jp c,su1
        ld a,(secbuf+2)
        add a,(hl)
        ld hl,secbuf+5
        add a,(hl)
        inc hl
        add a,(hl)
        inc hl
su1:    ld b,128
su2:    add a,(hl)
        inc hl
        dec b
        jp nz,su2
        ret

; write it: made up first, then the track checked, so that nothing goes over the
; wrong one when a disc has been changed
wrsec:  ld hl,secbuf
        ld b,137
ws1:    ld (hl),0
        inc hl
        dec b
        jp nz,ws1
        ld a,(trk)
        or 80h
        ld (secbuf),a
        ld de,secbuf+3
        ld hl,syslen
        cp 86h
        jp c,ws2
        ld de,secbuf+7
        ld h,1
        ld l,c
ws2:    ld (secbuf+1),hl        ; the PROM's count, or the sector (and 1)
        ld hl,(dma)
        ld b,128
ws3:    ld a,(hl)
        ld (de),a
        inc hl
        inc de
        dec b
        jp nz,ws3
        call place
        ld (hl),0ffh
        push de
        call sum
        pop de
        ld (de),a
        ld a,0ffh               ; any sector will do
        call wsec
ws4:    in a,(stat)
        or a
        jp m,ws4
        in a,(data)
        ld hl,secbuf
        xor (hl)
        and 7fh
        jp nz,wrong
        ld a,(trk)              ; less current nearer the middle
        cp 43
        ld d,80h
        jp c,ws5
        ld d,0c0h
ws5:    ld e,137
        ld a,(phys)
        call wsec
        ld a,d
        out (ctl),a
ws6:    in a,(stat)
        rrca
        jp c,ws6
        ld a,(hl)
        out (data),a
        inc hl
        dec e
        jp nz,ws6
        xor a
        ret

; wait for sector A (FFh: the next one) to start
wsec:   ld (want),a
        push de
        push hl
        ld hl,want
        ld de,0
we1:    dec de
        ld a,d
        or e
        jp z,rwfail             ; there's nothing going round
        in a,(posn)
        rrca
        jp c,we1
        and 1fh
        inc (hl)
        jp z,we2
        dec (hl)
        cp (hl)
        jp nz,we1
we2:    pop hl
        pop de
        ret

; the head to the track, and on the disc
seek:   call trkof
        ld a,(hl)
        inc a
        jp nz,sk2
sk1:    in a,(stat)             ; back to track 0
        and 40h
        jp z,sk0
        ld a,2
        call step
        jp sk1
sk0:    ld (hl),0
sk2:    ld a,(trk)
        cp (hl)
        jp z,sk4
        ld a,1
        jp nc,sk3
        dec (hl)
        dec (hl)
        ld a,2
sk3:    inc (hl)
        call step
        jp sk2
sk4:    call still
        ld a,4
        out (ctl),a
sk5:    in a,(stat)
        inc a
        jp z,rwfail
        dec a
        and 4
        jp nz,sk5
        ret
step:   ld b,a
        call still
        ld a,b
        out (ctl),a
        ret
still:  in a,(stat)             ; until the head may move
        inc a
        jp z,rwfail
        dec a
        and 2
        jp nz,still
        ret

xlt:    db 1,9,17,25,3,11,19,27,5,13,21,29,7,15,23,31
        db 2,10,18,26,4,12,20,28,6,14,22,30,8,16,24,32
dpb:    dw 32                   ; 2K blocks, 64 files, two system tracks
        db 4,15,0
        dw 149,63
        db 80h,0
        dw 16,2
dph0:   dw xlt,0,0,0,dirbuf,dpb,csv0,alv0
        dw xlt,0,0,0,dirbuf,dpb,csv0+16,alv0+19
        dw xlt,0,0,0,dirbuf,dpb,csv0+32,alv0+38
        dw xlt,0,0,0,dirbuf,dpb,csv0+48,alv0+57
banner: db 13,10,"CP/M 2.2 (C) 1979 Digital Research",13,10
        db "62K, for the Altair and IMSAI",13,10,0
nosys:  db 13,10,"No system on drive A: press a key",0
codeend:

; ---------------------------------------------------------------- not on the disc
bss:
trktab: ds 4                    ; where each drive's head is (FFh: no idea)
curdrv: ds 1                    ; the drive selected (after trktab: see boot)
dsk:    ds 1
trk:    ds 2
sec:    ds 1
dma:    ds 2
op:     ds 1
tries:  ds 1
phys:   ds 1
want:   ds 1
usersp: ds 2
secbuf: ds 137
dirbuf: ds 128
csv0:   ds 64
alv0:   ds 76
        ds 40
stack2: ds 48
bssend:
stack:
        if bssend > 0fc00h
        error "Too big"
        endif
