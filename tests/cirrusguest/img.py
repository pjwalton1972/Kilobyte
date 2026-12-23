# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Builds the Cirrus test as a bootable hard disc image: img.py out.img MODE WHAT
#   MODE  VBE mode the BIOS is asked for (0 none, 0x101, 0x111, ...)
#   WHAT  1 checksums to compare with QEMU, 2 the card's own checks,
#         3 a picture, 4 with a 32x32 cursor, 5 with a 64x64 one, 6 a video window
# Under QEMU: qemu-system-i386 -vga cirrus -drive file=out.img,format=raw -debugcon stdio
import os, struct, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__))
with tempfile.TemporaryDirectory() as t:
    run = lambda *a: subprocess.run(a, check=True, cwd=here)
    run("clang", "-m32", "-march=i486", "-O2", "-ffreestanding", "-fno-pic", "-fno-stack-protector", "-Wall", "-c", "test.c", "-o", t + "/t.o")
    run("ld", "-m", "elf_i386", "--no-warn-rwx-segments", "-T", "link.ld", t + "/t.o", "-o", t + "/t.elf")
    run("objcopy", "-O", "binary", t + "/t.elf", t + "/t.bin")
    run("nasm", "-f", "bin", "boot.asm", "-o", t + "/b.bin")
    boot, prog = bytearray(open(t + "/b.bin", "rb").read()), open(t + "/t.bin", "rb").read()
boot[8:12] = struct.pack("<HH", int(sys.argv[2], 0), int(sys.argv[3]))
assert len(prog) < 120000
open(sys.argv[1], "wb").write((bytes(boot) + prog).ljust(2 << 20, b"\0"))
