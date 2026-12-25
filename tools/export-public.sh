#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Copies this repository's current files into a clone of the public one,
# leaving out the developer-only files, and commits them. README.md loses its
# <!-- personal --> ... <!-- /personal --> parts and gains its
# <!-- public-only ... public-only --> parts.
# Usage: tools/export-public.sh /path/to/Kilobyte-clone "commit message"
# Review with git show there, then push.
set -e
dest="$1"; msg="${2:-Update from the development repository}"
[ -d "$dest/.git" ] || { echo "not a git clone: $dest"; exit 1; }
src=$(git rev-parse --show-toplevel)
cd "$src"

# Every tracked file except the private ones.
list=$(mktemp)
git ls-files | while IFS= read -r f; do
  case "$f" in
    app/src/personal/*|app/src/retrobeeb/assets/*|keystore/*|.github/workflows/*|site-retrobeeb/*) continue ;;
    tests/roms/*) readlink "$f" | grep -q "/personal/\|/retrobeeb/assets/" && continue ;;
  esac
  [ -f "$f" ] || [ -L "$f" ] || continue
  # Not the built tests; a firmware image may be an ELF file, though.
  case "$f" in
    app/src/main/assets/roms/*) ;;
    *) if [ -f "$f" ] && head -c 4 "$f" | grep -q "ELF"; then continue; fi ;;
  esac
  printf '%s\n' "$f"
done > "$list"

# Refuse to export anything whose content matches a personal file.
( cd app/src/personal && find . -type f -exec sha1sum {} + | cut -d' ' -f1 ) | sort -u > "$list.personal"
bad=$(tr '\n' '\0' < "$list" | xargs -0 sha1sum 2>/dev/null | sort | join - "$list.personal" | head -5)
[ -z "$bad" ] || { echo "Personal content in the export:"; echo "$bad"; exit 1; }

# Replace the destination's files (keeping its .git) with the export.
( cd "$dest" && git ls-files -z | xargs -0 rm -f )
tr '\n' '\0' < "$list" | xargs -0 tar cf - | ( cd "$dest" && tar xf - )
python3 - "$dest/README.md" <<'PY'
import re, sys
p = sys.argv[1]; s = open(p).read()
s = re.sub(r'<!-- personal -->.*?<!-- /personal -->\n', '', s, flags=re.S)
s = re.sub(r'<!-- public-only\n(.*?)public-only -->\n', r'\1', s, flags=re.S)
open(p, 'w').write(s)
PY
mkdir -p "$dest/.github/workflows"
cp tools/public/build.yml "$dest/.github/workflows/build.yml"
cp .github/workflows/haiku.yml "$dest/.github/workflows/haiku.yml"
cp tools/public/ios.yml "$dest/.github/workflows/ios.yml"
rm -f "$list" "$list.personal"

cd "$dest"
git add -A
if git diff --cached --quiet; then echo "Nothing changed."; exit 0; fi
git commit -q -m "$msg"
git show --stat --oneline HEAD | tail -3
echo "Committed in $dest: check it, then git push."
