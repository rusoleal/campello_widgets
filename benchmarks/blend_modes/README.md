# Blend-mode benchmark: campello_widgets against Flutter (Impeller)

The same scene on both sides: a 16 × 9 grid of colours filling a 1280 × 720
window, then `LAYERS` layers, each `saveLayer` over the whole window with
`MODE` holding a moving disc and bar. Every frame repaints. Each run warms up
for 2 seconds, measures for `SECONDS_PER_RUN` (default 8) and prints one
`RESULT` line: frames shown per second and the time between them.

```sh
./run_flutter.sh 4 16     # Flutter, profile build, Impeller (Info.plist forces it)
./run_campello.sh 4 16    # campello_widgets, Release
```

Run both on the same machine, idle (no builds), with the window on the
same display; compare `fps` per mode and layer count. `srcOver`, `plus` and
`screen` are the fixed-function baseline; `multiply` to `luminosity` read
what's under each layer (ADVANCED_BLEND_MODES_PROPOSAL.md).

The Flutter side needs Flutter on `PATH`. Its macOS host is checked in: the
window is 1280 × 720 (`MainFlutterWindow.swift`) and Impeller is forced
(`FLTEnableImpeller` in `Info.plist`).

## Results

None yet.
