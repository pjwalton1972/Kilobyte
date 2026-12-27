; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; A CP/M 2.2 BIOS for the Exidy Sorcerer with its Micropolis drives, for up to
; four of them. (z80asm; mkdisc.py puts it on the disc.) It uses the hardware
; itself, not the Sorcerer's monitor. RAM goes up to BBFFh; the disc
; controller's boot ROM is at BC00h and the controller at BE00h, the screen at
; F080h and the characters after 7Fh at FC00h.
;
; The disc is Exidy CP/M's: 77 tracks of 16 hard sectors, each FFh, the track,
; the sector, ten nulls, 256 bytes, and all of those but the first added up,
; carries and all. Every fifth sector is the next. Two system tracks: the boot
; ROM loads sector 0 where its last two bytes say, and goes to its data; that
; brings in the rest.

ccp:    equ 9a00h
bdos:   equ ccp+0806h
bios:   equ ccp+1600h
ramtop: equ 0bc00h
loadat: equ 8000h               ; sector 0
rows:   equ 30
cols:   equ 64
screen: equ 0f080h

; the disc controller
dcmd:   equ 0be00h              ; out: 20h + a drive, 60h or 61h a step out or in, 80h write;
dsec:   equ 0be00h              ; in: the sector, and 80h as it starts
dstat:  equ 0be01h              ; 3 the drive, 4 none, 8 track 0, 10h write protected, 20h selected, 80h ready
ddata:  equ 0be02h

; ================================================================ sector 0
        org loadat+12
        di
        ld sp,loadat
        ld hl,ccp
        ld de,1                 ; D the track, E which sector next, in order
bt1:    ld a,e
        add a,a
        add a,a
        add a,e
        and 15
        ld c,a
bt2:    push hl
        push de
        call bread
        pop de
        jr z,bt3
        pop hl
        jr bt2
bt3:    pop af
        inc e
        ld a,e
        cp 16
        jr nz,bt1
        ld e,0
        inc d
        ld a,d
        cp 2
        jp z,bios
        ld a,61h                ; on to track 1
        ld (dcmd),a
        ld bc,3000
bt4:    dec bc
        ld a,b
        or c
        jr nz,bt4
        jr bt1
; sector C to HL, which goes up; Z if it's good
bread:  ld a,(dsec)
        bit 7,a
        jr z,bread
        and 15
        cp c
        jr nz,bread
br1:    ld a,(dstat)
        or a
        jp p,br1
        ld de,ddata
        ld a,(de)
        ld b,12
        xor a
        ld c,a
br2:    ld a,(de)
        adc a,c
        ld c,a
        djnz br2
br3:    ld a,(de)
        ld (hl),a
        inc hl
        adc a,c
        ld c,a
        djnz br3
        ld a,(de)
        cp c
        ret
banner: db "CP/M 2.2 (C) 1979 Digital Research",13,10
        db "46K, for the Exidy Sorcerer",13,10,0
        ds loadat+12+254-$
        dw loadat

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

boot:   di
        ld sp,stack
        ld hl,bss
        ld de,bss+1
        ld bc,bssend-bss-1
        ld (hl),0
        ldir
        ld a,1
        ld (curson),a
        ld (wrap),a
        call chars
        call clears
        call showc
        call alloff
        xor a
        ld (3),a
        ld (4),a
        ld hl,banner
        call print
        jr go

; Warm start: the CCP and BDOS again, from drive A
wboot:  ld sp,stack
        call flush
wb0:    call alloff
        call chars              ; (games have their own)
        xor a
        ld (hstdrv),a
        ld hl,ccp
        ld de,1
wb1:    push hl
        push de
        ld a,d
        ld (hsttrk),a
        ld a,e
        call skew
        ld (hstsec),a
        call rdhst
        pop bc
        pop de
        jr nz,wberr
        push bc
        ld hl,hstbuf
        ld bc,256
        ldir
        ex de,hl
        pop de
        inc e
        bit 4,e
        jr z,wb2
        ld de,100h
wb2:    ld a,h
        cp bios/256
        jr c,wb1
        ld a,0ffh
        ld (hstdrv),a
        ld a,(ccp)              ; (a blank disc reads well enough)
        cp 0c3h
        jr z,go
wberr:  ld hl,nosys
        call print
        call conin
        jr wb0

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
        cp 4
        jr c,go1
        xor a
        ld (4),a
go1:    ld a,(4)
        ld c,a
        jp ccp

alloff: ld hl,trktab            ; nothing's known of the drives' heads or the buffer
        ld b,5
ao1:    ld (hl),0ffh
        inc hl
        djnz ao1
        ret

