#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Zips a built server (Windows) with its bundled files: a "RetroBeeb Server"
# folder to put anywhere.
#   server/packaging/make-win.sh BUILD_DIR OUT_DIR
set -e
build="$1"; out="$2"
here=$(cd "$(dirname "$0")" && pwd)
dir="$out/RetroBeeb Server"
rm -rf "$dir"
mkdir -p "$dir"
cp "$build/RetroBeeb Server.exe" "$dir/"
${STRIP:-x86_64-w64-mingw32-strip} "$dir/RetroBeeb Server.exe" || true
sh "$here/stage-bundle.sh" "$dir/bundled"
cp "$here/../../LICENSE" "$dir/LICENSE.txt" 2>/dev/null || true
(cd "$out" && rm -f RetroBeeb-Server-Windows-x64.zip && zip -qr RetroBeeb-Server-Windows-x64.zip "RetroBeeb Server")
ls -la "$out"
