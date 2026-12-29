#!/usr/bin/env bash
# Builds tests/ios_device for a connected iPad or iPhone, runs it there and
# prints gtest's results; exits with their status.
#
#   CAMPELLO_IOS_TEAM=<team id> tests/ios_device/run.sh [gtest args...]
#
# CAMPELLO_IOS_TEAM: the Apple development team that signs the app;
# CAMPELLO_IOS_DEVICE: the device's identifier (default: the first one
# devicectl lists as available). The device must stay unlocked.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
build="$root/build/ios_device_tests"
team="${CAMPELLO_IOS_TEAM:?set CAMPELLO_IOS_TEAM to your Apple development team id}"
bundle=systems.leal.campello-widgets-device-tests
device="${CAMPELLO_IOS_DEVICE:-}"
if [[ -z "$device" ]]; then
    device="$(xcrun devicectl list devices 2>/dev/null |
        grep available | grep -oE '[0-9A-F]{8}-([0-9A-F]{4}-){3}[0-9A-F]{12}' | head -1)"
fi
[[ -n "$device" ]] || { echo "no iOS device available (xcrun devicectl list devices)" >&2; exit 1; }

cmake -S "$here" -B "$build" -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_DEPLOYMENT_TARGET=16.0 \
      -DCMAKE_OSX_ARCHITECTURES=arm64 > /dev/null
xcodebuild -project "$build/campello_widgets_device_tests.xcodeproj" -target campello_widgets_device_tests \
           -configuration Release -sdk iphoneos -allowProvisioningUpdates DEVELOPMENT_TEAM="$team" build -quiet
app="$(find "$build" -name campello_widgets_device_tests.app -path "*Release-iphoneos*" | head -1)"
xcrun devicectl device install app --device "$device" "$app" >/dev/null
log="$(mktemp)"
xcrun devicectl device process launch --device "$device" --console --terminate-existing "$bundle" "$@" 2>&1 |
    tee "$log" | grep -vE '^[0-9]{2}:[0-9]{2}:[0-9]{2} '
status="$(sed -nE 's/^CAMPELLO_DEVICE_TESTS_DONE ([0-9]+).*/\1/p' "$log" | tail -1)"
rm -f "$log"
[[ -n "$status" ]] || { echo "the tests didn't finish (is the device unlocked?)" >&2; exit 1; }
exit "$status"