print:  ld a,(hl)
        or a
        ret z
        ld c,a
        push hl
        call conout
        pop hl
        inc hl
        jr print

; ---------------------------------------------------------------- the screen
; Characters 80h to BFh are the Sorcerer's own graphics; C0h to FFh, a program's
; to draw, start as 20h to 5Fh in inverse, for the cursor and inverse writing.
chars:  ld hl,0edfeh            ; (where the monitor has them)
        ld de,0fc00h
        ld bc,512
        ldir
        ld hl,0f900h
        ld bc,512
ch1:    ld a,(hl)
        cpl
        ld (de),a
        inc hl
        inc de
        dec bc
        ld a,b
        or c
        jr nz,ch1
        ret

conout: call hidec
        call putc1
showc:  ld a,(curson)
        or a
        ret z
        call cell
        ld a,(hl)
        ld (was),a
        ld (at),hl
        call invert
        cp (hl)
        jr nz,sc1
        ld a,'_'                ; one with no inverse
sc1:    ld (hl),a
        ret
hidec:  ld hl,(at)
        ld a,h
        or a
        ret z
        ld a,(was)
        ld (hl),a
        ld h,0
        ld (at),hl
        ret

; A in inverse, as far as there are any: capitals for the small letters
invert: cp 20h
        ret c
        cp 80h
        ret nc
        cp 60h
        jr c,iv0
        sub 20h
iv0:    add a,0a0h
        ret

putc1:  ld a,(escst)
        or a
        jp nz,escape
        ld a,c
        cp 32
        jr nc,pr1
        ld hl,montab            ; the monitor's own codes, then the usual ones
        ld b,6
pc1:    cp (hl)
        inc hl
        jr z,pc2
        inc hl
        inc hl
        djnz pc1
        jp control
pc2:    ld a,(hl)
        inc hl
        ld h,(hl)
        ld l,a
        jp (hl)
pr1:    cp 7fh
        ret z
        ld hl,inv
        inc (hl)
        dec (hl)
        call nz,invert
        push af
        ld a,(col)
        cp cols
        jr c,pr2
        xor a                   ; the last one filled the line
        ld (col),a
        call linefd
pr2:    call cell
        pop af
        ld (hl),a
        ld hl,col
        inc (hl)
        ld a,(hl)
        cp cols
        ret c
        ld a,(wrap)
        or a
        ret nz
        ld (hl),cols-1
        ret
montab: db 12
        dw clears
        db 23
        dw cup
        db 26
        dw cdown
        db 1
        dw backsp
        db 19
        dw cright
        db 17
        dw home1

cell:   ld a,(row)              ; HL: the cursor's place
        call rowadr
        ld a,(col)
        cp cols
        jr c,ce1
        ld a,cols-1
ce1:    add a,l
        ld l,a
        ret nc
        inc h
        ret
rowadr: ld l,a                  ; HL: row A
        ld h,0
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        push de
        ld de,screen
        add hl,de
        pop de
        ret
bell:   ret                     ; (the speaker's the printer's port)

        include "vt52.asm"

delln:  xor a
        ld (col),a
        ld a,(row)
        jr up1
scrlup: xor a
up1:    ld b,a                  ; from row A, each row the one below
        ld a,rows-1
        sub b
        jr z,up2
        push af
        ld a,b
        call rowadr
        pop af
        call bytes
        ld d,h
        ld e,l
        push bc
        ld bc,cols
        add hl,bc
        pop bc
        ldir
up2:    ld a,rows-1
clrrow: call rowadr
        ld b,cols
blank:  ld (hl),20h
        inc hl
        djnz blank
        ret
bytes:  push hl                 ; BC: A rows of them
        call rowadr
        ld bc,screen
        or a
        sbc hl,bc
        ld b,h
        ld c,l
        pop hl
        ret
revlf:  ld a,(row)
        or a
        jp nz,cup
        jr in1
insln:  xor a
        ld (col),a
in1:    ld a,(row)              ; from the bottom, each row the one above
        ld b,a
        ld a,rows-1
        sub b
        jr z,in2
        call bytes
        ld hl,screen+rows*cols-1
        ld de,screen+rows*cols-1
        push bc
        ld bc,-cols
        add hl,bc
        pop bc
        lddr
in2:    ld a,(row)
        jr clrrow
left:   ld a,(col)              ; B: characters from the cursor on
        cp cols
        jr c,le1
        ld a,cols-1
le1:    ld b,a
        ld a,cols
        sub b
        ld b,a
        ret
cleol:  call cell
        call left
        jr blank
clbol:  call left
        ld a,cols+1
        sub b
        ld b,a
        ld a,(row)
        call rowadr
        jr blank
