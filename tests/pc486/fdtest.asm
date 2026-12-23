; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Floppy boot test, a boot sector: reads the whole disk a track at a time through the BIOS and
; checks that each sector starts with its own number, then writes the last sector and reads it
; back. nasm -DCYLS=80 -DHEADS=2 -DSPT=18; bootfd.py fills the other sectors in.
org 7C00h
    xor ax, ax
    mov ds, ax
    mov ss, ax
    mov sp, 7C00h
    mov ax, 1000h
    mov es, ax
    mov word [lba], 0
    xor cx, cx                  ; ch = cylinder
.cyl:
    xor dx, dx                  ; dh = head, drive A
.head:
    push cx
    push dx
    mov cl, 1
    mov ax, 0200h + SPT
    xor bx, bx
    int 13h
    jc fail
    xor di, di
    mov si, SPT
.chk:
    mov ax, [lba]
    or ax, ax
    jz .skip
    cmp [es:di], ax
    jne fail
.skip:
    inc word [lba]
    add di, 512
    dec si
    jnz .chk
    pop dx
    pop cx
    inc dh
    cmp dh, HEADS
    jb .head
    inc ch
    cmp ch, CYLS
    jb .cyl
    ; the last sector: write and read back
    mov word [es:0], 0A55Ah
    mov cx, ((CYLS - 1) << 8) | SPT
    mov dx, (HEADS - 1) << 8
    mov ax, 0301h
    xor bx, bx
    int 13h
    jc fail
    mov word [es:0], 0
    mov ax, 0201h
    int 13h
    jc fail
    cmp word [es:0], 0A55Ah
    jne fail
    mov si, okmsg
    jmp print
fail:
    mov si, badmsg
print:
    lodsb
    or al, al
    jz $
    out 0E9h, al
    mov ah, 0Eh
    mov bx, 7
    int 10h
    jmp print
okmsg: db "FLOPPY OK", 13, 10, 0
badmsg: db "FLOPPY FAILED", 13, 10, 0
lba: dw 0
times 510 - ($ - $$) db 0
dw 0AA55h
