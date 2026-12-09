; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Kilobyte Duo master boot record: loads the active partition's boot sector.
cpu 8086
org 0600h
        cli
        xor ax, ax
        mov ss, ax
        mov sp, 7C00h
        mov ds, ax
        mov es, ax
        sti
        cld
        mov si, 7C00h               ; move ourselves out of the way
        mov di, 0600h
        mov cx, 256
        rep movsw
        jmp 0:start
start:  mov si, 07BEh               ; partition table
        mov cx, 4
.find:  cmp byte [si], 80h
        je .found
        add si, 16
        loop .find
        mov si, msgnone
        jmp error
.found: mov di, 5                   ; retries
.read:  mov dh, [si+1]              ; head
        mov cx, [si+2]              ; cylinder / sector
        mov bx, 7C00h
        mov ax, 0201h
        push di
        int 13h
        pop di
        jnc .ok
        xor ax, ax
        int 13h
        dec di
        jnz .read
        mov si, msgerr
        jmp error
.ok:    cmp word [7DFEh], 0AA55h
        jne .bad
        jmp 0:7C00h                 ; DL = drive, DS:SI = partition entry
.bad:   mov si, msgnosys
error:  lodsb
        or al, al
        jz $
        mov ah, 0Eh
        mov bx, 7
        int 10h
        jmp error
msgnone:  db 'No active partition', 0
msgerr:   db 'Error loading operating system', 0
msgnosys: db 'Missing operating system', 0
        times 446 - ($ - $$) db 0