delch:  call cell
        call left
        dec b
        jr z,dc1
        ld c,b
        ld b,0
        ld d,h
        ld e,l
        inc hl
        ldir
        ex de,hl
dc1:    ld (hl),20h
        ret

; ---------------------------------------------------------------- the keyboard
const:  ld a,(keych)
        or a
        call z,scan
        ld a,(keych)
        or a
        ret z
        ld a,0ffh
        ret
conin:  call const
        jr z,conin
        ld hl,keych
        ld a,(hl)
        ld (hl),0
        ret

; Look at the keys: one that's gone down, or been held a while, into keych
scan:   ld hl,prev
        ld e,0
sn1:    ld a,e
        out (0feh),a
        in a,(0feh)
        cpl
        and 1fh
        ld d,a
        ld a,(hl)
        cpl
        ld (hl),d
        and d
        ld d,a
        jr nz,newkey
sn4:    inc hl
        inc e
        bit 4,e
        jr z,sn1
        ld a,(rptrow)           ; is the last one still down?
        out (0feh),a
        in a,(0feh)
        ld b,a
        cpl
        ld hl,rptbit
        and (hl)
        ret z
        ld hl,blankd            ; count the screen's frames
        ld a,b
        and 20h
        cp (hl)
        ld (hl),a
        ret z
        or a
        ret nz
        ld hl,rptcnt
        dec (hl)
        ret nz
        ld (hl),3
        ld a,(rptch)
        ld (keych),a
        ret
newkey: ld bc,700               ; is it still, a little later?
nk1:    dec bc
        ld a,b
        or c
        jr nz,nk1
        in a,(0feh)
        cpl
        and d
        jr z,sn4
        ld c,-1
nk2:    inc c
        rrca
        jr nc,nk2
        ld a,1
        ld b,c
        inc b
        jr nk4
nk3:    add a,a
nk4:    djnz nk3
        ld (rptbit),a
        ld a,e
        ld (rptrow),a
        ld a,30
        ld (rptcnt),a
        ld a,e                  ; five keys to a row
        add a,a
        add a,a
        add a,e
        add a,c
        ld c,a
        xor a
        out (0feh),a
        in a,(0feh)
        cpl
        ld e,a                  ; 2 GRAPHIC, 4 CTRL, 8 SHIFT LOCK, 10h SHIFT
        ld b,0
        ld hl,keytab
        bit 4,e
        jr z,nk5
        ld hl,shftab
nk5:    add hl,bc
        ld a,(hl)
        or a
        jr z,nk8                ; (the shifts by themselves)
        bit 3,e
        jr z,nk6
        cp 'a'
        jr c,nk6
        cp 'z'+1
        jr nc,nk6
        and 5fh
nk6:    bit 2,e
        jr z,nk7
        cp 40h
        jr c,nk7
        and 1fh
nk7:    bit 1,e
        jr z,nk8
        or 80h
nk8:    ld (rptch),a
        ld (keych),a
        ret
keytab: db 27,0,0,0,0,    12,0," ",0,27
        db "xzaq1","cdsw2","fre43","bvgt5","mnhy6","kiju7",",lo98","/.;p0"
        db 92,"@][:","_",13,10,"^-","+*/- ","01487",".2569",0,0,0,"=3"
shftab: db 3,0,0,0,0,     12,0," ",0,27
        db "XZAQ!","CDSW",34,"FRE$#","BVGT%","MNHY&","KIJU'","<LO)(","?>+P0"
        db "|`}{*",8,13,10,"~=","+*/- ","01",19,5,"7",".",24,"5",4,"9",0,0,0,"=3"

; ---------------------------------------------------------------- the printer, and the serial port
list:   call listst
        jr z,list
        ld a,c
        or 80h
        out (0ffh),a
        and 7fh
        out (0ffh),a
        or 80h
        out (0ffh),a
        ret
listst: in a,(0ffh)
        cpl
        and 80h
        ret z
        ld a,0ffh
        ret
punch:  ld a,0c0h               ; the UART on the serial side, at 1200
        out (0feh),a
pu1:    in a,(0fdh)
        rrca
        jr nc,pu1
        ld a,c
        out (0fch),a
        ret
reader: ld a,0c0h               ; what comes, or the end of the file if nothing does
        out (0feh),a
        ld bc,0
        ld e,4
re1:    in a,(0fdh)
        bit 1,a
        jr nz,re2
        dec bc
        ld a,b
        or c
        jr nz,re1
        dec e
        jr nz,re1
        ld a,1ah
        ret
