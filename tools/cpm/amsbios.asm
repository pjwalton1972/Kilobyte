; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; The part of a CP/M BIOS that's the same for the Amstrad PCW and the Spectrum
; +3: warm starts, the console's buffer, and discs in 512-byte sectors on a
; uPD765. (Included by pcw.asm and plus3.asm.) They supply:
;   cons     the console's program: cons+3 draws C, cons+6 is amslogin.asm
;   scrbnk   brings it, and the CCP and BDOS's copy, into the memory map
;   tpa      brings CP/M's memory back
;   mread, mwrite   drive M:
;   xfer     a sector to (carry) or from HL, and results after it
;   seekwt   waits until a seek may have ended
;   motoron, fdout, fdin

wboot:  di
        ld sp,stack
        call flush
        xor a
        ld (hstval),a
        im 2
go:     call scrbnk             ; the CCP and BDOS, from their copy
        ld hl,saved
        ld de,ccp
        ld bc,1600h
        ldir
        call tpa
        ld a,0c3h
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
        cp 12
        jr z,go1
        ld c,0
go1:    ei
        jp ccp

conout: ld (usersp),sp
        ld sp,stack
        call scrbnk
        call cons+3
        call tpa
        ld sp,(usersp)
        ret

const:  ld a,(keysin)
        or a
        ret z
        ld a,0ffh
        ret

conin:  push hl
ck1:    ld a,(keysin)
        or a
        jr z,ck1
        push de
        di
        dec a
        ld (keysin),a
        ld hl,keybuf
        ld d,(hl)
        push bc
        ld b,0
        ld c,a
        push de
        ld de,keybuf
        inc hl
        or a
        jr z,ck2
        ldir
ck2:    pop de
        pop bc
        ld a,(keysin)           ; (the ones waiting have moved up)
        ei
        ld a,d
        pop de
        pop hl
        ret

home:   ld a,(hstdrt)
        or a
        jr nz,hm1
        ld (hstval),a           ; the disc may have been changed
hm1:    ld bc,0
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

seldsk: ld a,c
        ld hl,dphm
        cp 12
        jr z,sd9
        ld hl,0
        cp 2
        ret nc
        bit 0,e
        jr nz,sd8
        ; its first use since the last warm start: what's in the drive?
        push bc
        ld (usersp),sp
        ld sp,stack
        call flush
        ld a,c
        ld hl,dpba
        or a
        jr z,sd1
        ld hl,dpbb
sd1:    ld (curdpb),hl
        ld (hdrv),a
        xor a
        ld (hstval),a
        call scrbnk
        call cons+6
        ld d,a
        call tpa
        ld a,d
        ld sp,(usersp)
        pop bc
        or a
        ld hl,0
        ret z
        call geom               ; its geometry kept
        ex de,hl
        ld hl,dstep
        push bc
        ld bc,3
        ldir
        pop bc
sd8:    ld a,c
        ld hl,dpha
        or a
        jr z,sd9
        ld hl,dphb
sd9:    ld a,c
        ld (dsk),a
        ret

geom:   ld a,(hdrv)             ; HL: where the drive's double step, sides and first sector are kept
        ld hl,geoa
        or a
        ret z
        ld hl,geob
        ret

read:   ld (usersp),sp
        ld sp,stack
        ld a,(dsk)
        cp 12
        jp z,mread
        call getsec
        jr nz,rdone
        ld de,(dma)
        ld bc,128
        ldir
        xor a
rdone:  ld sp,(usersp)
        ret

write:  ld (usersp),sp
        ld sp,stack
        ld a,(dsk)
        cp 12
        jp z,mwrite
        ld a,c
        ld (wtype),a
        call getsec
        jr nz,rdone
        ex de,hl
        ld hl,(dma)
        ld bc,128
        ldir
        ld a,1
        ld (hstdrt),a
        ld a,(wtype)
        dec a                   ; a directory entry goes to the disc now
        call z,flush
        jr z,rdone              ; (flush: Z and A=0 if all went well)
        ld a,(wtype)
        dec a
        ld a,1
        jr z,rdone
        xor a
        jr rdone

