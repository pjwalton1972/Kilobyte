; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; A CP/M 2.2 BIOS for the BBC Micro with Acorn's Z80 Second Processor.
; The Z80's ROM loads it with *CPM. Everything goes through the BBC's own
; operating system, so any DFS, keyboard or screen it has will do. Discs are
; as Acorn's CP/M has them: 80 tracks, two sides, ten 256-byte sectors.
; (z80asm; mkdisc.py puts it on the disc)

ccp:    equ 0d400h
bdos:   equ 0dc06h
osrdch: equ 0ffe0h
oswrch: equ 0ffeeh
osword: equ 0fff1h
osbyte: equ 0fff4h              ; A; X and Y in L and H

        org 0ea00h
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

; ---------------------------------------------------------------- starting

boot:   ld sp,stack
        ld hl,bss
        ld de,bss+1
        ld bc,bssend-bss-1
        ld (hl),0
        ldir
        ld hl,0
        ld (3),hl               ; the I/O byte; drive A, user 0
        ld a,4                  ; the cursor keys give codes
        ld l,1
        ld h,0
        call osbyte
        ld a,6                  ; the printer gets its line feeds
        ld hl,0
        call osbyte
        ld a,22                 ; MODE 3: 80 columns
        call oswrch
        ld a,3
        call oswrch
        ld hl,banner
        call print
        jr go

wboot:  ld sp,stack
        call flush
        xor a
        ld (valid),a
again:  ld hl,system            ; the CCP and BDOS again, from drive A
        ld b,3
wb1:    ld de,block
        push bc
        ld bc,11
        ldir
        push hl
        call dskop
        pop hl
        pop bc
        or a
        jr nz,badsys
        djnz wb1
        ld a,(ccp)
        cp 0c3h
        jr z,go
badsys: ld hl,insert
        call print
        call conin
        jr again

go:     ld a,0c3h               ; the jumps in page zero
        ld (0),a
        ld hl,wboote
        ld (1),hl
        ld (5),a
        ld hl,bdos
        ld (6),hl
        ld bc,80h
        call setdma
        ld a,(4)
        ld c,a
        and 15
        cp 2
        jr c,go1
        ld c,0
go1:    jp ccp

print:  ld a,(hl)
        or a
        ret z
        call oswrch
        inc hl
        jr print

banner: db "CP/M 2.2 (C) 1979 Digital Research",13,10
        db "60K, for the BBC's Z80 Second Processor",13,10,0
insert: db 13,10,"Put a CP/M system disc in drive A and press a key",13,10,0

; ---------------------------------------------------------------- keyboard, screen, printer, serial

const:  push hl
        push de
        push bc
        ld a,80h                ; how much is in the keyboard's buffer?
        ld hl,0ffffh
        call osbyte
        ld a,l
        pop bc
        pop de
        pop hl
        or a
        ret z
        ld a,0ffh
        ret

conin:  push hl
        push de
        push bc
ci1:    call osrdch
        jr c,ci1
        cp 7fh                  ; DELETE is the backspace
        jr nz,ci2
        ld a,8
ci2:    cp 87h                  ; COPY and the cursor keys, as WordStar has them
        jr c,ci3
        cp 8ch
        jr nc,ci3
        sub 87h
        ld e,a
        ld d,0
        ld hl,cursor
        add hl,de
        ld a,(hl)
ci3:    and 7fh
        pop bc
        pop de
        pop hl
        ret
cursor: db 7,19,4,24,5          ; COPY ^G, left ^S, right ^D, down ^X, up ^E

conout: ld a,c
co1:    push hl
        push de
        push bc
        call oswrch
        pop bc
        pop de
        pop hl
        ret

list:   ld a,2                  ; the printer on, the character for it alone, and off
        call co1
        ld a,1
        call co1
        ld a,c
        call co1
        ld a,3
        jr co1

listst: push hl
        push de
        push bc
        ld a,80h                ; room in the printer's buffer?
        ld hl,0fffch
        call osbyte
        ld a,l
        or h
        pop bc
        pop de
        pop hl
        ret z
        ld a,0ffh
        ret

punch:  push bc                 ; the serial port, with the screen off meanwhile
        ld l,7
        call stream
        pop bc
        ld a,c
        call co1
        ld l,0
stream: ld a,3
fx:     push de
        push bc
        ld h,0
        call osbyte
        pop bc
        pop de
        ret

reader: push hl
        ld a,2                  ; input from the serial port...
        ld l,1
        call fx
        push de
        push bc
rd1:    call osrdch
        jr c,rd1
        pop bc
        pop de
        push af
        ld a,2                  ; ...and from the keyboard again
        ld l,2
        call fx
        pop af
        pop hl
        and 7fh
        ret

