# Proposal: display modes and frames on the display's refresh

Status: **accepted** (2026-12-21), with the decisions at the end. macOS done:
1 in 0.52.0, 2–4 in 0.53.0 (campello_gpu 0.47.0). Windows next.

What macOS taught, beyond the plan:

- A switch for the app's lifetime (`kCGConfigureForAppOnly`) only takes
  effect in a regular app that has been active: a command-line process's is
  reported by CoreGraphics while the display keeps its timing. Once applied
  it stays while other apps are in front.
- Frames reach the display some refreshes after the display link's next one
  (the compositor): 2 at 60 Hz, 3–5 at 24 and 144 Hz on the test machine. So
  `FrameTarget::present_ns` is the link's next refresh plus that latency,
  and frames are presented at it: they wait for their refresh instead of
  arriving early or late.
- That latency can't be learned from when frames are shown: presented at
  their target, they show then even when they could have been earlier, so
  it only ever rose (0.53.0: a slow start in campello_fui left it at 9
  refreshes, 150 ms). From 0.54.0 a late frame raises it at once, and it
  comes down when the GPU finished every recent frame (campello_gpu 0.48's
  `gpuDoneNs`) three refreshes or more before its present, keeping two.
  From 0.54.1 a late frame raises it no further than what the GPU needed
  plus those two (a display holding frames while it changes mode had pushed
  it to 49), and after a lowering the next step is judged on 8 frames
  rather than 31: settled in about 9 s rather than 35.
  Frames are also presented half a refresh before their target: "at a time"
  is the first refresh at or after it, and a predicted refresh a hair late
  held every frame a refresh too long.
- A display switched again within a few seconds of being put back keeps its
  old timing although CoreGraphics reports the new mode: `measured_hz` shows
  it, and the app's re-sync (switching away and back) is the way out.
- `measured_hz` is a least-squares fit over the refreshes: the first and
  last timestamps alone wobbled by 0.3%. Touches campello_widgets and
campello_gpu.

Requested by campello_fui for **camera sync** (its D-063): a screen filmed
on set must not flicker, roll or stutter in the shot. Without genlock
hardware, the next best thing is to run the display at the camera's rate
(24, 23.976, 25, 29.97, 48, 50 Hz…), draw exactly one new picture per
refresh, and know which refresh each picture lands on. Every piece is general:
video players (24p content on a 24 Hz mode, no 3:2 judder), presentation and
signage apps, games with frame pacing, and latency tools need the same.

| # | Item | Library | Size |
|---|------|---------|------|
| 1 | Display modes: list them, switch one for the app's lifetime, restore | widgets | M |
| 2 | Refresh-paced windows: one frame per refresh, its target display time | widgets | M |
| 3 | Presents at a chosen time, and when they really reached the display | gpu | M |
| 4 | Missed refreshes reported per window | widgets | S |

1 is independent. 2 needs 3 for exact times (it works without, a refresh
late at worst). 4 falls out of 3. **macOS first** (the development machine),
then **Windows** (the Windows machine). Linux, iOS, Android and the web are
out of scope (see the end).

---

## Today

- `DisplayInfo` has the current mode's `refresh_hz` (a float: 23.976 Hz
  and 24 Hz are told apart, but nothing says it's 24000/1001), and its pixel
  size. There is no list of modes and no way to change one.
- Windows draw **on demand**: `View::requestFrame()` marks the MTKView as
  needing display (macOS), or posts a frame (Windows); the frame is drawn at
  the next opportunity and presented "at the first vsync after the GPU
  finishes" (`presentDrawable:`). Nobody knows *which* refresh that is.
- The ticker (`TickerScheduler`) runs from the **main** window's frames.
  A second window (an output on another display, possibly at another rate)
  draws whenever the main window's ticker asks it to.
- `Surface::supportsPresentTiming()` is true only on Android Vulkan
  (`VK_GOOGLE_display_timing`); Metal and DirectX report the time a frame was
  *submitted* (`FramePresentKind::submitted`).

So an app can't set 24 Hz, can't draw once per refresh of a given display,
and can't tell when a frame missed its refresh.

---

## 1. Display modes

