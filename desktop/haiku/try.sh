#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Install the package made by package.sh, start the app from it as a person would, and take pictures of the desktop.
#   try.sh kilobyte|retrobeeb <folder with the .hpkg, for the pictures too>
set -e
out=$(cd "$2" && pwd); [ "$1" = retrobeeb ] && name=RetroBeeb || name=Kilobyte
pkgman install -y "$out"/$1-*.hpkg
for i in 1 2 3 4 5 6 7 8 9 10; do [ -e "/boot/system/apps/$name/$name" ] && break; sleep 1; done
cat /boot/system/packages/activated-packages 2>/dev/null | grep "$1" || true
screenshot -s "$out/$1-before.png" || true
/boot/system/apps/$name/$name > "$out/$1.log" 2>&1 &
sleep 25
screenshot -s "$out/$1-desktop.png" || true
if ! ps | grep -v grep | grep -q "apps/$name/$name"; then echo "$name isn't running"; cat "$out/$1.log"; exit 1; fi
ps | grep "$name" || true
open /boot/system/apps || true
sleep 4
screenshot -s "$out/$1-apps.png" || true
cat "$out/$1.log"
# what each way of drawing costs: the same 1200 frames
kill $(ps | grep "apps/$name/$name" | grep -v grep | awk '{ for (i = 1; i <= NF; i++) if ($i ~ /^[0-9]+$/) { print $i; exit } }') 2>/dev/null || true
sleep 3
for r in opengl software; do
  echo "== $r"
  ( time SDL_RENDER_DRIVER=$r KILOBYTE_TEST="1200;;$out/$1-$r.bmp;" /boot/system/apps/$name/$name ) 2>&1 | grep -v "No sound" || true
done
