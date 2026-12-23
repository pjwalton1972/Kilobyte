; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Boot sector: what the BIOS says about memory (INT 12h, 15h AH=88h, E801h, E820h) and its
; APM, on the debug port (E9h) and the screen. Then it halts with the APM idle call.
org 7C00h
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 7C00h
    int 12h
    call hex16
    mov ah, 88h
    int 15h
    call hex16
    mov ax, 0E801h
    int 15h
    call hex16
    mov ax, bx
    call hex16
    call nl
    xor ebx, ebx
.next:
    mov eax, 0E820h
    mov edx, 534D4150h
    mov ecx, 20
    mov di, 8000h
    int 15h
    jc .apm
    mov eax, [8000h]
    call hex32
    mov eax, [8008h]
    call hex32
    mov al, [8010h]
    add al, '0'
    call out
    call nl
    or ebx, ebx
    jnz .next
.apm:
    mov ax, 5300h               ; APM installed?
    xor bx, bx
    int 15h
    jc .none
    call hex16                  ; version
    mov ax, bx
    call hex16                  ; 'PM'
    mov ax, 5301h               ; real-mode connect
    xor bx, bx
    int 15h
    mov ax, 5303h               ; 32-bit connect is refused while connected: just the flags
    xor bx, bx
    int 15h
    setc al
    add al, '0'
    call out
.none:
    mov al, '.'
    call out
    call nl
    mov dword [ticks], 0
.idle:
    sti
    mov ax, 5305h               ; idle
    int 15h
    inc dword [ticks]
    jmp .idle
hex32:
    push ax
    shr eax, 16
    call hexw
    pop ax
hex16:
    call hexw
    mov al, ' '
    jmp out
hexw:
    mov cx, 4
.d: rol ax, 4
    push ax
    and al, 15
    cmp al, 10
    sbb al, 69h
    das
    call out
    pop ax
    loop .d
    ret
nl: mov al, 13
    call out
    mov al, 10
out:
    pushad
    out 0E9h, al
    mov ah, 0Eh
    mov bx, 7
    int 10h
    popad
    ret
ticks equ 9000h
times 510 - ($ - $$) db 0
dw 0AA55h