```cpp
// inc/campello_widgets/ui/displays.hpp
struct DisplayMode
{
    uint32_t width  = 0;          // the desktop's size in this mode ("looks like")
    uint32_t height = 0;
    uint32_t pixel_width  = 0;    // what the display is sent
    uint32_t pixel_height = 0;
    /// The refresh rate exactly: 24000/1001 for "23.976". Where the platform
    /// gives only a decimal number (macOS's CGDisplayModeGetRefreshRate), the
    /// nearest video rate (n or n * 1000/1001) within 0.005 Hz, else rounded
    /// to 1/1000 Hz.
    uint32_t refresh_num  = 60;
    uint32_t refresh_den  = 1;
    bool     interlaced = false;
    /// The platform's own name for the mode, opaque (to tell apart two modes
    /// that look the same here).
    std::string id;

    double refreshHz() const;
    bool operator==(const DisplayMode&) const = default;
};

struct DisplayInfo
{
    // ... as today, plus:
    DisplayMode mode;  ///< The current one (refresh_hz and pixel_* stay, from it).
};

class Displays
{
public:
    // ... as today, plus:

    /// Every mode the display offers, as the platform lists them (the usable
    /// ones only: no modes the display's EDID rejects). Empty for an unknown
    /// display, or where the platform can't tell.
    static std::vector<DisplayMode> modes(std::string_view display_id);

    /// Switches `display_id` to `mode` (one from modes()) **for this app's
    /// lifetime**: the platform restores the user's mode when the app quits,
    /// or crashes. Subscribers hear of it as a change. Returns false if the
    /// display is gone or refused the mode.
    static bool setMode(std::string_view display_id, const DisplayMode& mode);

    /// Puts back the mode the display had before the first setMode().
    static void restoreMode(std::string_view display_id);

    /// Tests, with setForTesting(): a display's modes; setMode() then
    /// changes the test list.
    static void setModesForTesting(std::string display_id, std::vector<DisplayMode> modes);
};
```

- **macOS:** `CGDisplayCopyAllDisplayModes` (with
  `kCGDisplayShowDuplicateLowResolutionModes`, so the 24 Hz variants of a
  resolution are listed), `CGBeginDisplayConfiguration` +
  `CGConfigureDisplayWithDisplayMode` + `CGCompleteDisplayConfiguration(…,
  kCGConfigureForAppOnly)`: the system restores it at exit, crash included.
  restoreMode() configures the mode saved before the first switch. Checked
  on a 144 Hz monitor: to 24 Hz and back, and a process that switched to
  24 Hz then crashed left it at 144 Hz. Monitors list whole rates only here
  (24, 25, 30, 50, 60, 100, 120, 144 Hz), though as decimals a hair off
  (24.0000001), hence the snapping.
- **Windows:** `QueryDisplayConfig` / `DisplayConfigGetDeviceInfo` give the
  rational `vSyncFreq` (EnumDisplaySettingsEx only gives whole Hz, so 23.976
  and 24 both read "24"); modes listed with `EnumDisplaySettingsEx`, matched
  to the rational rates through the target's `DISPLAYCONFIG_VIDEO_SIGNAL_INFO`.
  Switched with `SetDisplayConfig` (or `ChangeDisplaySettingsEx` with
  `CDS_FULLSCREEN`, which Windows undoes when the app exits). Restoring after
  a crash: `CDS_FULLSCREEN` is undone by the system; to check on the Windows
  machine.
- A display that doesn't offer the rate simply isn't listed with it: the app
  says so (most monitors offer 50 and 60; many 24, 25, 30; TVs and
  projectors usually 23.976 and 24 too).

## 2. Refresh-paced windows

Today a window draws when asked. A refresh-paced window draws **once per
refresh of its own display**, and while drawing it knows the time that
refresh will reach the display.

```cpp
// inc/campello_widgets/ui/platform_windowing.hpp
struct WindowOptions
{
    // ... as today, plus:
    /// Draw once per refresh of the window's display, driven by that
    /// display's refresh (not the main window's), whether or not anything
    /// asked for a frame. See View::frameTarget().
    bool refresh_paced = false;
};

class PlatformWindow
{
    // ... plus, for windows already open:
    virtual void setRefreshPaced(bool paced) = 0;
};

// inc/campello_widgets/ui/view.hpp
struct FrameTarget
{
    /// steady_clock nanoseconds at which the frame being built is meant to
    /// reach the display (the refresh it's drawn for). 0 outside a paced
    /// frame.
    uint64_t present_ns = 0;
    /// That refresh's number, counting the display's refreshes since the
    /// window became paced (gaps when refreshes are missed).
    uint64_t refresh    = 0;
    /// The display's refresh period, measured (not the nominal rate): what
    /// the next present_ns will be ahead.
    uint64_t period_ns  = 0;
};

class View
{
    // ... plus:
    /// While a paced window builds a frame: its target. An app picks what
    /// to draw from present_ns, not from "now", so the picture matches the
    /// moment it's seen.
    FrameTarget frameTarget() const;
    /// Called on the UI thread before each paced frame is built.
    void setPacedFrameCallback(std::function<void(const FrameTarget&)> cb);
};
```

- **macOS:** a `CVDisplayLink` per display (or `CAMetalDisplayLink` on
  macOS 14+, which hands out the drawable with its
  `targetPresentationTimestamp`). Each callback hops to the UI thread with
  the target time, builds the frame, and presents it at that time (3). The
  window's `CampelloMTKView` stays `paused`; the link drives it.
