#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# A Debian package of a Linux build (Debian, Ubuntu, Raspberry Pi OS, Mint...):
# the app in /usr/lib/kilobyte, a "kilobyte" command, the menu entry and icon.
# Usage: make-deb.sh <built Kilobyte folder> <version> <amd64|arm64> <out.deb>
set -e
src=$1 ver=$2 arch=$3 out=$4
here=$(cd "$(dirname "$0")/../.." && pwd)
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT

mkdir -p "$root/usr/lib/kilobyte" "$root/usr/bin" "$root/usr/share/applications" \
         "$root/usr/share/icons/hicolor/256x256/apps" "$root/usr/share/doc/kilobyte" "$root/DEBIAN"
cp -R "$src"/. "$root/usr/lib/kilobyte/"
# the command; Kilobyte finds its ROMs beside the real file, through the link
ln -s ../lib/kilobyte/Kilobyte "$root/usr/bin/kilobyte"
sed 's/^Exec=Kilobyte/Exec=kilobyte/' "$here/desktop/linux/kilobyte.desktop" > "$root/usr/share/applications/kilobyte.desktop"
python3 -c "
from PIL import Image
Image.open('$here/desktop/linux/kilobyte.png').resize((256, 256), Image.LANCZOS).save('$root/usr/share/icons/hicolor/256x256/apps/kilobyte.png')
" 2>/dev/null || cp "$here/desktop/linux/kilobyte.png" "$root/usr/share/icons/hicolor/256x256/apps/kilobyte.png"
cat > "$root/usr/share/doc/kilobyte/copyright" <<EOF
Kilobyte $ver
Copyright (C) 2026 Pete Walton
Licence: GNU General Public License, version 3 or later (/usr/share/common-licenses/GPL-3).
Source code: https://github.com/pjwalton1972/Kilobyte
The ROMs and other files it carries have their own licences: /usr/lib/kilobyte/licenses.
EOF

# the libraries it links to, as the system names them (SDL opens X11,
# Wayland and the sound systems itself, when there: those are recommended)
work=$(mktemp -d)
mkdir -p "$work/debian"
printf 'Source: kilobyte\n\nPackage: kilobyte\nArchitecture: any\n' > "$work/debian/control"
depends=$(cd "$work" && dpkg-shlibdeps -O "$root/usr/lib/kilobyte/Kilobyte" 2>/dev/null | sed -n 's/^shlibs:Depends=//p')
rm -rf "$work"
[ -n "$depends" ] || depends="libc6 (>= 2.34), libstdc++6, libgcc-s1, zlib1g"

size=$(du -sk "$root/usr" | cut -f1)
cat > "$root/DEBIAN/control" <<EOF
Package: kilobyte
Version: $ver
Architecture: $arch
Maintainer: Pete Walton <pjwalton1972@gmail.com>
Installed-Size: $size
Depends: $depends
Recommends: libasound2t64 | libasound2, libpulse0, libx11-6, libxext6, libxcursor1, libxi6, libxrandr2, libxss1, libxkbcommon0, libwayland-client0, libwayland-cursor0, libwayland-egl1, libdecor-0-0, libgl1, libegl1, libgles2
Section: games
Priority: optional
Homepage: https://www.kilobyte-emu.com
Description: classic 8-bit and 16-bit home computers
 Kilobyte emulates more than 30 classic home and personal computers, from the
 ZX81 and ZX Spectrum to the Amiga, the BBC Micro and a 486 PC. Start it from
 the Games menu, or type "kilobyte" (with a file to open it).
EOF
dpkg-deb --root-owner-group -Zxz --build "$root" "$out" >/dev/null
echo "$out: kilobyte $ver ($arch), needs $depends"
