#!/bin/bash
# On one of GitHub's Macs: use the newest finished Xcode (not a beta), which
# must be 27 or later: the App Store takes nothing older from April 2027, and
# 27.1 is the first with the iPhone Duo's full screen.
set -e
best=""; ver=0
for x in /Applications/Xcode*.app; do
  real=$(cd "$x" 2>/dev/null && pwd -P) || continue          # (some names are links, and can lead to a beta)
  case "$real" in *[Bb]eta*) continue ;; esac
  v=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$real/Contents/Info.plist" 2>/dev/null) || continue
  n=$(echo "$v" | awk -F. '{ print $1 * 10000 + $2 * 100 + $3 }')
  if [ "$n" -gt "$ver" ]; then ver=$n; best=$real; fi
done
if [ "$ver" -lt 270000 ]; then echo "No Xcode 27 on this Mac: run it on xcode-27"; ls -d /Applications/Xcode*; exit 1; fi
[ "$ver" -ge 270100 ] || echo "::warning::This is Xcode 27.0: on the iPhone Duo the app won't fill the screen (that needs 27.1)"
sudo xcode-select -s "$best"
xcodebuild -version
xcodebuild -showsdks | grep -i iphoneos