- **Windows:** a waitable swap chain
  (`DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT`, latency 1) for the
  window, waited on a thread that posts to the UI thread; the refresh time
  from `IDXGISwapChain::GetFrameStatistics` (`SyncQPCTime`,
  `PresentRefreshCount`) or `DwmGetCompositionTimingInfo`. A full-screen
  borderless window on its own display gets independent flip from DWM; to
  check that it does.
- The **ticker** stays on the main window. A paced window draws on its own
  display's refresh even when the main window's display runs at another rate
  (the point: the editor at 60 Hz, the output at 24 Hz).
- A paced window that's hidden, minimized or on a disconnected display stops
  drawing; it starts again on its own.

## 3. Presents at a time, and when they reached the display (campello_gpu)

```cpp
// inc/campello_gpu/surface.hpp
/// Present no earlier than this steady_clock time (0: as soon as possible,
/// as today). The frame is shown on the first refresh at or after it.
void setNextPresentTime(uint64_t steady_ns);
```

And `supportsPresentTiming()` / `getPastPresentTimings()` (which exist, for
Android) implemented on:

- **Metal:** `presentDrawable:atTime:` (Mach time converted to and from
  steady_clock), and `addPresentedHandler` with the drawable's
  `presentedTime` (0 when it was never shown: a missed or dropped frame).
- **DirectX 12:** `Present1` with sync interval 1 when the time's refresh is
  next, holding the present otherwise; `GetFrameStatistics` /
  `GetLastPresentCount` to tie each present id to the refresh it reached.

## 4. Missed refreshes

```cpp
// inc/campello_widgets/ui/view.hpp
struct PacingStats
{
    uint64_t frames   = 0;  ///< Paced frames presented.
    uint64_t missed   = 0;  ///< Refreshes that showed the previous frame again.
    uint64_t late     = 0;  ///< Frames that reached the display after their target.
    double   measured_hz = 0; ///< The display's real rate, over the last few seconds.
};
PacingStats pacingStats() const;  // and resetPacingStats()
```

From 3's display times where the platform has them, from the refresh count
otherwise. `measured_hz` is what an operator compares with the camera: two
"24 Hz" clocks differ by tens of parts per million, and that difference is
what slowly moves a rolling bar.

---

## What campello_fui does with it (for context, not this library's work)

- An output gets a **camera rate** (off, or a rate: the project's or another).
  On open, the app picks the display's mode at that rate (at its current
  resolution), switches to it, and opens the output paced.
- Each paced frame shows the show's frame at `present_ns` (its player clock
  mapped to the steady clock, as playback and chase already do), so every
  refresh shows the frame meant for that moment, on every display.
- The output's inspector shows the mode, the measured rate, and missed frames.

## The phase, honestly

A rolling bar comes from where the panel is in its refresh when the camera's
shutter opens. Locking both to the same nominal rate makes the bar stand
almost still; to move it out of shot means moving the display's refresh phase.
A computer can't do that directly:

- **Re-sync:** switching the mode away and back starts the display's timing
  again at a new, effectively random phase. An operator presses it until the
  bar is out of shot. Cheap, works everywhere, a second of black on that
  display.
- **Drift:** without genlock, the two clocks differ by tens of ppm, so the
  bar crosses the picture every several minutes (50 ppm at 24 Hz: one
  refresh every ~14 min). `measured_hz` shows it; re-sync between takes is
  the workaround.
- **True genlock** (a DeckLink card's reference input, or NVIDIA Quadro Sync)
  fixes both, later, if sets need it.

So this proposal gives the app what it needs for "matched rate, one frame per
refresh, re-sync", and doesn't promise a continuous phase control.

## Out of scope

- **iOS / Android:** external displays' modes aren't the app's to set
  (AirPlay, HDMI adapters pick them); `preferredFrameRateRange` and Android's
  `setFrameRate` are hints only. The network viewers already run at the
  panel's rate.
- **Linux:** XRandR / DRM modes are possible; after macOS and Windows.
- **The web:** no control over modes.

## Decisions

1. **The library snaps to the video rates.** Every app that asks for "23.976"
   needs the same snapping, and Windows already gives exact rationals, so the
   library gives the same answer on both. `refresh_hz` (the float) stays for
   apps that don't care.
2. **Pacing is a window option.** What it paces is a window's presents, and
   the target time only means something for the surface it's presented on.
   An offscreen render doesn't need it (it isn't shown). A separate
   `DisplayLink` object can come later if an app needs refresh times with no
   window.
3. **Mode changes last for the app's lifetime only.** A crash or a quit puts
   the operator's desktop back as it was, which matters on a set. Permanent
   changes belong in System Settings.
4. **Checking without a pro camera:**
   - Missed frames and the measured rate are counted by the library (4), so
     pacing is checked by numbers, not by eye.
   - Judder shows on any phone filming at 24 or 25 fps.
   - Rolling bars need a settable shutter. Phone apps that set shutter angle
     and frame rate (Blackmagic Camera on iOS and Android, free) can show
     them; a real cinema camera check waits for a set.
