#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Copies RetroBeeb (the app and the server) into a clone of the public
# Retrobeeb-Public repository and commits it, with the BBC's ROMs and
# RetroBeeb's discs (app/src/main/assets and app/src/retrobeeb/assets) but no
# developer-only file (app/src/personal) nor test. The workflow and README are
# the public ones from tools/retrobeeb-public.
#   tools/export-retrobeeb-public.sh /path/to/Retrobeeb-Public-clone "commit message"
# Review with git show there, then push.
set -e
dest="$1"; msg="${2:-Update from the development repository}"
[ -d "$dest/.git" ] || { echo "not a git clone: $dest"; exit 1; }
src=$(git rev-parse --show-toplevel)
cd "$src"

list=$(mktemp)
git ls-files | while IFS= read -r f; do
  case "$f" in
    app/src/personal/*|keystore/*|.github/*|site/*|site-retrobeeb/*|docs/*|tests/*|tools/public/*|tools/retrobeeb-public/*|tools/export-*|README.md) continue ;;
    app/src/main/assets/disks/c900*|app/src/main/assets/disks/cpm22-cpc*|app/src/main/assets/disks/cpm22-pcw*|app/src/main/assets/disks/cpm22-plus3*|app/src/main/assets/disks/cpm22-altair*|app/src/main/assets/disks/cpm22-kaypro*|app/src/main/assets/disks/cpm22-osborne1*|app/src/main/assets/disks/cpm22-sorcerer*|app/src/main/assets/roms/c900.rom) continue ;;
  esac
  [ -f "$f" ] || continue
  if head -c 4 "$f" | grep -q "ELF"; then continue; fi
  printf '%s\n' "$f"
done > "$list"

# Refuse to export anything whose content matches a personal file.
( cd app/src/personal && find . -type f -exec sha1sum {} + | cut -d' ' -f1 ) | sort -u > "$list.personal"
bad=$(tr '\n' '\0' < "$list" | xargs -0 sha1sum 2>/dev/null | sort | join - "$list.personal" | head -5)
[ -z "$bad" ] || { echo "Personal content in the export:"; echo "$bad"; rm -f "$list" "$list.personal"; exit 1; }

# Replace the destination's files (keeping its .git and LICENSE) with the export.
( cd "$dest" && git ls-files -z | grep -zv '^LICENSE$' | xargs -0 rm -f )
tr '\n' '\0' < "$list" | xargs -0 tar cf - | ( cd "$dest" && tar xf - )
cp tools/retrobeeb-public/README.md "$dest/README.md"
mkdir -p "$dest/docs"
cp tools/retrobeeb-public/frontends.md "$dest/docs/frontends.md"
mkdir -p "$dest/.github/workflows" "$dest/tools"
cp tools/retrobeeb-public/app.yml "$dest/.github/workflows/app.yml"
cp tools/retrobeeb/server.yml "$dest/.github/workflows/server.yml"
cp tools/retrobeeb-public/ios.yml "$dest/.github/workflows/ios.yml"
cp .github/workflows/switch.yml "$dest/.github/workflows/switch.yml"
cp .github/workflows/haiku.yml "$dest/.github/workflows/haiku.yml"
cp .github/workflows/vita.yml "$dest/.github/workflows/vita.yml"
cp tools/public/smoketest.py "$dest/tools/smoketest.py"
rm -f "$list" "$list.personal"

cd "$dest"
git add -A
if git diff --cached --quiet; then echo "Nothing changed."; exit 0; fi
git -c user.name="$(git -C "$src" config user.name)" -c user.email="$(git -C "$src" config user.email)" commit -q -m "$msg"
git show --stat --oneline HEAD | tail -3
echo "Committed in $dest: check it, then git push."
