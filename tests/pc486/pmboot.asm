; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Floppy boot sector that loads a flat 32-bit program (up to 60K, from the second sector on) at
; 10000h and runs it in protected mode, flat segments, interrupts off, stack at 90000h.
; nasm -DSECTORS=n pmboot.asm; then append the program and pad to 1.44 MB (mkpm.sh does it all).
org 7C00h
    cli
    xor ax, ax
    mov ds, ax
    mov ss, ax
    mov sp, 7C00h
    sti
    mov si, 1                   ; the sector, from 0
    mov bx, 1000h
.load:
    mov es, bx
    mov ax, si
    xor dx, dx
    mov cx, 18
    div cx
    mov cl, dl
    inc cl                      ; sector
    xor dx, dx
    shr ax, 1
    adc dh, 0                   ; head
    mov ch, al                  ; cylinder
    push bx
    xor bx, bx
    mov ax, 0201h
    int 13h
    pop bx
    jc $
    add bx, 20h
    inc si
    cmp si, SECTORS + 1
    jb .load
    cli
    in al, 92h
    or al, 2
    and al, 0FEh
    out 92h, al
    lgdt [gdtr]
    mov eax, cr0
    or al, 1
    mov cr0, eax
    jmp 8:pm
bits 32
pm: mov ax, 10h
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 90000h
    mov eax, 10000h
    call eax
    hlt
    jmp $
align 8
gdt: dq 0, 00CF9A000000FFFFh, 00CF92000000FFFFh
gdtr: dw 23
    dd gdt
times 510 - ($ - $$) db 0
dw 0AA55h
