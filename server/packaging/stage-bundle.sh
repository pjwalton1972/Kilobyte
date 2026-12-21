#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Puts the ROMs and software each file server needs (for the admin page's
# one-click set-up) in a folder, laid out as in the server's data folder.
#   server/packaging/stage-bundle.sh DEST
set -e
here=$(cd "$(dirname "$0")" && pwd)
b="$1"
roms="$here/../../app/src/main/assets/roms"
mkdir -p "$b/roms" "$b/level3" "$b/mdfs" "$b/enet"
for r in bbc-os12.rom bbc-basic2.rom bbc-dfs226.rom bbc-teletext.rom bbc-adfs130.rom bbc-dnfs.rom bbc-tube6502.rom; do
  install -m 644 "$roms/$r" "$b/roms/"
done
install -m 644 "$roms/amcom-wfs634b.rom" "$b/enet/"
install -m 644 "$here/../bundled/level3/"* "$b/level3/"
install -m 644 "$here/../bundled/mdfs/"* "$b/mdfs/"
install -m 644 "$here/../bundled/NOTICES.txt" "$b/"
