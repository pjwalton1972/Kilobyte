# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Minimal ISO 9660 image with an El Torito floppy-emulation boot image and one file.
import struct, sys, time
def both16(v): return struct.pack('<H', v) + struct.pack('>H', v)
def both32(v): return struct.pack('<I', v) + struct.pack('>I', v)
def dirrec(lba, size, flags, name):
    n = name if isinstance(name, bytes) else name.encode()
    l = 33 + len(n); l += l & 1
    r = struct.pack('<BB', l, 0) + both32(lba) + both32(size) + bytes([124, 1, 1, 0, 0, 0, 0]) + bytes([flags, 0, 0]) + both16(1) + bytes([len(n)]) + n
    return r + b'\0' * (l - len(r))
def pad(b, n=2048): return b + b'\0' * (-len(b) % n)
boot = open(sys.argv[1], 'rb').read()
readme = b'Kilobyte 486 test CD\r\n'
# sectors
CAT, ROOT, PATHL, PATHM, IMG = 19, 20, 21, 22, 23
nimg = (len(boot) + 2047) // 2048
FILE = IMG + nimg
total = FILE + 1
root = dirrec(ROOT, 2048, 2, b'\0') + dirrec(ROOT, 2048, 2, b'\1') + dirrec(FILE, len(readme), 0, 'README.TXT;1') + dirrec(IMG, len(boot), 0, 'BOOT.IMG;1')
pathl = struct.pack('<BBIH', 1, 0, ROOT, 1) + b'\0\0'
pathm = struct.pack('>BBIH', 1, 0, ROOT, 1) + b'\0\0'
pvd = bytearray(2048)
pvd[0] = 1; pvd[1:6] = b'CD001'; pvd[6] = 1
pvd[8:40] = b'KILOBYTE'.ljust(32); pvd[40:72] = b'KB486TEST'.ljust(32)
pvd[80:88] = both32(total)
pvd[120:124] = both16(1); pvd[124:128] = both16(1); pvd[128:132] = both16(2048)
pvd[132:140] = both32(len(pathl) - 2)
pvd[140:144] = struct.pack('<I', PATHL); pvd[148:152] = struct.pack('>I', PATHM)
pvd[156:190] = dirrec(ROOT, 2048, 2, b'\0')
pvd[190:318] = b' ' * 128; pvd[318:446] = b' ' * 128; pvd[446:574] = b' ' * 128; pvd[574:702] = b' ' * 128
for o in (813, 830, 847, 864): pvd[o:o+17] = b'2026120800000000\0'
pvd[881] = 1
brvd = bytearray(2048); brvd[0] = 0; brvd[1:6] = b'CD001'; brvd[6] = 1
brvd[7:39] = b'EL TORITO SPECIFICATION'.ljust(32, b'\0'); brvd[0x47:0x4B] = struct.pack('<I', CAT)
term = bytearray(2048); term[0] = 255; term[1:6] = b'CD001'; term[6] = 1
val = bytearray(32); val[0] = 1; val[4:28] = b'KILOBYTE'.ljust(24, b'\0'); val[30] = 0x55; val[31] = 0xAA
s = sum(struct.unpack('<16H', bytes(val))) & 0xFFFF
val[28:30] = struct.pack('<H', (-s) & 0xFFFF)
media = {1228800: 1, 1474560: 2, 2949120: 3}[len(boot)]
ent = bytearray(32); ent[0] = 0x88; ent[1] = media; ent[6:8] = struct.pack('<H', 1); ent[8:12] = struct.pack('<I', IMG)
cat = bytes(val) + bytes(ent)
out = b'\0' * (16 * 2048) + bytes(pvd) + bytes(brvd) + bytes(term) + pad(cat) + pad(root) + pad(pathl) + pad(pathm) + pad(boot) + pad(readme)
open(sys.argv[2], 'wb').write(out)
print('iso', len(out), 'sectors', len(out) // 2048)
