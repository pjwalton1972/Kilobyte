; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Kilobyte Duo option ROM (C800:0000) for the IBM PC/XT and Tandy 1000: a
; real-time clock (INT 1Ah) and, when a hard disk image is attached, drive C:.
; The emulator does the work: INT 1Ah goes out through port EDh, INT 13h calls
; for drives 80h+ through port EEh, and the boot hook through port EFh.
; Build with tools/pchdgen.py (needs nasm).
cpu 8086
org 0
        db 55h, 0AAh, 4                 ; signature, 4 x 512 bytes
        jmp short init
        db 'KILOBYTE DUO HD', 0

init:   push ax
        push ds
        xor ax, ax
        mov ds, ax
        cli
        mov word [1Ah*4], int1a         ; clock card: the emulator answers every INT 1Ah call
        mov [1Ah*4+2], cs
        sti
        in al, 0EEh                     ; number of hard disks
        mov [475h], al
        or al, al
        jz .done
        cli
        mov ax, [13h*4]                 ; the floppy BIOS moves to INT 40h
        mov [40h*4], ax
        mov ax, [13h*4+2]
        mov [40h*4+2], ax
        mov word [13h*4], int13
        mov [13h*4+2], cs
        mov word [19h*4], int19
        mov [19h*4+2], cs
        mov word [41h*4], fdpt
        mov [41h*4+2], cs
        sti
.done:  pop ds
        pop ax
        retf

int13:  cmp dl, 80h
        jae .hd
        int 40h
        retf 2
.hd:    out 0EEh, al                    ; the emulator sets AX, CF etc.
        retf 2

int1a:  out 0EDh, al
        retf 2

int19:  sti
        out 0EFh, al                    ; jumps to the boot sector if there is one
        int 18h                         ; no boot disk: ROM BASIC
        iret

fdpt:   dw 306                          ; cylinders (overwritten by the real geometry in INT 13h AH=08)
        db 4                            ; heads
        dw 0, 0
        db 0, 0
        dw 0
        db 17, 0                        ; sectors per track

        times 2047 - ($ - $$) db 0
        db 0                            ; checksum
