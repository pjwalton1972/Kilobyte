#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Puts a built server (macOS) in "RetroBeeb Server.app", with its bundled
# files, signed ad hoc, and zips it.
#   server/packaging/make-mac.sh BUILD_DIR VERSION OUT_DIR
set -e
build="$1"; version="$2"; out="$3"
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"
app="$out/RetroBeeb Server.app"
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
install -m 755 "$build/retrobeeb-server" "$app/Contents/MacOS/retrobeeb-server"
strip -x "$app/Contents/MacOS/retrobeeb-server" || true
cp "$here/../../desktop/products/retrobeeb/RetroBeeb.icns" "$app/Contents/Resources/RetroBeeb Server.icns"
sh "$here/stage-bundle.sh" "$app/Contents/Resources/bundled"
cat > "$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>RetroBeeb Server</string>
  <key>CFBundleDisplayName</key><string>RetroBeeb Server</string>
  <key>CFBundleIdentifier</key><string>uk.retrobeeb.server</string>
  <key>CFBundleExecutable</key><string>retrobeeb-server</string>
  <key>CFBundleIconFile</key><string>RetroBeeb Server.icns</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$version</string>
  <key>CFBundleVersion</key><string>$version</string>
  <key>LSMinimumSystemVersion</key><string>11.0</string>
  <key>LSUIElement</key><true/>
  <key>NSHumanReadableCopyright</key><string>(c) 2026 Pete Walton. GNU GPL v3 or later.</string>
  <key>NSLocalNetworkUsageDescription</key><string>RetroBeeb Server talks to Econet stations (BeebEm, RetroBeeb and others) on your network.</string>
</dict>
</plist>
PLIST
codesign --force --deep -s - "$app"
(cd "$out" && rm -f RetroBeeb-Server-macOS.zip && ditto -c -k --keepParent "RetroBeeb Server.app" RetroBeeb-Server-macOS.zip)
ls -la "$out"