re2:    in a,(0fch)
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
        cp 4
        ret nc
        ld (dsk),a
        bit 0,e
        jr nz,sd1
        push bc
        call isit               ; first time: is there a disc there?
        pop bc
        ld hl,0
        ret nz
sd1:    ld a,c
        add a,a
        add a,a
        add a,a
        add a,a
        ld c,a
        ld b,0
        ld hl,dph0
        add hl,bc
        ret
isit:   call flush
        ld a,0ffh
        ld (hstdrv),a
        ld a,(dsk)
        jp select

read:   call place
        call get
        jr nz,rwerr
        call where
        ld de,(dma)
        ld bc,128
        ldir
        xor a
        ret
write:  ld a,c
        ld (wtype),a
        call place
        call fresh              ; in a new block, nothing that's on the disc matters
        jr z,wt1
        call get
        jr nz,rwerr
        jr wt2
wt1:    call same
        jr z,wt2
        call flush
        jr nz,rwerr
        call take
wt2:    call where
        ex de,hl
        ld hl,(dma)
        ld bc,128
        ldir
        ld a,1
        ld (dirty),a
        ld a,(wtype)            ; the directory goes out at once
        dec a
        jr z,wt3
        xor a
        ret
wt3:    call flush
        ret z
rwerr:  ld a,1
        or a
        ret

; which sector is it in? want: the drive, track and sector
place:  ld a,(dsk)
        ld (want),a
        ld a,(trk)
        ld (want+1),a
        ld a,(sec)
        rrca
        and 15
        call skew
        ld (want+2),a
        ret
skew:   ld b,a
        add a,a
        add a,a
        add a,b
        and 15
        ret
where:  ld a,(sec)              ; HL: the record in the buffer
        ld hl,hstbuf
        rrca
        ret nc
        ld de,128
        add hl,de
        ret
same:   ld hl,want              ; Z: the buffer has the sector wanted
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
get:    call same               ; bring it in
        ret z
        call flush
        ret nz
        call take
        call rdhst
        ret z
        ld a,0ffh
        ld (hstdrv),a
        or a
        ret

; Z: this record is in a block that has only just come into use, all of whose
; records before it have been written (so the rest needn't be read first)
fresh:  ld a,(wtype)
        cp 2
        jr nz,fr1
        ld a,16
        ld (newcnt),a
        ld hl,(trk)             ; (and sec)
        ld (newtrk),hl
        ld a,(dsk)
        ld (newdsk),a
fr1:    ld a,(newcnt)
        or a
        jr z,fr3
        ld hl,(newdsk)
        ld a,(dsk)
        cp l
        jr nz,fr2
        ld hl,(trk)
        ld de,(newtrk)
        or a
        sbc hl,de
        jr nz,fr2
        ld hl,newcnt            ; the next one to expect
        dec (hl)
        inc d
        bit 5,d
        jr z,fr4
        ld d,0
        inc e
fr4:    ld (newtrk),de
        xor a
        ret
fr2:    xor a
        ld (newcnt),a
fr3:    or 1
        ret

; what's been written, to the disc: Z if it's safe
flush:  ld a,(dirty)
        or a
        ret z
        xor a
        ld (dirty),a
        ld a,1
        jr hostio
rdhst:  xor a
hostio: ld (op),a
        ld a,10
        ld (tries),a
hi1:    call once
        ret z
        ld hl,tries
        dec (hl)
        ld a,(hl)
        jr z,hi2
        cp 5                    ; find track 0 again, half way
        call z,lost
        jr hi1
hi2:    or 1
        ret
lost:   call trkof
        ld (hl),0ffh
        ret
trkof:  ld a,(hstdrv)
        ld e,a
        ld d,0
        ld hl,trktab
        add hl,de
        ret

; Drive A: Z if it's there with a disc in
select: or 20h
        ld b,a
        call sl1
        ret z
        ld a,b
        ld (dcmd),a
        ld a,130                ; its motor gets up to speed
        call wait
sl1:    ld a,(dstat)
        and 27h
        cp b
        ret
wait:   ld c,0                  ; A sixty-fourths of a tenth of a second, or so
wa1:    dec c
        jr nz,wa1
        dec a
        jr nz,wait
        ret

; one go at it: Z if it worked
once:   ld a,(hstdrv)
        call select
        ret nz
        call trkof
        ld a,(hl)
        inc a
        jr nz,on2
on1:    ld a,(dstat)            ; back to track 0
        and 8
        jr nz,on0
        ld a,60h
        call step
        jr on1
on0:    ld (hl),0
on2:    ld a,(hsttrk)
        cp (hl)
        jr z,on4
        ld a,61h
        jr nc,on3
        dec (hl)
        dec (hl)
        ld a,60h
on3:    inc (hl)
        call step
        jr on2
on4:    ld a,(op)
        or a
        jr nz,wrsec

        ld a,(hstsec)           ; read it
        call sector
        ret nz
        ld hl,hdr
        ld de,ddata
        ld a,(de)               ; the FFh
        ld b,134                ; two at a time
        xor a
        ld c,a
rs1:    ld a,(de)
        ld (hl),a
        inc hl
        adc a,c
        ld c,a
        ld a,(de)
        ld (hl),a
        inc hl
        adc a,c
        ld c,a
        djnz rs1
        ld a,(de)
        cp c
        ret nz
        ld hl,(hdr)
        ld a,(hstsec)
        cp h
        ret nz
right:  ld a,(hsttrk)           ; Z: L is the track it should be
        cp l
        ret z
        call lost
        or 1
        ret

wrsec:  ld a,(dstat)
        and 10h                 ; write protected
        ret nz
        ld a,0ffh               ; whichever's next: is this the right track? (A disc
        call sector             ; may have been changed)
        ret nz
        ld a,(ddata)
        ld a,(ddata)
        ld l,a
        call right
        ret nz
        ld hl,hdr
        ld a,(hsttrk)
        ld (hl),a
        inc hl
        ld a,(hstsec)
        ld (hl),a
        ld b,10
