#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Copies RetroBeeb (the app, built from this repository with -Pproduct=retrobeeb
# and -DKILOBYTE_PRODUCT=retrobeeb, and the server) into a clone of the private
# retrobeeb repository and commits it. Of the personal files only the BBC's
# ROMs go (the app's developer builds carry them): never make that repository
# public.
#   tools/export-retrobeeb.sh /path/to/retrobeeb-clone "commit message"
set -e
dest="$1"; msg="${2:-Update from the development repository}"
[ -d "$dest/.git" ] || { echo "not a git clone: $dest"; exit 1; }
src=$(git rev-parse --show-toplevel)
cd "$src"
list=$(mktemp)
git ls-files | while IFS= read -r f; do
  case "$f" in
    app/src/personal/assets/roms/bbc*|app/src/personal/assets/roms/amcom-*) ;;    # the BBC's
    app/src/personal/*|.github/*|site/*|docs/*|tests/*|tools/public/*|tools/export-*|README.md) continue ;;
    keystore/kilobyteduo.jks) continue ;;
  esac
  [ -f "$f" ] || continue
  if head -c 4 "$f" | grep -q "ELF"; then continue; fi
  printf '%s\n' "$f"
done > "$list"
( cd "$dest" && git ls-files -z | xargs -0 rm -f )
tr '\n' '\0' < "$list" | xargs -0 tar cf - | ( cd "$dest" && tar xf - )
cp tools/retrobeeb/README.md "$dest/README.md"
mkdir -p "$dest/.github/workflows" "$dest/tools"
cp tools/retrobeeb/server.yml "$dest/.github/workflows/server.yml"
cp tools/retrobeeb/retrofax.yml "$dest/.github/workflows/retrofax.yml"    # (RetroFax: private for now)
cp tools/retrobeeb/app.yml "$dest/.github/workflows/app.yml"
cp tools/public/smoketest.py "$dest/tools/smoketest.py"
rm -f "$list"
cd "$dest"
git add -A
git -c user.name="$(git -C "$src" config user.name)" -c user.email="$(git -C "$src" config user.email)" commit -q -m "$msg" || echo "nothing to commit"
git log --oneline -1