; ---------------------------------------------------------------- discs

home:   ld a,(dirty)
        or a
        jr nz,home1
        ld (valid),a            ; the disc may have been changed
home1:  ld bc,0
settrk: ld (trk),bc
        ret
setsec: ld (sec),bc
        ret
setdma: ld (dma),bc
        ret
sectran:
        ld h,b
        ld l,c
        ret

seldsk: ld hl,0
        ld a,c
        cp 2
        ret nc
        ld (dsk),a
        ld hl,dph0
        or a
        ret z
        ld hl,dph1
        ret

read:   call getsec
        ret nz
        ld de,(dma)
        ld bc,128
        ldir
        xor a
        ret

write:  ld a,c
        ld (wtype),a
        call getsec
        ret nz
        ex de,hl
        ld hl,(dma)
        ld bc,128
        ldir
        ld a,1
        ld (dirty),a
        ld a,(wtype)
        dec a                   ; a directory entry goes to the disc now
        jr z,flush
        xor a
        ret

; The 256-byte sector with this record in the buffer, and HL at the record.
; NZ and A=1 if it can't be read.
getsec: ld a,(sec)
        srl a
        ld l,a                  ; the sector, 0 to 9
        ld a,(trk)
        ld h,a
        ld a,(dsk)
        ld e,a
        ld a,(valid)
        or a
        jr z,gs1
        ld a,(hdsk)
        cp e
        jr nz,gs1
        ld bc,(hsec)
        or a
        sbc hl,bc
        jr z,gs2
        add hl,bc
gs1:    push hl
        push de
        call flush
        pop de
        pop hl
        ret nz
        xor a
        ld (valid),a
        ld (hsec),hl
        ld a,e
        ld (hdsk),a
        ld c,53h                ; read
        call hostop
        ret nz
        ld a,1
        ld (valid),a
gs2:    ld hl,buf
        ld a,(sec)
        rra
        jr nc,gs3
        ld hl,buf+128
gs3:    xor a
        ret

flush:  ld a,(dirty)
        or a
        ret z
        xor a
        ld (dirty),a
        ld c,4bh                ; write

; The buffer's sector: C says read or write.
hostop: ld hl,block+1
        ld de,buf
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        xor a
        ld (hl),a
        inc hl
        ld (hl),a
        inc hl
        ld (hl),3
        inc hl
        ld (hl),c
        ex de,hl
        ld a,(hsec)             ; the sectors are taken in the order 0 1 4 5 8 9 2 3 6 7
        ld c,a
        ld b,0
        ld hl,skew
        add hl,bc
        ld a,(hl)
        ld (block+8),a
        ld a,21h
        ld (block+9),a
        ld a,(hdsk)
        ld c,a
        ld a,(hsec+1)           ; tracks 80 to 159 come back along the other side
        cp 80
        jr c,ho1
        ld b,a
        ld a,159
        sub b
        set 1,c
ho1:    ld (block+7),a
        ld a,c
        ld (block),a

; The operation in the block, up to ten times. NZ and A=1 if it fails.
dskop:  ld b,10
do1:    push bc
        ld (savesp),sp
        ld sp,stack2
        ld a,7fh
        ld hl,block
        call osword
        ld sp,(savesp)
        pop bc
        ld a,(block+10)
        or a
        ret z
        djnz do1
        ld a,1
        or a
        ret

skew:   db 0,1,4,5,8,9,2,3,6,7

; where the CCP and BDOS are: drive, address, 3, read, track, sector, how many, result
system: db 0,0,0d4h,0,0,3,53h,0,8,22h,0
        db 0,0,0d6h,0,0,3,53h,1,0,2ah,0
        db 0,0,0e0h,0,0,3,53h,2,0,2ah,0

dph0:   dw 0,0,0,0,dirbuf,dpb,csv0,alv0
dph1:   dw 0,0,0,0,dirbuf,dpb,csv1,alv1
dpb:    dw 20                   ; records in a track
        db 4,15,1               ; 2K blocks
        dw 195,127              ; 392K; 128 files
        db 0c0h,0
        dw 32,3                 ; the first three tracks are the system's
codeend:

; ---------------------------------------------------------------- not on the disc
bss:
block:  ds 11
dsk:    ds 1
trk:    ds 2
sec:    ds 2
dma:    ds 2
hsec:   ds 2                    ; the buffer's sector, and its track
hdsk:   ds 1
valid:  ds 1
dirty:  ds 1
wtype:  ds 1
savesp: ds 2
alv0:   ds 25
alv1:   ds 25
csv0:   ds 32
csv1:   ds 32
dirbuf: ds 128
buf:    ds 256
        ds 48
stack2:
        ds 32
stack:
bssend:
        if bssend > 0f280h
        error "Too big"
        endif