ws1:    inc hl
        ld (hl),0
        djnz ws1
        ld a,(hstsec)
        call start
        ret nz
        ld a,80h
        ld (dcmd+1),a
        call ready
        ret nz
        ld hl,hdr
        ld de,ddata
        ld a,0ffh
        ld (de),a
        ld b,134
        xor a
        ld c,a
ws2:    ld a,(hl)
        ld (de),a
        inc hl
        adc a,c
        ld c,a
        ld a,(hl)
        ld (de),a
        inc hl
        adc a,c
        ld c,a
        djnz ws2
        ld a,c
        ld (de),a
        ld a,0ffh               ; until it's gone by

; wait for sector A (FFh: the next) to start: Z if it does
start:  ld (wsec),a
        ld bc,0
st1:    dec bc
        ld a,b
        or c
        jr z,none
        ld a,(dsec)
        bit 7,a
        jr z,st1
        and 15
        ld e,a
        ld a,(wsec)
        inc a
        ret z
        dec a
        cp e
        jr nz,st1
        ret
; and for its first byte
sector: call start
        ret nz
ready:  ld bc,0
rd1:    dec bc
        ld a,b
        or c
        jr z,none
        ld a,(dstat)
        or a
        jp p,rd1
        xor a
        ret
none:   or 1
        ret
step:   ld (dcmd),a
        ld a,16
        jp wait

dph0:   dw 0,0,0,0,dirbuf,dpb,csv0,alv0
        dw 0,0,0,0,dirbuf,dpb,csv0+32,alv0+19
        dw 0,0,0,0,dirbuf,dpb,csv0+64,alv0+38
        dw 0,0,0,0,dirbuf,dpb,csv0+96,alv0+57
dpb:    dw 32                   ; 2K blocks, 128 files, two system tracks
        db 4,15,0
        dw 149,127
        db 0c0h,0
        dw 32,2
nosys:  db 13,10,"No system on drive A: press a key",0
codeend:

; ---------------------------------------------------------------- not on the disc
bss:
trktab: ds 4                    ; where each drive's head is (FFh: no idea)
hstdrv: ds 1                    ; the buffer's: these three together (and after trktab: alloff)
hsttrk: ds 1
hstsec: ds 1
row:    ds 1                    ; (row and col together)
col:    ds 1
savpos: ds 2
escst:  ds 1
escrow: ds 1
inv:    ds 1
under:  ds 1                    ; (there's no underlining)
wrap:   ds 1
curson: ds 1
was:    ds 1                    ; what's under the cursor
at:     ds 2                    ; and where that is
keych:  ds 1
prev:   ds 16
rptrow: ds 1
rptbit: ds 1
rptch:  ds 1
rptcnt: ds 1
blankd: ds 1
dsk:    ds 1
trk:    ds 1                    ; (trk and sec together)
sec:    ds 1
dma:    ds 2
wtype:  ds 1
dirty:  ds 1
want:   ds 3
newcnt: ds 1
newtrk: ds 2
newdsk: ds 1
op:     ds 1
tries:  ds 1
wsec:   ds 1
alv0:   ds 76
csv0:   ds 128
dirbuf: ds 128
hdr:    ds 12
hstbuf: ds 256
        ds 64
stack:
bssend:
        if bssend > ramtop
        error "Too big"
        endif
