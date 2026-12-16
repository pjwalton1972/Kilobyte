#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Packages a built server as a .deb.
#   server/packaging/make-deb.sh BUILD_DIR VERSION ARCH OUT_DIR
# (ARCH as Debian names it: amd64, arm64, armhf)
set -e
build="$1"; version="$2"; arch="$3"; out="$4"
here=$(cd "$(dirname "$0")" && pwd)
root=$(mktemp -d)
chmod 755 "$root"
mkdir -p "$root/DEBIAN" "$root/usr/bin" "$root/lib/systemd/system" "$root/usr/share/doc/retrobeeb-server"
install -m 755 "$build/retrobeeb-server" "$root/usr/bin/retrobeeb-server"
strip "$root/usr/bin/retrobeeb-server" 2>/dev/null || ${STRIP:-true} "$root/usr/bin/retrobeeb-server" || true
install -m 644 "$here/retrobeeb-server.service" "$root/lib/systemd/system/"
install -m 755 "$here/postinst" "$here/prerm" "$root/DEBIAN/"
# The ROMs and software each file server needs, for the web page's one-click
# set-up: laid out as in /var/lib/retrobeeb-server.
b="$root/usr/share/retrobeeb-server/bundled"
roms="$here/../../app/src/main/assets/roms"
mkdir -p "$b/roms" "$b/level3" "$b/mdfs" "$b/enet"
for r in bbc-os12.rom bbc-basic2.rom bbc-dfs226.rom bbc-teletext.rom bbc-adfs130.rom bbc-dnfs.rom bbc-tube6502.rom; do
  install -m 644 "$roms/$r" "$b/roms/"
done
install -m 644 "$roms/amcom-wfs634b.rom" "$b/enet/"
install -m 644 "$here/../bundled/level3/"* "$b/level3/"
install -m 644 "$here/../bundled/mdfs/"* "$b/mdfs/"
install -m 644 "$here/../bundled/NOTICES.txt" "$b/"
cat > "$root/usr/share/doc/retrobeeb-server/copyright" <<COPY
RetroBeeb Server
Copyright (C) 2026 Pete Walton
License: GPL-3.0-or-later (see /usr/share/common-licenses/GPL-3)

The ROMs and discs in /usr/share/retrobeeb-server/bundled belong to their
owners: see /usr/share/retrobeeb-server/bundled/NOTICES.txt.
COPY
size=$(du -sk "$root" | cut -f1)
cat > "$root/DEBIAN/control" <<CTRL
Package: retrobeeb-server
Version: $version
Architecture: $arch
Maintainer: Pete Walton <noreply@kilobyte.invalid>
Installed-Size: $size
Depends: libc6, libstdc++6, zlib1g, adduser
Section: net
Priority: optional
Homepage: https://github.com/pjwalton1972
Description: Econet server: Acorn Level 3, AUN and the Pi Econet Bridge HAT
 Runs Acorn's Level 3, SJ Research's MDFS and Amcom's E-Net file servers on
 emulated hardware (their ROMs and software included, set up from the web
 page in one click), a built-in file server, and joins them, AUN stations
 (BeebEm, b-em, RISC OS, Kilobyte) and a real Econet on a Pi Econet Bridge
 HAT into one network, run from a web page on port 8080.
CTRL
mkdir -p "$out"
dpkg-deb --root-owner-group --build "$root" "$out/retrobeeb-server_${version}_${arch}.deb" >/dev/null
rm -rf "$root"
echo "$out/retrobeeb-server_${version}_${arch}.deb"
