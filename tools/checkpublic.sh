#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Fails if the public APK carries any file from the developer build's own
# assets (matched by name or by content). Usage: tools/checkpublic.sh app-public-release.apk
# (or an App Bundle, .aab, whose assets are under base/)
set -e
apk="$1"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
unzip -q "$apk" 'assets/*' 'base/assets/*' -d "$tmp" || true
[ -d "$tmp/base/assets" ] && mv "$tmp/base/assets" "$tmp/assets"
if [ ! -d app/src/personal/assets ]; then echo "No personal assets here: nothing to check."; exit 0; fi
( cd app/src/personal/assets && find . -type f -exec sha1sum {} + ) > "$tmp/personal.sha1"
bad=0
for f in $(cd "$tmp/assets" && find . -type f); do
  sum=$(sha1sum "$tmp/assets/$f" | cut -d' ' -f1)
  if grep -q "^$sum " "$tmp/personal.sha1" || grep -q "  $f\$" "$tmp/personal.sha1"; then
    echo "Personal-only file in the public APK: assets/${f#./}"
    bad=1
  fi
done
[ $bad -eq 0 ] && echo "Public APK is clean: $(cd "$tmp/assets" && find . -type f | wc -l) asset files, none personal-only."
exit $bad
