; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Kilobyte's FAT12/FAT16 boot sector (nasm -f bin [-dFAT16] pcboot.asm).
; Written for Kilobyte; it loads a DOS kernel the way FreeDOS's KERNEL.SYS
; expects: the whole file at 0060:0000, entered there with the BIOS boot
; drive in BL. The app fills in the BIOS parameter block (03h-3Dh).
cpu 8086
org 7C00h

SEG_HIGH    equ 1FE0h           ; where this sector moves itself to (just below 160K)
LOADSEG     equ 0060h           ; where the kernel goes
DIRBUF      equ 7E00h           ; one sector of the root directory (in SEG_HIGH)
FATBUF      equ 8000h           ; the FAT sector(s) in use (two for FAT12)
VARS        equ 7B00h           ; variables, below the copy of this sector
rootSec     equ VARS            ; dword: first root directory sector
dataSec     equ VARS+4          ; dword: first data sector
fatCached   equ VARS+8          ; word: FAT sector in FATBUF (FFFFh = none)
rootLeft    equ VARS+10         ; word: root directory sectors still to search

        jmp short start
        nop
oem         db "KILOBYTE"
bytesPerSec dw 512
secPerClus  db 0
reserved    dw 0
fats        db 0
rootEnts    dw 0
sectors16   dw 0
media       db 0
secPerFat   dw 0
secPerTrack dw 0
heads       dw 0
hidden      dd 0
sectors32   dd 0
drive       db 0
            db 0
            db 29h
volId       dd 0
volLabel    db "NO NAME    "
fsType      db "FAT12   "

start:  cli
        cld
        xor ax, ax
        mov ds, ax
        mov si, 7C00h
        mov ax, SEG_HIGH
        mov es, ax
        mov di, si
        mov cx, 256
        rep movsw
        jmp SEG_HIGH:moved
moved:  mov ds, ax
        mov ss, ax
        mov sp, VARS
        sti
        mov [drive], dl
        mov word [fatCached], 0FFFFh

        ; root directory = reserved + FATs * sectors per FAT; data after it
        mov al, [fats]
        cbw
        mul word [secPerFat]
        add ax, [reserved]
        adc dx, 0
        mov [rootSec], ax
        mov [rootSec+2], dx
        mov bx, [rootEnts]
        add bx, 15
        mov cl, 4
        shr bx, cl                  ; root directory sectors
        mov [rootLeft], bx
        add ax, bx
        adc dx, 0
        mov [dataSec], ax
        mov [dataSec+2], dx

        ; look through the root directory for KERNEL.SYS
        mov ax, [rootSec]
        mov dx, [rootSec+2]
nextDir: cmp word [rootLeft], 0
        je notFound
        dec word [rootLeft]
        push ax
        push dx
        mov bx, DIRBUF              ; (ES is still SEG_HIGH from the move)
        call readSector
        mov di, DIRBUF
.entry: cmp byte [di], 0
        je notFound
        push di
        mov si, kernelName
        mov cx, 11
        repe cmpsb
        pop di
        je found
        add di, 32
        cmp di, DIRBUF + 512
        jb .entry
        pop dx
        pop ax
        add ax, 1
        adc dx, 0
        jmp nextDir

found:  mov ax, [di+1Ah]            ; the kernel's first cluster
        mov bx, LOADSEG
        mov es, bx
.cluster:
        push ax
        dec ax                      ; data sector = data + (cluster - 2) * sectors per cluster
        dec ax
        mov cl, [secPerClus]
        xor ch, ch
        mul cx
        add ax, [dataSec]
        adc dx, [dataSec+2]
.sector: xor bx, bx
        call readSector
        mov bx, es
        add bx, 20h                 ; next 512 bytes
        mov es, bx
        add ax, 1
        adc dx, 0
        loop .sector
        pop ax
        call nextCluster
%ifdef FAT16
        cmp ax, 0FFF8h
%else
        cmp ax, 0FF8h
%endif
        jb .cluster
        mov bl, [drive]
        xor bp, bp
        jmp LOADSEG:0

; AX = the cluster after cluster AX (uses FATBUF; keeps ES, CX)
nextCluster:
        push es
        push cx
        push ds
        pop es
%ifdef FAT16
        mov bx, ax
        mov al, ah                  ; FAT sector = cluster / 256
        xor ah, ah
        and bx, 0FFh
        shl bx, 1                   ; offset in it
        call fatSectors
        mov ax, [FATBUF+bx]
%else
        mov bx, ax
        shr bx, 1
        add bx, ax                  ; byte offset = cluster * 3 / 2
        push ax
        mov ax, bx
        mov cl, 9
        shr ax, cl                  ; FAT sector
        and bx, 1FFh
        call fatSectors
        pop cx
        mov ax, [FATBUF+bx]
        test cl, 1
        jz .even
        mov cl, 4
        shr ax, cl
        jmp short .done
.even:  and ax, 0FFFh
.done:
%endif
        pop cx
        pop es
        ret

; Make sure FAT sector AX (and, for FAT12, the next one) is in FATBUF. Keeps BX.
fatSectors:
        cmp ax, [fatCached]
        je .have
        mov [fatCached], ax
        push bx
        push ax
        add ax, [reserved]
        xor dx, dx
        mov bx, FATBUF
        call readSector
%ifndef FAT16
        add ax, 1
        adc dx, 0
        mov bx, FATBUF + 512
        call readSector
%endif
        pop ax
        pop bx
.have:  ret

; Read volume sector DX:AX to ES:BX (CHS, through the BIOS). Keeps all but flags.
readSector:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        add ax, [hidden]
        adc dx, [hidden+2]
        ; sector = LBA mod spt + 1; track = LBA / spt (two-step, the LBA can be over 16 bits)
        xchg ax, di                 ; DI = low word
        mov ax, dx
        xor dx, dx
        div word [secPerTrack]
        mov si, ax                  ; high word of the track
        mov ax, di
        div word [secPerTrack]
        inc dx
        mov cl, dl                  ; sector
        mov dx, si
        div word [heads]            ; AX = cylinder, DX = head
        mov ch, al
        ror ah, 1
        ror ah, 1
        or cl, ah                   ; cylinder bits 8-9 into CL bits 6-7
        mov dh, dl
        mov dl, [drive]
        mov di, 4                   ; tries
.try:   mov ax, 0201h
        push cx
        push dx
        int 13h
        pop dx
        pop cx
        jnc .ok
        xor ax, ax
        int 13h
        dec di
        jnz .try
        jmp notFound
.ok:    pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

notFound:
        mov si, msgFail
error:  lodsb
        or al, al
        jz .wait
        mov ah, 0Eh
        mov bx, 7
        int 10h
        jmp error
.wait:  xor ax, ax
        int 16h
        int 19h

kernelName  db "KERNEL  SYS"
msgFail     db "Can't boot", 13, 10, 0

        times 510 - ($ - $$) db 0
        dw 0AA55h
