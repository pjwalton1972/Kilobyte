# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Test "DOS" ROMs for the emulated 1541 (16K at $C000).
import sys
from asm6502 import assemble
def rom(code):
    r = bytearray(b'\xEA' * 16384)
    r[0:len(code)] = code
    r[0x3FFC:0x3FFE] = bytes([0x00, 0xC0])    # reset -> $C000
    r[0x3FFE:0x4000] = bytes([0x00, 0xC0])
    r[0x3FFA:0x3FFC] = bytes([0x00, 0xC0])
    return bytes(r)
# 1) Step from track 18 to track `T`, motor on, wait for sync, read 10 bytes
#    with the BVC byte-ready loop into $0300; mark done at $0400.
def read_test(steps_out):
    return assemble(0xC000, f"""
    SEI
    LDA #$6F
    STA $1C02        ; VIA2 DDRB: stepper, motor, LED, density
    LDA #$00
    STA $1C03        ; port A input (read)
    LDA #$EE
    STA $1C0C        ; PCR: SOE on (CA2 high), read mode (CB2 high)
    LDA #$0C
    STA $1C00        ; motor + LED on, phase 0
    LDY #{steps_out}
step:
    CPY #0
    BEQ stepped
    LDA $1C00
    TAX
    DEX              ; phase - 1 = move outwards
    TXA
    AND #$03
    ORA #$0C
    STA $1C00
    LDX #0
d1: DEX
    BNE d1
    DEY
    JMP step
stepped:
    LDX #0
d2: DEX
    BNE d2
waitsync:
    BIT $1C00
    BMI waitsync     ; PB7 = 0 while a sync mark passes
    CLV
    LDX #0
rd: BVC rd
    CLV
    LDA $1C01
    STA $0300,X
    INX
    CPX #10
    BNE rd
    LDA #$AA
    STA $0400
halt:
    JMP halt
""")
# 2) Bus test: the drive copies the C64's CLK line onto DATA; ATNA stays 0.
bus = assemble(0xC000, """
    SEI
    LDA #$1A
    STA $1802        ; VIA1 DDRB: DATA out, CLK out, ATNA
loop:
    LDA $1800
    AND #$04         ; CLK in (1 = line low)
    BEQ release
    LDA #$02         ; pull DATA low
    STA $1800
    JMP loop
release:
    LDA #$00
    STA $1800
    JMP loop
""")
open('drive_read18.rom','wb').write(rom(read_test(0)))
open('drive_read1.rom','wb').write(rom(read_test(34)))
open('drive_bus.rom','wb').write(rom(bus))
