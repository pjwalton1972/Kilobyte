#!/bin/sh
# The Amiga hard disk board's driver, into a header (needs binutils-m68k-linux-gnu).
cd "$(dirname "$0")" || exit 1
T=$(mktemp -d)
m68k-linux-gnu-as -m68000 -o "$T/d.o" hddriver.s && m68k-linux-gnu-objcopy -O binary -j .text "$T/d.o" "$T/d.bin" &&
{ echo "// Made from tools/amigahd/hddriver.s by tools/amigahd/make.sh"; echo "#pragma once"; echo "#include <cstdint>"
  echo "static const uint8_t AMIGA_HD_DRIVER[] = {"; od -An -v -tx1 "$T/d.bin" | sed 's/ \([0-9a-f][0-9a-f]\)/0x\1,/g'; echo "};"; } > ../../app/src/main/cpp/machines/amiga/hddriver.h
rm -r "$T"
