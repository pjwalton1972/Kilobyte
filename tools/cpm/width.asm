; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; WIDTH n: how many characters the Osborne 1 puts on a line, 52 to 128. The
; screen shows 52 of them: CTRL with the cursor keys moves it.
        org 100h
        ld hl,5dh
        ld b,0
next:   ld a,(hl)
        inc hl
        cp ' '
        jr z,done
        sub '0'
        cp 10
        jr nc,usage
        ld c,a
        ld a,b
        cp 13
        jr nc,usage
        add a,a
        add a,a
        add a,b
        add a,a
        add a,c
        ld b,a
        jr next
done:   ld a,b
        cp 52
        jr c,usage
        cp 129
        jr nc,usage
        ld (0ef6ch),a
        ret
usage:  ld de,text
        ld c,9
        jp 5
text:   db "WIDTH 52 to WIDTH 128: characters on a line",13,10
        db "CTRL and the cursor keys move the screen across",13,10,"$"
