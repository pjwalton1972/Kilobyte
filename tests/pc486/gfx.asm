; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Graphics test: mode 13h, mode 12h (planar), mode X (unchained 320x240), VBE 101h banked.
org 100h
start:
    ; ---- mode 13h: vertical colour bars, horizontal gradient band
    mov ax, 13h
    int 10h
    mov ax, 0A000h
    mov es, ax
    xor di, di
    mov cx, 200
.row13:
    push cx
    mov cx, 320
    xor bx, bx
.col13:
    mov al, bl
    stosb
    inc bx
    loop .col13
    pop cx
    loop .row13
    call wait1s
    ; ---- mode 12h: 16 colour stripes using write mode 2
    mov ax, 12h
    int 10h
    mov dx, 3CEh
    mov ax, 0205h      ; write mode 2
    out dx, ax
    xor di, di
    mov cx, 480
    xor si, si
.row12:
    push cx
    mov cx, 80
    mov ax, si
    shr ax, 5          ; colour changes every 32 lines
    and al, 15
.col12:
    mov ah, [es:di]    ; load latches
    mov [es:di], al
    inc di
    loop .col12
    inc si
    pop cx
    loop .row12
    mov dx, 3CEh
    mov ax, 0005h
    out dx, ax
    call wait1s
    ; ---- mode X: 320x240 unchained, diagonal pattern
    mov ax, 13h
    int 10h
    mov dx, 3C4h
    mov ax, 0604h      ; chain 4 off
    out dx, ax
    mov dx, 3D4h
    mov ax, 0E317h     ; byte mode
    out dx, ax
    mov ax, 0014h      ; dword off
    out dx, ax
    ; 240 lines: vertical timing for 480
    mov ax, 2C11h
    out dx, ax         ; unlock CR0-7
    mov ax, 0D06h
    out dx, ax
    mov ax, 3E07h
    out dx, ax
    mov ax, 0EA10h
    out dx, ax
    mov ax, 0AC11h
    out dx, ax
    mov ax, 0DF12h
    out dx, ax
    mov ax, 0E715h
    out dx, ax
    mov ax, 0616h
    out dx, ax
    mov dx, 3C2h
    mov al, 0E3h
    out dx, al
    ; draw: pixel (x,y) colour = (x+y) & 255
    xor bp, bp         ; y
.rowx:
    xor bx, bx         ; x
.colx:
    mov cx, bx
    and cl, 3
    mov ah, 1
    shl ah, cl
    mov al, 2
    mov dx, 3C4h
    out dx, ax         ; map mask
    mov ax, bp
    mov dx, 80
    mul dx
    mov di, bx
    shr di, 2
    add di, ax
    mov ax, bx
    add ax, bp
    mov [es:di], al
    inc bx
    cmp bx, 320
    jb .colx
    inc bp
    cmp bp, 240
    jb .rowx
    call wait1s
    ; ---- VBE mode 101h (640x480x256), banked window
    mov ax, 4F02h
    mov bx, 101h
    int 10h
    mov [vbeok], ax
    xor dx, dx         ; bank
.bank:
    push dx
    mov ax, 4F05h
    xor bx, bx
    int 10h
    pop dx
    xor di, di
    mov cx, 32768
.fill:
    mov ax, di
    shr ax, 1
    add al, dl
    add al, dl
    stosb
    stosb
    sub cx, 1
    jnz .fill
    inc dx
    cmp dx, 5
    jb .bank
    call wait1s
    ; back to text
    mov ax, 3
    int 10h
    mov ah, 9
    mov dx, msg
    int 21h
    mov ax, [vbeok]
    call hex
    mov ah, 4Ch
    int 21h

wait1s:
    push es
    xor ax, ax
    mov es, ax
    mov ax, [es:46Ch]
    add ax, 18
.w: cmp ax, [es:46Ch]
    jne .w
    pop es
    mov ax, 0A000h
    mov es, ax
    ret

hex:
    mov cx, 4
.h: rol ax, 4
    push ax
    and al, 15
    add al, '0'
    cmp al, '9'
    jbe .p
    add al, 7
.p: mov dl, al
    mov ah, 2
    int 21h
    pop ax
    loop .h
    ret

msg db 'GFX done, VBE set returned $'
vbeok dw 0
