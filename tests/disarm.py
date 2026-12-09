# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
import sys, capstone
rom=open('roms/riscos311.rom','rb').read()
md=capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
a=int(sys.argv[1],16); n=int(sys.argv[2]) if len(sys.argv)>2 else 20
off=(a-0x3800000) if a>=0x3800000 else a
for k in range(n):
    w=rom[off+4*k:off+4*k+4]
    ins=list(md.disasm(w, a+4*k))
    print("%08X %s %s"%(a+4*k, w[::-1].hex(), (ins[0].mnemonic+' '+ins[0].op_str) if ins else '???'))
