; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Sound Blaster 16 test: DSP reset/version, 8-bit DMA playback with IRQ 5, OPL timer detection.
org 100h
    ; ---- DSP reset
    mov dx, 226h
    mov al, 1
    out dx, al
    mov cx, 100
.d1: loop .d1
    xor al, al
    out dx, al
    mov cx, 1000
.wait_aa:
    mov dx, 22Eh
    in al, dx
    test al, 80h
    jnz .got
    loop .wait_aa
    jmp fail_reset
.got:
    mov dx, 22Ah
    in al, dx
    cmp al, 0AAh
    jne fail_reset
    mov byte [res], 'P'
    ; ---- version
    mov al, 0E1h
    call dspw
    call dspr
    mov [ver], al
    call dspr
    mov [ver + 1], al
    ; ---- IRQ 5 handler
    cli
    xor ax, ax
    mov es, ax
    mov ax, [es:0Dh * 4]
    mov [oldoff], ax
    mov ax, [es:0Dh * 4 + 2]
    mov [oldseg], ax
    mov word [es:0Dh * 4], irq5
    mov [es:0Dh * 4 + 2], cs
    in al, 21h
    and al, 0DFh        ; unmask IRQ 5
    out 21h, al
    sti
    ; ---- DMA channel 1: 4000 bytes from our buffer
    mov ax, cs
    mov dx, ax
    shl ax, 4
    shr dx, 12
    add ax, buf
    adc dx, 0
    mov bx, ax          ; low 16 bits of the address
    mov al, 5
    out 0Ah, al         ; mask ch 1
    xor al, al
    out 0Ch, al
    mov al, 49h         ; single, read (memory -> device), ch 1
    out 0Bh, al
    mov al, bl
    out 02h, al
    mov al, bh
    out 02h, al
    mov al, dl
    out 83h, al         ; page
    mov ax, 3999
    out 03h, al
    mov al, ah
    out 03h, al
    mov al, 1
    out 0Ah, al         ; unmask ch 1
    ; time constant for 22 kHz
    mov al, 40h
    call dspw
    mov al, 211
    call dspw
    mov al, 0D1h
    call dspw
    mov al, 14h         ; 8-bit single-cycle DMA
    call dspw
    mov al, 9Fh         ; 3999 low
    call dspw
    mov al, 0Fh
    call dspw
    ; wait up to ~1 s for the IRQ
    xor ax, ax
    mov es, ax
    mov dx, [es:46Ch]
    add dx, 18
.wirq:
    cmp byte [irqflag], 0
    jne .irqok
    cmp dx, [es:46Ch]
    jne .wirq
    mov byte [res + 1], 'F'
    jmp .opl
.irqok:
    mov byte [res + 1], 'P'
    ; ---- OPL timer detection (the AdLib way)
.opl:
    mov ax, 0460h
    call oplw
    mov ax, 0480h
    call oplw
    mov dx, 388h
    in al, dx
    mov bl, al
    mov ax, 02FFh
    call oplw
    mov ax, 0421h
    call oplw
    mov cx, 2000
.ow: in al, dx
    loop .ow
    in al, dx
    mov bh, al
    mov ax, 0460h
    call oplw
    mov ax, 0480h
    call oplw
    and bl, 0E0h
    and bh, 0E0h
    cmp bl, 0
    jne .oplf
    cmp bh, 0C0h
    jne .oplf
    mov byte [res + 2], 'P'
    jmp done
.oplf:
    mov byte [res + 2], 'F'
done:
    cli
    xor ax, ax
    mov es, ax
    mov ax, [oldoff]
    mov [es:0Dh * 4], ax
    mov ax, [oldseg]
    mov [es:0Dh * 4 + 2], ax
    sti
    mov al, [ver]
    add al, '0'
    mov [vtxt], al
    mov al, [ver + 1]
    aam
    add ax, 3030h
    xchg al, ah
    mov [vtxt + 2], ax
    mov ah, 9
    mov dx, msg
    int 21h
    mov ax, 4C00h
    int 21h
fail_reset:
    mov byte [res], 'F'
    jmp done

irq5:
    push ax
    push dx
    mov dx, 22Eh
    in al, dx
    mov byte [cs:irqflag], 1
    mov al, 20h
    out 20h, al
    pop dx
    pop ax
    iret

dspw:
    push dx
    push ax
    mov dx, 22Ch
.w: in al, dx
    test al, 80h
    jnz .w
    pop ax
    out dx, al
    pop dx
    ret
dspr:
    push dx
    mov dx, 22Eh
.r: in al, dx
    test al, 80h
    jz .r
    mov dx, 22Ah
    in al, dx
    pop dx
    ret
oplw:               ; ah = register, al = value
    push dx
    push cx
    mov dx, 388h
    xchg al, ah
    out dx, al
    mov cx, 6
.a: in al, dx
    loop .a
    inc dx
    mov al, ah
    out dx, al
    dec dx
    mov cx, 35
.b: in al, dx
    loop .b
    pop cx
    pop dx
    ret

msg db 'SB test: reset/DMA IRQ/OPL = '
res db '---', ' DSP version '
vtxt db '?.??', 13, 10, '$'
ver db 0, 0
irqflag db 0
oldoff dw 0
oldseg dw 0
buf: times 4000 db 80h
