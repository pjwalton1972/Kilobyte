; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Boot sector for the Cirrus card's test: loads the 32-bit program, asks the
; video BIOS about its modes, sets the one at 'mode', enters protected mode.
bits 16
org 0x7C00
    jmp short start
    nop
    times 8-($-$$) db 0
mode   dw 0             ; VBE mode to set, 0 for none (patched into the image)
what   dw 0             ; which part of the program to run
start:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    mov [drive], dl
    mov cx, 4           ; 4 x 32K at 10000h
load:
    push cx
    mov si, dap
    mov ah, 0x42
    mov dl, [drive]
    int 0x13
    pop cx
    add word [dap+6], 0x800
    add word [dap+8], 64
    loop load
    ; VBE: controller information at 8000h, one mode's at 8200h + 100h*n
    mov di, 0x8000
    mov dword [di], 'VBE2'
    mov ax, 0x4F00
    int 0x10
    mov ax, [mode]
    or ax, ax
    jz nomode
    mov cx, ax
    mov di, 0x8200
    mov ax, 0x4F01
    int 0x10
    mov ax, 0x4F02
    mov bx, [mode]
    or bx, 0x4000
    int 0x10
    mov [0x8400], ax
nomode:
    cli
    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al
    lgdt [gdtr]
    mov eax, cr0
    or al, 1
    mov cr0, eax
    jmp 8:pm
bits 32
pm: mov ax, 16
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, 0x90000
    movzx eax, word [what]
    push eax
    call 0x10000
    cli
    hlt
    jmp $-1
align 4
gdt: dq 0, 0x00CF9A000000FFFF, 0x00CF92000000FFFF
gdtr: dw 23
    dd gdt
dap: db 16, 0
    dw 64
    dw 0, 0x1000
    dq 1
drive db 0
    times 446-($-$$) db 0
    db 0x80,1,1,0,0x0C,0xFE,0xFF,0xFF
    dd 1, 2047
    times 510-($-$$) db 0
    dw 0xAA55
