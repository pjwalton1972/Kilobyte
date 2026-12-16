; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; PCW 720K start-up loader: replaces the main loop of a CP/M Plus boot
; sector (F010h-F0B3h), keeping its own routines: F0B4h screen set-up,
; F0F3h read a sector (B = cylinder, C = sector, HL = where, with retries),
; F142h tidy up. Reads COUNT logical sectors from logical track TRK, sector
; SEC, to 0000h and runs them. Logical track t is cylinder t/2, side t&1.
TRK:    equ 1
SEC:    equ 1
        org 0f010h
        ld sp,0fff0h
        ld a,0ffh
        ld (0f8d0h),a          ; the head's cylinder: unknown
        call 0f0b4h
        ld hl,0
        ld de,TRK*256+SEC
        ld a,(count)
        ld b,a
loop:   push bc
        push de
        ld a,d
        and 1
        ld (0f166h),a          ; H in the read command
        add a,a
        add a,a
        ld (0f164h),a          ; head select with the drive
        ld a,d
        srl a
        ld b,a
        ld c,e
        call 0f0f3h
        pop de
        pop bc
        inc h
        inc h
        inc e
        ld a,e
        cp 10
        jr nz,next
        ld e,1
        inc d
next:   djnz loop
        call 0f142h
        rst 0
count:  defb 0                 ; set by the disc builder
fiddle: defb 0                 ; makes the sector add up to FFh
