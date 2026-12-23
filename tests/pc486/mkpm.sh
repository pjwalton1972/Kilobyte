#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# mkpm.sh program.c out.img: a 32-bit C program on a floppy that starts it (see pmboot.asm).
D=$(dirname "$0"); T=$(mktemp -d)
clang -m32 -march=i486 -mno-sse -O1 -ffreestanding -fno-pic -fno-stack-protector -Wall -c "$1" -o "$T/p.o" &&
ld -m elf_i386 -Ttext 0x10000 -e start --oformat binary -o "$T/p.bin" "$T/p.o" &&
N=$(( ($(stat -c %s "$T/p.bin") + 511) / 512 )) &&
nasm -DSECTORS=$N "$D/pmboot.asm" -o "$T/b.bin" &&
cat "$T/b.bin" "$T/p.bin" > "$2" && truncate -s 1474560 "$2"
R=$?; rm -r "$T"; exit $R
