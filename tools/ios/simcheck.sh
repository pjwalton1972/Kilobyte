#!/bin/bash
# Build the app for the simulator, and see that it starts and draws on an
# iPhone Duo, another iPhone and an iPad. (Built with the iOS 27 SDK, an app
# without Apple's scene life cycle builds and installs, but won't start.)
# simcheck.sh <product> <app name> <folder for the pictures>
set -e
PRODUCT="$1"; NAME="$2"; mkdir -p "$3"; OUT=$(cd "$3" && pwd)
B="${RUNNER_TEMP:-/tmp}/ios-sim"
cmake -S desktop -B "$B" -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DKILOBYTE_PRODUCT="$PRODUCT"
xcodebuild -project "$B/Kilobyte.xcodeproj" -scheme Kilobyte -configuration Release -sdk iphonesimulator \
  -destination 'generic/platform=iOS Simulator' -derivedDataPath "$B/dd" ARCHS=arm64 CODE_SIGNING_ALLOWED=NO -quiet build
APP=$(find "$B" -name "$NAME.app" -path '*iphonesimulator*' -type d | head -1)
[ -n "$APP" ] || { echo "No app was built"; exit 1; }
ID=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$APP/Info.plist")
/usr/libexec/PlistBuddy -c 'Print :DTSDKName' "$APP/Info.plist" || true
pick() {   # the newest simulator whose name matches
  xcrun simctl list devices available -j | python3 -c "
import json, re, sys
d = json.load(sys.stdin)['devices']
for rt in sorted(d, reverse=True):
    for dev in d[rt]:
        if re.search(sys.argv[1], dev['name']): print(dev['udid']); sys.exit()" "$1"
}
bad=0
for want in "Duo|^iPhone Duo" "iPhone|^iPhone [0-9]+ Pro$" "iPad|iPad Pro.*13"; do
  kind=${want%%|*}; DEV=$(pick "${want#*|}")
  if [ -z "$DEV" ]; then echo "::warning::No $kind simulator on this Mac"; [ "$kind" = Duo ] || bad=1; continue; fi
  xcrun simctl boot "$DEV" 2>/dev/null || true
  xcrun simctl bootstatus "$DEV" -b > /dev/null
  xcrun simctl install "$DEV" "$APP"
  shot="$OUT/$kind.bmp"; rm -f "$shot"
  SIMCTL_CHILD_KILOBYTE_TEST="200;;$shot;" xcrun simctl launch --console-pty --terminate-running-process "$DEV" "$ID" > "$OUT/$kind.log" 2>&1 &
  P=$!
  for i in $(seq 180); do kill -0 $P 2>/dev/null || break; sleep 1; done
  kill $P 2>/dev/null || true
  if [ -s "$shot" ]; then
    sips -s format png "$shot" --out "$OUT/$kind.png" > /dev/null; rm "$shot"
    echo "$kind: started, $(sips -g pixelWidth -g pixelHeight "$OUT/$kind.png" | awk '/pixel/ { print $2 }' | paste -s -d x -)"
  else echo "::error::It didn't start on the $kind simulator"; tail -20 "$OUT/$kind.log"; bad=1; fi
  # and as a person starts it, with the picture as the whole screen shows it
  xcrun simctl launch --terminate-running-process "$DEV" "$ID" || bad=1
  sleep 8; xcrun simctl io "$DEV" screenshot "$OUT/$kind-screen.png" > /dev/null 2>&1 || true
  xcrun simctl shutdown "$DEV" || true
done
exit $bad
