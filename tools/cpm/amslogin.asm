; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; What kind of disc is it? The Amstrad PCW's and Spectrum +3's say so in their
; first sector, the CPC's by their sectors' names. (Included by pcw.asm and
; plus3.asm.)

; Drive A's or B's (hdrv) disc parameters. A=0: it can't be read.
login:  xor a
        ld (dstep),a
        ld (sides),a
        ld (secbas),a
        ld b,3
lg1:    push bc
        ld de,0
        call readid             ; any sector of track 0
        pop bc
        jr z,lg2
        djnz lg1
        xor a
        ret
lg2:    ld a,(result+5)
        and 0c0h
        ld (secbas),a
        ld hl,cpcsys
        cp 40h
        jr z,lgok
        ld hl,cpcdat
        jr nc,lgok
        ld de,1                 ; a PCW disc says what it is in its first sector
        call rdsec
        ld hl,pcwstd
        jr nz,lgok
        ld a,(hstbuf)
        cp 4
        jr nc,lgok
        ld a,(hstbuf+3)
        cp 9
        jr nz,lgok
        ld hl,hstbuf
lgok:   ld de,spec
        ld bc,10
        ldir
        xor a
        ld (hstval),a
        ld a,(spec+1)
        and 3
        ld (sides),a
        ; a 40-track disc in an 80-track drive? then track 2's sectors say 1
        ld a,(spec+2)
        cp 41
        jr nc,lg3
        ld de,0200h
        call readid
        jr nz,lg3
        ld a,(result+3)
        dec a
        jr nz,lg3
        inc a
        ld (dstep),a
lg3:    ; the parameters, from the format
        ld ix,(curdpb)
        ld a,(spec+3)
        add a,a
        add a,a
        ld (ix+0),a             ; records a track
        ld (ix+1),0
        ld a,(spec+6)
        ld (ix+2),a             ; block shift...
        ld b,a
        ld hl,1
sh1:    add hl,hl
        djnz sh1
        dec l
        ld (ix+3),l             ; ...and mask
        inc l
        ld c,l                  ; records in a block
        ld a,(spec+2)
        ld l,a
        ld h,0
        ld a,(sides)
        or a
        jr z,lg4
        add hl,hl
lg4:    ld a,(spec+5)
        ld (ix+13),a            ; the system's tracks
        ld (ix+14),0
        ld e,a
        ld d,0
        or a
        sbc hl,de
        ld a,(ix+0)             ; records on the rest of the disc, 256 at most in a track
        ld d,h
        ld e,l
        ld hl,0
        ld b,8
mul:    add hl,hl
        add a,a
        jr nc,mu1
        add hl,de
mu1:    djnz mul
        ld b,(ix+2)
sh2:    srl h
        rr l
        djnz sh2
        dec hl
        ld (ix+5),l             ; the last block
        ld (ix+6),h
        ld a,c                  ; extent mask: block / 1K - 1, or / 2K - 1 with 16-bit numbers
        rrca
        rrca
        rrca
        and 1fh
        inc h
        dec h
        jr z,lg5
        srl a
lg5:    dec a
        ld (ix+4),a
        ld a,(spec+7)           ; the directory's blocks: their bits, and its entries
        ld b,a
        xor a
sh3:    scf
        rra
        djnz sh3
        ld (ix+9),a
        ld (ix+10),0
        ld a,(spec+7)
        ld b,a
        ld l,c
        ld h,0
        add hl,hl
        add hl,hl               ; entries in a block
        ld d,h
        ld e,l
        ld hl,0
sh4:    add hl,de
        djnz sh4
        push hl
        dec hl
        ld (ix+7),l
        ld (ix+8),h
        pop hl
        srl h
        rr l
        srl h
        rr l
        ld (ix+11),l            ; what's checked for a change of disc
        ld (ix+12),h
        ld a,1
        ret

; format, sides, tracks, sectors, size, system tracks, block shift, directory blocks, gaps
pcwstd: db 0,0,40,9,2,1,3,2,2ah,52h
cpcsys: db 1,0,40,9,2,2,3,2,2ah,52h
cpcdat: db 2,0,40,9,2,0,3,2,2ah,52h
