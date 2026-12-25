#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Install the package made by package.sh, start the app from it as a person would, and take pictures of the desktop.
#   try.sh kilobyte|retrobeeb <folder with the .hpkg, for the pictures too>
set -e
out=$(cd "$2" && pwd); [ "$1" = retrobeeb ] && name=RetroBeeb || name=Kilobyte
pkgman install -y "$out"/$1-*.hpkg
for i in 1 2 3 4 5 6 7 8 9 10; do [ -e "/boot/system/apps/$name/$name" ] && break; sleep 1; done
cat /boot/system/packages/activated-packages 2>/dev/null | grep "$1" || true
/boot/system/apps/$name/$name > "$out/$1.log" 2>&1 &
sleep 25
screenshot -s "$out/$1-desktop.png" || true
if ! ps | grep -v grep | grep -q "apps/$name/$name"; then echo "$name isn't running"; cat "$out/$1.log"; exit 1; fi
ps | grep "$name" || true
open /boot/system/apps || true
sleep 4
screenshot -s "$out/$1-apps.png" || true
cat "$out/$1.log"
