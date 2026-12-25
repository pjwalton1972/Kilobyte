#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# On Haiku: build Kilobyte or RetroBeeb and make its package.
#   desktop/haiku/package.sh kilobyte|retrobeeb [build folder]
# First, once:  pkgman install cmake ninja git haiku_devel zlib_devel gcc
# The package (.hpkg) is left in the build folder: open it to install it.
set -e
product=${1:-kilobyte}; here=$(cd "$(dirname "$0")/../.." && pwd); build=${2:-$here/build-haiku-$product}
if [ "$product" = retrobeeb ]; then
  name=RetroBeeb; site=https://www.retrobeeb.com; source=https://github.com/pjwalton1972/RetroBeeb-Public
  ver=$(sed -n 's/^val retrobeebVersion = "\(.*\)".*/\1/p' "$here/app/build.gradle.kts")
  summary="A BBC Micro emulator"
  about="RetroBeeb emulates the BBC Micro family (models A, B, B+, Master and Compact), the Electron, the Atom and Acorn's System computers, with second processors, Econet and Teletext."
else
  name=Kilobyte; site=https://www.kilobyte-emu.com; source=https://github.com/pjwalton1972/Kilobyte
  ver=$(sed -n 's/.*versionName = "\([0-9.]*\)".*/\1/p' "$here/app/build.gradle.kts" | head -1)
  summary="Classic home computers"
  about="Kilobyte emulates more than 50 classic home and personal computers, from the ZX81 and ZX Spectrum to the Amiga, the BBC Micro, a Pentium PC and the iMac G3."
fi
cmake -S "$here/desktop" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DKILOBYTE_PRODUCT="$product"
cmake --build "$build"

root=$build/package; app=$root/apps/$name; arch=$(getarch)
rm -rf "$root"; mkdir -p "$app" "$root/data/deskbar/menu/Applications"
cp "$build/$name" "$app/"; strip "$app/$name"
for d in roms licenses fonts disks discs; do [ ! -d "$build/$d" ] || cp -R "$build/$d" "$app/"; done
xres -o "$app/$name" "$build/app.rsrc"; mimeset -f "$app/$name"       # (strip drops both)
ln -s "../../../../apps/$name/$name" "$root/data/deskbar/menu/Applications/$name"
cat > "$root/.PackageInfo" <<EOF
name $product
version $ver-1
architecture $arch
summary "$summary"
description "$about"
packager "Pete Walton <pjwalton1972@users.noreply.github.com>"
vendor "Pete Walton"
copyrights "2026 Pete Walton"
licenses "GNU GPL v3"
urls "$site"
source-urls "$source"
provides {
	$product = $ver-1
	app:$name = $ver-1
}
requires {
	haiku >= ${HAIKU_NEEDS:-r1~beta6}
	lib:libstdc++
	lib:libz
	cmd:curl
}
EOF
out=$build/$product-$ver-1-$arch.hpkg; rm -f "$out"
package create -q -C "$root" "$out"
ls -l "$out"
