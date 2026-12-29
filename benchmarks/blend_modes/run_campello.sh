#!/bin/sh
# Builds the campello_widgets side (Release) and runs every mode at each layer count.
# Usage: run_campello.sh [layer counts...]   (default: 4 16)
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
build="$root/build/blend-bench"
cmake -S "$here/campello" -B "$build" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$build" --target blend_modes_benchmark -j 8 >/dev/null
app="$build/blend_modes_benchmark.app/Contents/MacOS/blend_modes_benchmark"
counts=${*:-4 16}
for layers in $counts; do
  for mode in srcOver plus screen multiply overlay darken colorDodge softLight difference hue luminosity; do
    MODE=$mode LAYERS=$layers BENCH_SECONDS=${SECONDS_PER_RUN:-8} perl -e 'alarm 60; exec @ARGV' "$app" 2>/dev/null | grep RESULT || echo "RESULT campello mode=$mode layers=$layers failed"
  done
done
