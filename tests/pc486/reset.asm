; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Boot sector: resets the PC by the keyboard controller, port 92h, port CF9h and a triple fault in
; turn (counting in the CMOS), and has to come back through the BIOS each time. Then a jump to FFFF:0.
org 7C00h
    cli
    xor ax, ax
    mov ds, ax
    mov al, 50h
    out 70h, al
    in al, 71h
    mov bl, al
    add al, '0'
    out 0E9h, al
    mov ah, 0Eh
    push bx
    mov bx, 7
    int 10h
    pop bx
    mov al, 50h
    out 70h, al
    mov al, bl
    inc al
    out 71h, al
    cmp bl, 0
    je .kbc
    cmp bl, 1
    je .p92
    cmp bl, 2
    je .cf9
    cmp bl, 3
    je .triple
    cmp bl, 4
    je .bios
    mov si, msg
.print:
    lodsb
    or al, al
    jz .done
    out 0E9h, al
    mov ah, 0Eh
    mov bx, 7
    int 10h
    jmp .print
.done:
    hlt
    jmp .done
.kbc: mov al, 0FEh
    out 64h, al
    jmp .done
.p92: in al, 92h
    and al, 0FEh
    out 92h, al
    or al, 1
    out 92h, al
    jmp .done
.cf9: mov dx, 0CF9h
    mov al, 2
    out dx, al
    mov al, 6
    out dx, al
    jmp .done
.triple:
    lidt [nul]
    int 3
.bios:
    jmp 0FFFFh:0
nul: dw 0, 0, 0
msg: db ' RESETS OK', 13, 10, 0
times 510 - ($ - $$) db 0
dw 0AA55h
