#!/bin/bash
# Build the app for the simulator, and see that it starts and draws on an
# iPhone Duo, another iPhone and an iPad. (Built with the iOS 27 SDK, an app
# without Apple's scene life cycle builds and installs, but won't start.)
#   simcheck.sh build <product> <app name>
#   simcheck.sh Duo|iPhone|iPad <product> <app name> <folder for the pictures>
# A step each, all with time limits: a simulator can hang the whole Mac.
set -e
DO="$1"; PRODUCT="$2"; NAME="$3"
B="${RUNNER_TEMP:-/tmp}/ios-sim"
say() { echo "$(date +%T) $*"; }
lim() { perl -e 'alarm shift; exec @ARGV or exit 127' "$@"; }        # lim <seconds> <command>: macOS has no timeout
if [ "$DO" = build ]; then
  cmake -S desktop -B "$B" -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DKILOBYTE_PRODUCT="$PRODUCT"
  say "configured"
  xcodebuild -project "$B/Kilobyte.xcodeproj" -scheme Kilobyte -configuration Release -sdk iphonesimulator \
    -destination 'generic/platform=iOS Simulator' -derivedDataPath "$B/dd" ARCHS=arm64 CODE_SIGNING_ALLOWED=NO -quiet build
  say "built"; exit 0
fi
mkdir -p "$4"; OUT=$(cd "$4" && pwd)
APP=$(find "$B" -name "$NAME.app" -path '*iphonesimulator*' -type d | head -1)
[ -n "$APP" ] || { echo "No app was built"; exit 1; }
ID=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$APP/Info.plist")
case "$DO" in Duo) want='^iPhone Duo' ;; iPhone) want='^iPhone [0-9]+ Pro$' ;; *) want='iPad Pro.*13' ;; esac
DEV=$(lim 120 xcrun simctl list devices available -j | python3 -c "
import json, re, sys
d = json.load(sys.stdin)['devices']
for rt in sorted(d, reverse=True):
    for dev in d[rt]:
        if re.search(sys.argv[1], dev['name']): print(dev['udid'], dev['name'], rt.split('.')[-1]); sys.exit()" "$want")
say "$DO: ${DEV:-none}"
if [ -z "$DEV" ]; then echo "::warning::No $DO simulator on this Mac"; [ "$DO" = Duo ] && exit 0; exit 1; fi
DEV=${DEV%% *}
lim 60 xcrun simctl boot "$DEV" || true
lim 420 xcrun simctl bootstatus "$DEV" -b | tail -2; say "simulator running"
lim 180 xcrun simctl install "$DEV" "$APP"; say "installed"
shot="$OUT/$DO.bmp"; rm -f "$shot"
SIMCTL_CHILD_KILOBYTE_TEST="200;;$shot;" lim 150 xcrun simctl launch --console-pty --terminate-running-process "$DEV" "$ID" > "$OUT/$DO.log" 2>&1 < /dev/null || true
say "test run over"; lim 60 xcrun simctl io "$DEV" screenshot "$OUT/$DO-screen.png" > /dev/null 2>&1 || true
bad=0
if [ -s "$shot" ]; then
  sips -s format png "$shot" --out "$OUT/$DO.png" > /dev/null; rm "$shot"
  say "$DO: started, $(sips -g pixelWidth -g pixelHeight "$OUT/$DO.png" | awk '/pixel/ { print $2 }' | paste -s -d x -)"
else echo "::error::It didn't start on the $DO simulator"; tail -20 "$OUT/$DO.log"; bad=1; fi
# and as a person starts it, with the whole screen as it shows it
if [ $bad = 0 ]; then
  lim 60 xcrun simctl launch --terminate-running-process "$DEV" "$ID" < /dev/null || true
  sleep 10; lim 60 xcrun simctl io "$DEV" screenshot "$OUT/$DO-screen.png" > /dev/null 2>&1 || true
fi
lim 90 xcrun simctl shutdown "$DEV" || true
exit $bad
