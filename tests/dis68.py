# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
import sys, capstone
rom=open('roms/plexus-u17.rom','rb').read()+open('roms/plexus-u15.rom','rb').read()
md=capstone.Cs(capstone.CS_ARCH_M68K, capstone.CS_MODE_BIG_ENDIAN|capstone.CS_MODE_M68K_010)
a=int(sys.argv[1],16); n=int(sys.argv[2]) if len(sys.argv)>2 else 20
off=a-0x800000
for i in md.disasm(rom[off:off+n*6], a):
    print("%06X %-20s %s %s"%(i.address, i.bytes.hex(), i.mnemonic, i.op_str)); n-=1
    if n==0: break
