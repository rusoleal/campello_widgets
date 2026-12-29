#!/bin/sh
# Builds the Flutter side (profile, Impeller) and runs every mode at each layer count.
# Usage: run_flutter.sh [layer counts...]   (default: 4 16)
set -e
here=$(cd "$(dirname "$0")" && pwd)
cd "$here/flutter"
[ -d macos ] || { echo "macos/ is missing"; exit 1; }
flutter build macos --profile >/dev/null
app=build/macos/Build/Products/Profile/blend_modes_benchmark.app/Contents/MacOS/blend_modes_benchmark
counts=${*:-4 16}
for layers in $counts; do
  for mode in srcOver plus screen multiply overlay darken colorDodge softLight difference hue luminosity; do
    MODE=$mode LAYERS=$layers BENCH_SECONDS=${SECONDS_PER_RUN:-8} perl -e 'alarm 60; exec @ARGV' "$app" 2>/dev/null | grep RESULT || echo "RESULT flutter mode=$mode layers=$layers failed"
  done
done
