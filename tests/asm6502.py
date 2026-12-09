# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Minimal 6502 assembler for test programs: assemble(origin, lines) -> bytes
import re
OPS = {
 'SEI':(0x78,'imp'),'CLI':(0x58,'imp'),'CLV':(0xB8,'imp'),'INX':(0xE8,'imp'),'DEX':(0xCA,'imp'),'INY':(0xC8,'imp'),
 'DEY':(0x88,'imp'),'RTS':(0x60,'imp'),'NOP':(0xEA,'imp'),'TAX':(0xAA,'imp'),'TXA':(0x8A,'imp'),'CLC':(0x18,'imp'),'SEC':(0x38,'imp'),
}
IMM = {'LDA':0xA9,'LDX':0xA2,'LDY':0xA0,'AND':0x29,'ORA':0x09,'EOR':0x49,'CMP':0xC9,'CPX':0xE0,'CPY':0xC0,'ADC':0x69}
ABS = {'LDA':0xAD,'STA':0x8D,'LDX':0xAE,'STX':0x8E,'LDY':0xAC,'STY':0x8C,'BIT':0x2C,'JMP':0x4C,'JSR':0x20,'INC':0xEE,'DEC':0xCE,'AND':0x2D,'ORA':0x0D,'CMP':0xCD}
ABSX = {'STA':0x9D,'LDA':0xBD}
REL = {'BNE':0xD0,'BEQ':0xF0,'BPL':0x10,'BMI':0x30,'BVC':0x50,'BVS':0x70,'BCC':0x90,'BCS':0xB0}
def assemble(org, src):
    lines = []
    for l in src.strip().splitlines():
        l = l.split(';')[0].strip()
        m = re.match(r'^([A-Za-z_][A-Za-z0-9_]*):\s*(.*)$', l)
        if m:
            lines.append(m.group(1) + ':')
            if m.group(2): lines.append(m.group(2))
        else:
            lines.append(l)
    labels = {}
    for pass_ in (0, 1):
        pc = org; out = bytearray()
        for l in lines:
            if not l: continue
            if l.endswith(':'): labels[l[:-1]] = pc; continue
            parts = l.split(None, 1); op = parts[0].upper(); arg = parts[1].strip() if len(parts) > 1 else ''
            def val(s):
                s = s.strip()
                if s in labels: return labels[s]
                if s.startswith('$'): return int(s[1:], 16)
                if s.isdigit(): return int(s)
                return 0 if pass_ == 0 else labels[s]
            if op == '.BYTE': out += bytes(val(x) for x in arg.split(',')); pc += len(arg.split(',')); continue
            if op in OPS: out.append(OPS[op][0]); pc += 1
            elif arg.startswith('#'): out += bytes([IMM[op], val(arg[1:]) & 0xFF]); pc += 2
            elif op in REL:
                t = val(arg); d = t - (pc + 2)
                if pass_ and not -128 <= d <= 127: raise ValueError('branch range ' + l)
                out += bytes([REL[op], d & 0xFF]); pc += 2
            elif arg.upper().endswith(',X'):
                a = val(arg[:-2]); out += bytes([ABSX[op], a & 0xFF, a >> 8]); pc += 3
            else:
                a = val(arg); out += bytes([ABS[op], a & 0xFF, a >> 8]); pc += 3
    return bytes(out)
