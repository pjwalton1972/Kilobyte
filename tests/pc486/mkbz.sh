#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# mkbz.sh bzImage MB out.img: a floppy that starts a bzImage of up to 450K, telling it there's MB of memory.
D=$(dirname "$0"); T=$(mktemp -d)
clang -m32 -march=i486 -mno-sse -O1 -DMB=$2 -ffreestanding -fno-pic -fno-stack-protector -Wall -c "$D/runbz.c" -o "$T/p.o" &&
ld -m elf_i386 -Ttext 0x10000 -e start --oformat binary -o "$T/p.bin" "$T/p.o" &&
truncate -s 20480 "$T/p.bin" && cat "$1" >> "$T/p.bin" &&
N=$(( ($(stat -c %s "$T/p.bin") + 511) / 512 )) &&
nasm -DSECTORS=$N "$D/pmboot.asm" -o "$T/b.bin" &&
cat "$T/b.bin" "$T/p.bin" > "$3" && truncate -s 1474560 "$3"
R=$?; rm -r "$T"; exit $R
