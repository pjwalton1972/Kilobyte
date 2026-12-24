#!/bin/bash
# Build the app for the simulator, and see that it starts and goes on running
# on an iPhone Duo and an iPad. (Built with the iOS 27 SDK, an app
# without Apple's scene life cycle builds and installs, but won't start.)
#   simcheck.sh build <product> <app name>
#   simcheck.sh Duo|iPad <product> <app name> <folder for the pictures>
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
case "$DO" in Duo) want='^iPhone Duo' ;; *) want='iPad Pro.*13' ;; esac
DEV=$(lim 120 xcrun simctl list devices available -j | python3 -c "
import json, re, sys
d = json.load(sys.stdin)['devices']
for rt in sorted(d, reverse=True):
    for dev in d[rt]:
        if re.search(sys.argv[1], dev['name']): print(dev['udid'], dev['name'], rt.split('.')[-1]); sys.exit()" "$want")
say "$DO: ${DEV:-none}"
if [ -z "$DEV" ]; then echo "::warning::No $DO simulator on this Mac"; [ "$DO" = Duo ] && exit 0; exit 1; fi
DEV=${DEV%% *}
lim 90 xcrun simctl boot "$DEV" || true
lim 420 xcrun simctl bootstatus "$DEV" -b | tail -1 || true; say "simulator running"
# (it's busy with its own first-time chores for minutes: let those die down)
for i in $(seq 20); do L=$(sysctl -n vm.loadavg | awk '{ print int($2) }'); [ "$L" -lt 12 ] && break; sleep 15; done; say "load $L"
ok=0; for i in 1 2; do if lim 420 xcrun simctl install "$DEV" "$APP"; then ok=1; break; fi; say "install: again"; done
[ $ok = 1 ] || { echo "::error::The $DO simulator didn't take the app (that's the simulator, not the app)"; exit 1; }
say "installed"
# Start it as a person does. Refused by iOS, it's gone in a moment; otherwise it goes on running.
PID=""; for i in 1 2; do PID=$(lim 300 xcrun simctl launch --stderr="$OUT/$DO.log" "$DEV" "$ID" < /dev/null | sed -n 's/.*: \([0-9]*\)$/\1/p') || true; [ -n "$PID" ] && break; say "launch: again"; done
[ -n "$PID" ] || { echo "::error::The $DO simulator didn't launch the app"; exit 1; }
say "launched as $PID"
for i in $(seq 9); do sleep 10; kill -0 "$PID" 2>/dev/null || { echo "::error::It stopped within $((i * 10)) seconds on the $DO simulator"; tail -30 "$OUT/$DO.log"; exit 1; }; done
say "$DO: still running after 90 seconds"
tail -5 "$OUT/$DO.log" || true
if lim 120 xcrun simctl io "$DEV" screenshot "$OUT/$DO.png" > /dev/null 2>&1; then
  sips -g pixelWidth -g pixelHeight "$OUT/$DO.png" | awk '/pixel/ { print $2 }' | paste -s -d x -
  # a small copy in the log as well, since saving files from a busy Mac can fail
  sips -Z 700 -s format jpeg -s formatOptions 50 "$OUT/$DO.png" --out "$OUT/$DO.jpg" > /dev/null
  echo "::group::Picture"; echo "PIC-$DO-BEGIN"; base64 -b 200 -i "$OUT/$DO.jpg"; echo "PIC-$DO-END"; echo "::endgroup::"
else say "no picture: too slow"; fi
kill "$PID" 2>/dev/null || true
lim 120 xcrun simctl shutdown "$DEV" || true
