# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Builds CPC test media: hello.dsk (AMSDOS data-format disk, ASCII BASIC file)
# and red.cdt (CPC tape with a machine-code program that turns the border red).
import struct, sys

def make_dsk(path):
    tracks, nsec = 40, 9
    disk = bytearray(256)
    magic = b"MV - CPCEMU Disk-File\r\nDisk-Info\r\n"
    disk[0:len(magic)] = magic
    disk[0x22:0x22+14] = b"Kilobyte Test "
    disk[0x30] = tracks; disk[0x31] = 1
    struct.pack_into('<H', disk, 0x32, 256 + nsec * 512)
    data = bytearray(b'\xE5' * (tracks * nsec * 512))   # logical sectors in order C1..C9 per track
    text = sys.argv[1] if len(sys.argv) > 1 else '10 MODE 1:BORDER 6:PRINT "HELLO FROM THE DUO"\r\n20 GOTO 20\r\n'
    prog = text.encode() + b'\x1a'
    prog += b'\x1a' * (-len(prog) % 128)
    # directory (block 0-1 = logical sectors 0-3) : one entry
    entry = bytearray(32)
    entry[0] = 0; entry[1:9] = b'HELLO   '; entry[9:12] = b'BAS'
    entry[15] = len(prog) // 128
    entry[16] = 2                                        # first data block
    data[0:32] = entry
    data[2*1024:2*1024+len(prog)] = prog                 # block 2
    for t in range(tracks):
        ti = bytearray(256)
        ti[0:12] = b"Track-Info\r\n"; ti[0x10] = t; ti[0x11] = 0
        ti[0x14] = 2; ti[0x15] = nsec; ti[0x16] = 0x4E; ti[0x17] = 0xE5
        for s in range(nsec):
            ti[0x18 + s*8: 0x18 + s*8 + 4] = bytes([t, 0, 0xC1 + s, 2])
        disk += ti + data[t*nsec*512:(t+1)*nsec*512]
    open(path, 'wb').write(disk)

def crc16(seg):
    crc = 0xFFFF
    for b in seg:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc ^ 0xFFFF

def cpc_block(sync, payload):
    out = bytes([sync])
    for i in range(0, max(len(payload), 1), 256):
        seg = payload[i:i+256].ljust(256, b'\0')
        c = crc16(seg)
        out += seg + bytes([c >> 8, c & 0xFF])
    return out + b'\xff\xff\xff\xff'                     # trailer

def turbo(data, pause=200):
    zero, one = 1167, 2334
    return (b'\x11' + struct.pack('<HHHHHH', one, zero, zero, zero, one, 4096) + bytes([8])
            + struct.pack('<H', pause) + struct.pack('<I', len(data))[:3] + data)

def make_cdt(path):
    code = bytes([0xF3, 0x01, 0x10, 0x7F, 0xED, 0x49, 0x0E, 0x4C, 0xED, 0x49, 0x18, 0xFE])
    hdr = bytearray(64)
    hdr[0:16] = b'RED'.ljust(16, b'\0')
    hdr[16] = 1; hdr[17] = 0xFF; hdr[18] = 2
    struct.pack_into('<HH', hdr, 19, len(code), 0x4000)
    hdr[23] = 0xFF
    struct.pack_into('<HH', hdr, 24, len(code), 0x4000)
    out = b'ZXTape!\x1a\x01\x14'
    out += turbo(cpc_block(0x2C, bytes(hdr)), 100)
    out += turbo(cpc_block(0x16, code), 1000)
    open(path, 'wb').write(out)

make_dsk('hello.dsk'); make_cdt('red.cdt')