; The sector with this record in the buffer, and HL at the record. NZ and A=1
; if it can't be read.
getsec: ld a,(trk)
        ld d,a
        ld a,(sec)
        rrca
        rrca
        and 3fh
        ld e,a
        ld a,(dsk)
        ld c,a
        ld a,(hstval)
        or a
        jr z,gs1
        ld a,(hdrv)
        cp c
        jr nz,gs1
        ld hl,(hstsec)
        or a
        sbc hl,de
        jr z,gs2
gs1:    push bc
        push de
        call flush
        pop de
        pop bc
        ret nz
        xor a
        ld (hstval),a
        ld (hstsec),de
        ld a,c
        ld (hdrv),a
        push de
        call geom
        ld de,dstep
        ld bc,3
        ldir
        pop de
        inc e
        call rdsec
        ret nz
        ld a,1
        ld (hstval),a
gs2:    ld a,(sec)
        and 3
        ld h,a
        ld l,0
        srl h
        rr l
        ld de,hstbuf
        add hl,de
        xor a
        ret

flush:  ld a,(hstdrt)
        or a
        ret z
        xor a
        ld (hstdrt),a
        push bc
        ld de,(hstsec)
        inc e
        ld a,45h                ; write
        call rwsec
        pop bc
        ret

; Sector E (from 1) of track D of the drive hdrv, into the buffer. NZ and A=1
; if it can't be done.
rdsec:  ld a,46h                ; read
rwsec:  ld (fcmd),a
        ld a,1
        ld (busy),a
        call spin
        ld b,10
rw1:    push bc
        push de
        call once
        pop de
        pop bc
        jr z,rw2
        ld a,b
        cp 5
        call z,recal
        djnz rw1
        ld a,1
rw2:    push af
        xor a
        ld (busy),a
        pop af
        or a
        ret

once:   call place              ; C: head and drive; D: cylinder
        ld a,d
        call seek
        di
        ld a,(fcmd)
        call fdout
        ld a,c
        call fdout
        ld a,d
        call fdout
        ld a,c
        rrca
        rrca
        and 1
        call fdout
        ld a,(secbas)
        add a,e
        ld e,a
        call fdout
        ld a,2
        call fdout
        ld a,e
        call fdout
        ld a,2ah
        call fdout
        ld a,0ffh
        call fdout
        ld hl,hstbuf
        ld a,(fcmd)
        rrca
        call xfer
        call results
        ei
        ld a,(result)
        and 0c8h
        ret z
        and 8                   ; not ready
        ret nz
        ld a,(result+1)         ; "end of cylinder" is how it ends where nothing
        sub 80h                 ; can say when to stop
        ret
; the next sector's name on track D, into result. NZ if there's none.
readid: ld a,1
        ld (busy),a
        call spin
        ld a,(hdrv)
        ld c,a
        ld a,d
        call seek1
        di
        ld a,4ah
        call fdout
        ld a,c
        call fdout
        call results
        ei
        xor a
        ld (busy),a
        ld a,(result)
        and 0c0h
        ret

; track D as a cylinder, and the head and drive in C
place:  ld a,(hdrv)
        ld c,a
        ld a,(sides)
        or a
        ret z
        srl d
        ret nc
        set 2,c
        ret

seek:   ld l,a                  ; cylinder A, twice as far if it's a 40-track disc in an 80-track drive
        ld a,(dstep)
        or a
        ld a,l
        jr z,seek1
        add a,a
seek1:  push af
        ld a,0fh
        call fdout
        ld a,c
        call fdout
        pop af
        call fdout
sk1:    call seekwt
        ld a,8                  ; sense interrupt status
        call fdout
        call fdin
        ld l,a
        cp 80h
        jr z,sk1
        call fdin
        bit 5,l
        jr z,sk1
        ld hl,2500              ; the head settles
sk2:    dec hl
        ld a,h
        or l
        jr nz,sk2
        ret
recal:  push bc
        push de
        ld a,7
        call fdout
        ld a,(hdrv)
        call fdout
        call sk1
        pop de
        pop bc
        ret

spin:   ld a,(motor)            ; the motors on, with time to get up to speed
        ld hl,0fa01h
        ld (motor),hl
        or a
        ret nz
        call motoron
        ld hl,0
sp1:    dec hl
        ex (sp),hl
        ex (sp),hl
        ld a,h
        or l
        jr nz,sp1
        ret

results:
        push hl
        push bc
        ld hl,result
        ld b,7
rs1:    call fdin
        ld (hl),a
        inc hl
        djnz rs1
        pop bc
        pop hl
        ret
