; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; A CP/M 2.2 BIOS for the Osborne 1. (z80asm; mkdisc.py puts it on the disc.)
; The Osborne's own ROM draws, reads the keyboard and moves sectors; it and the
; hardware take the place of the bottom 16K while they're switched in. This
; does the blocking, and looks after the switching when there's an interrupt.
;
; The disc: 40 tracks of five 1K sectors in double density, or ten of 256 bytes
; in single; three system tracks either way. The ROM loads 7.5K from the first
; sector on to where the CCP says it belongs (its first jump), and goes to the
; BIOS after it.

ccp:    equ 0cc00h
bdos:   equ ccp+0806h
bios:   equ ccp+1600h
dirbuf: equ 0ea00h
hstbuf: equ 0ea80h              ; (the ROM's own buffer when it loads the system)
alva:   equ 0ee80h
alvb:   equ alva+24
csva:   equ alvb+24
csvb:   equ csva+16

; the ROM's routines
rwarm:  equ 0103h               ; load the CCP and BDOS
rvideo: equ 010ch
rlist:  equ 0112h               ; the serial port, out
rhome:  equ 0118h
rread:  equ 0127h               ; B sectors
rwrite: equ 012ah
rlstat: equ 012dh
rsense: equ 0130h               ; the disc's format
rsettk: equ 0184h               ; tell the controller where the head is
rtick:  equ 070bh               ; its interrupt program

; and what it keeps in memory
dmaadr: equ 0ef0fh
sector: equ 0ef14h
track:  equ 0ef15h
drive:  equ 0ef17h
keyon:  equ 0ef59h
key:    equ 0ef5eh              ; the key pressed, or 0
width:  equ 0ef6ch              ; characters to a line, of the 128 there's room for
format: equ 0efd0h              ; bit 0 single density, bits 2 and 3 the sector size
vector: equ 0eff8h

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
        ld hl,bss
        ld de,bss+1
        ld bc,bssend-bss-1
        ld (hl),0
        ldir
        ld hl,isr
        ld (vector),hl
        ld a,52                 ; as wide as the window, so that nothing's out of sight
        ld (width),a
        out (1),a
        ei
        xor a
        ld (3),a
        ld (4),a
        ld a,0ffh
        ld (hstdrv),a
        ld (trka),a
        ld (trkb),a
        ld hl,banner
        call print
        jr go

wboot:  ld sp,mystk
        call flush
wb1:    ld a,0ffh
        ld (hstdrv),a           ; the ROM uses the buffer
        ld (trka),a
        ld (trkb),a
        ld hl,rwarm
        call rom
        ld a,(ccp)              ; (a blank disc reads well enough)
        cp 0c3h
        jr z,go
        ld hl,nosys
        call print
        call conin
        jr wb1

go:     ld a,0c3h
        ld (0),a
        ld (5),a
        ld hl,wboote
        ld (1),hl
        ld hl,bdos
        ld (6),hl
        ld hl,80h
        ld (dma),hl
        ld a,(4)
        and 0fh
        cp 2
        jr c,go1
        xor a
        ld (4),a
go1:    ld a,(4)
        ld c,a
        jp ccp

print:  ld a,(hl)
        or a
        ret z
        push hl
        ld c,a
        call conout
        pop hl
        inc hl
        jr print

; ---------------------------------------------------------------- the ROM
conout: ld hl,rvideo
; its routine at HL, with a stack of ours, as it hides the bottom 16K
rom:    ld (usersp),sp
        ld sp,romstk
        ld a,1
        ld (inrom),a
        out (0),a
        call jphl
        push af
        xor a                   ; (in this order: an interrupt goes by it)
        ld (inrom),a
        out (1),a
        pop af
        ld sp,(usersp)
        ret
jphl:   jp (hl)

; An interrupt, sixty times a second, brings the ROM in by itself. The ROM's
; program reads the keyboard and minds the drives; then back to what was there.
; It turns interrupts on as it returns, and if another's waiting by then that
; one mustn't start all this again on the same stack: isr2 just answers it.
isr:    ld (isrsp),sp
        ld sp,isrstk
        push af
        push hl
        ld hl,isr2
        ld (vector),hl
        call rtick
        di
        ld hl,isr
        ld (vector),hl
        pop hl
        ld a,(inrom)
        or a
        jr nz,is1
        pop af
        ld sp,(isrsp)
        out (1),a
        ei
        ret
is1:    pop af
        ld sp,(isrsp)
        ei
        ret

isr2:   push af
        ld a,(2c00h)
        pop af
        ret

; ---------------------------------------------------------------- the keyboard, and the serial port
const:  ld a,(key)
        or a
        ret z
        ld a,0ffh
        ret
conin:  ld hl,key
ci1:    ld a,(hl)
        or a
        jr z,ci1
        ld (hl),0
        or a
        ret p
        sub 8ah                 ; the cursor keys
        cp 4
        jr nc,ci1
        ld e,a
        ld d,0
        ld hl,arrows
        add hl,de
        ld a,(hl)
        ret
arrows: db 5,4,24,19            ; up, right, down, left, as WordStar has them

list:
punch:  ld hl,rlist
        jr rom
listst: ld hl,rlstat
        jp rom
reader: ld a,1ah
        ret

; ---------------------------------------------------------------- discs
home:   ld bc,0
settrk: ld a,c
        ld (trk),a
        ret
setsec: ld a,c
        ld (sec),a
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
        bit 0,e                 ; seen since the last warm start?
        jr nz,sd3
        push af
        call flush
        ld a,0ffh
        ld (hstdrv),a
        pop af
        ld (drive),a            ; what kind of disc is it?
        ld hl,rhome
        call rom
        jr nz,sdbad
        xor a
        ld (track),a
        ld hl,rsense
        call rom
        jr nz,sdbad
        call geo
        ld (hl),0               ; the head's at track 0
        inc hl
        ld a,(format)
        ld (hl),a
        and 0dh                 ; single density with 256 bytes, or double with 1K
        ld de,dpbsd
        cp 5
        jr z,sd1
        ld de,dpbdd
        cp 0ch
        jr nz,sdbad
sd1:
        ld a,(dsk)
        or a
        ld hl,dpha+10
        jr z,sd2
        ld hl,dphb+10
sd2:    ld (hl),e
        inc hl
        ld (hl),d
sd3:    ld a,(dsk)
        or a
        ld hl,dpha
        ret z
        ld hl,dphb
        ret
sdbad:  ld hl,0
        ret
geo:    ld a,(dsk)              ; HL: this drive's track and format
geo1:   ld hl,trka
        or a
        ret z
        ld hl,trkb
        ret

read:   call place
        call get
        jr nz,rwerr
        call where
        ex de,hl
        ld hl,(dma)
        ex de,hl
        ld bc,128
        ldir
        xor a
        ret
write:  ld a,c
        ld (wtype),a
        call place
        call fresh              ; in a new block, nothing that's on the disc matters
        jr z,wr1
        call get
        jr nz,rwerr
        jr wr2
wr1:    call same
        jr z,wr2
        call flush
        jr nz,rwerr
        call take
wr2:    call where
        ex de,hl
        ld hl,(dma)
        ld bc,128
        ldir
        ld a,1
        ld (dirty),a
        ld a,(wtype)            ; the directory goes out at once
        dec a
        jr z,wr3
        xor a
        ret
wr3:    call flush
        ret z
rwerr:  ld a,1
        or a
        ret

; Z: this record is in a block that has only just come into use, all of whose
; records before it have been written (so the rest needn't be read first)
fresh:  ld a,(wtype)
        cp 2
        jr nz,fr1
        call geo
        inc hl
        bit 0,(hl)
        ld a,8                  ; records to a block
        jr z,fr0
        ld a,16
fr0:    ld (newcnt),a
        ld hl,(trk)             ; (and sec)
        ld (newtrk),hl
        ld a,(dsk)
        ld (newdsk),a
fr1:    ld hl,newcnt
        ld a,(hl)
        or a
        jr z,fr3
        ld a,(newdsk)
        ld b,a
        ld a,(dsk)
        cp b
        jr nz,fr2
        ld hl,(trk)
        ld de,(newtrk)
        or a
        sbc hl,de
        jr nz,fr2
        ld hl,newcnt            ; the next one to expect
        dec (hl)
        call geo
        inc hl
        bit 0,(hl)
        ld c,40
        jr z,fr4
        ld c,20
fr4:    inc d
        ld a,d
        cp c
        jr c,fr5
        ld d,0
        inc e
fr5:    ld (newtrk),de
        xor a
        ret
fr2:    xor a                   ; something else: that's the end of it
        ld (newcnt),a
fr3:    or 1
        ret

; which sector is it in? want: the drive, track and sector
place:  ld a,(dsk)
        ld (want),a
        ld a,(trk)
        ld (want+1),a
        call geo
        inc hl
        bit 0,(hl)
        ld a,(sec)
        jr nz,pl1
        rrca                    ; eight records to 1K
        rrca
        rrca
        and 7
        jr pl2
pl1:    rrca                    ; two to 256 bytes, every other sector
        and 0fh
        add a,a
        cp 10
        jr c,pl2
        sub 9
pl2:    inc a
        ld (want+2),a
        ret
; HL: the record in the buffer
where:  call geo
        inc hl
        bit 0,(hl)
        ld a,(sec)
        jr nz,wh1
        and 7
        jr wh2
wh1:    and 1
wh2:    ld h,a
        ld l,0
        srl h
        rr l
        ld de,hstbuf
        add hl,de
        ret
; Z: the buffer has the sector wanted
same:   ld hl,want
        ld de,hstdrv
        ld b,3
sa1:    ld a,(de)
        cp (hl)
        ret nz
        inc hl
        inc de
        djnz sa1
        ret
take:   ld hl,want
        ld de,hstdrv
        ld bc,3
        ldir
        ret
; bring it in
get:    call same
        ret z
        call flush
        ret nz
        call take
        ld hl,rread
        call hostio
        ret z
        ld a,0ffh
        ld (hstdrv),a
        or a
        ret
; what's been written, to the disc: Z if it's safe
flush:  ld a,(dirty)
        or a
        ret z
        xor a
        ld (dirty),a
        ld hl,rwrite
hostio: push hl                 ; the ROM's routine at HL with the buffer's sector
        ld a,(hstdrv)
        ld hl,drive
        cp (hl)
        ld (hl),a
        push af
        call geo1
        pop af
        inc hl
        ld a,(hl)
        ld (format),a
        dec hl
        push hl
        jr z,hi2                ; (a warm start leaves drive A as it was)
        ld a,(hl)               ; the other drive: its head's elsewhere
        ld (track),a
        cp 0ffh
        jr nz,hi1
        ld hl,rhome
        call rom
        jr hi2
hi1:    ld hl,rsettk
        call rom
hi2:    pop hl
        ld a,(hsttrk)
        ld (track),a
        ld (hl),a
        ld a,(hstsec)
        ld (sector),a
        ld hl,hstbuf
        ld (dmaadr),hl
        ld b,1
        pop hl
        call rom
        or a
        ret

dpha:   dw 0,0,0,0,dirbuf,0,csva,alva
dphb:   dw 0,0,0,0,dirbuf,0,csvb,alvb
dpbdd:  dw 40                   ; 1K blocks, 64 files
        db 3,7,0
        dw 184,63
        db 0c0h,0
        dw 16,3
dpbsd:  dw 20                   ; 2K blocks, 64 files
        db 4,15,1
        dw 45,63
        db 80h,0
        dw 16,3
banner: db 1ah,"CP/M 2.2 (C) 1979 Digital Research",13,10
        db "58K, for the Osborne 1",13,10,0
nosys:  db 13,10,"No system on drive A: press a key",0
codeend:

bss:
trka:   ds 2                    ; drive A's track and format
trkb:   ds 2                    ; and B's
dsk:    ds 1
trk:    ds 1
sec:    ds 1
dma:    ds 2
wtype:  ds 1
dirty:  ds 1
want:   ds 3
hstdrv: ds 1                    ; the buffer's: these three together
hsttrk: ds 1
hstsec: ds 1
newcnt: ds 1                    ; of a new block: records to come, and where (track, record)
newtrk: ds 2
newdsk: ds 1
inrom:  ds 1
usersp: ds 2
isrsp:  ds 2
        ds 24
isrstk: ds 64
romstk: ds 40
mystk:
bssend:
        if bssend > 0ea00h
        error "Too big"
        endif
