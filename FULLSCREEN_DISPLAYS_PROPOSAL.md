# Proposal: displays, full-screen windows and set-output basics

Status: **accepted** (2026-12-04), in progress: macOS and Windows done,
Linux left. Decisions from review:

1. Full screen is a **borderless window covering the display**, not macOS
   native full screen (Spaces) or exclusive mode (DXGI).
2. Display ids from **hardware** (CoreGraphics / EDID serials, falling back
   to unit number or connector).
3. On disconnect, the library **keeps the window and reports**
   (`on_display_changed`); the app decides.
4. Keep-awake is **per window** (`keep_display_awake`).
5. **macOS first, in its own release**; Windows, then Linux, follow.

Requested by campello_fui, whose output windows must each cover a chosen
display (a monitor on set, a projector, an LED-wall processor's input),
come back on the same display when the show is reopened, and survive a
cable being pulled. Every item is general: kiosks, presentation and slide
apps, digital signage, video playback, games and second-screen apps need the
same pieces.

| # | Item | Size |
|---|------|------|
| 1 | `Displays`: list the displays, with stable ids, and hear about changes | M |
| 2 | Windows on a chosen display, full screen (`WindowOptions`, `PlatformWindow`) | M |
| 3 | A hidden mouse cursor (`SystemMouseCursor::none`) | S |
| 4 | Keep the display awake while a window shows (`keep_display_awake`) | S |

1 comes first: 2 names displays by its ids. 3 and 4 are independent and
small. Work goes platform by platform: **macOS** first (the development
machine, verified there), then **Windows** (on the Windows machine), then
**Linux** X11 and Wayland (built in CI, checked on a Linux machine later).
iOS, Android and the web are out of scope here (see the end).

---

## Today

- `WindowOptions` has a title, a size, an optional `position` (logical
  pixels, measured from the top-left of the *main* screen on macOS) and a
  kind. Nothing says which display, and nothing makes a window full screen.
- There is no way to list displays. Each platform looks at screens
  internally only: the macOS refresh rate (`campelloScreenRefreshHz`),
  centring dialogs on a monitor on Windows (`MonitorFromWindow`), Wayland
  output scales (`wl_output.scale`), the X11 refresh rate through XRandR.
- iOS already has `WindowKind::external_display`: windows the platform opens
  when a display connects. Desktops have nothing comparable.
- `SystemMouseCursor` has no "hidden" value, and nothing stops a display
  from sleeping or the screensaver from starting.

campello_fui works around all of it: output windows open at half size, and
the operator drags them onto the displays and maximizes them by hand, before
every take.

---

## 1. `Displays`

```cpp
// inc/campello_widgets/ui/displays.hpp
struct DisplayInfo
{
    /// Stable id: the same physical display gets the same id across
    /// reconnects, restarts and port changes where the platform allows it
    /// (see "Identity"). What apps store in documents.
    std::string id;
    /// For people: "DELL U2720Q", "Built-in Retina Display", "HDMI-1".
    std::string name;
    /// In the desktop's logical coordinate space: (0, 0) is the top-left of
    /// the primary display, y grows down, on every platform.
    Rect  bounds;
    /// `bounds` minus menu bars, docks and task bars.
    Rect  work_area;
    float device_pixel_ratio = 1.0f;
    /// The current mode, physical pixels.
    uint32_t pixel_width  = 0;
    uint32_t pixel_height = 0;
    float    refresh_hz   = 60.0f;
    bool     primary      = false;
    bool     built_in     = false;  ///< A laptop's own panel.
};

class Displays
{
public:
    /// Every connected display, primary first, then in the platform's
    /// order. Empty where the platform can't tell (web, headless).
    static std::vector<DisplayInfo> all();
    static std::optional<DisplayInfo> find(std::string_view id);

    /// Called on the UI thread after displays connect, disconnect, or
    /// change mode, scale or arrangement. Returns an id for unsubscribe().
    static uint64_t subscribe(std::function<void()> on_changed);
    static void     unsubscribe(uint64_t id);

    /// Tests: replace what all() returns and fire the subscribers.
    static void setForTesting(std::optional<std::vector<DisplayInfo>> displays);
};
```

### Identity

The id is the part that matters most: a show file says "output 2 goes to
`<id>`", and it must still mean that projector tomorrow, on whichever port.

| Platform | Source | Id |
|---|---|---|
| macOS | `CGDisplayVendorNumber`, `ModelNumber`, `SerialNumber` (CoreGraphics), name from `NSScreen.localizedName` | `"mac:<vendor>-<model>-<serial>"`; with no serial (some adapters, projectors), `"mac:<vendor>-<model>-u<CGDisplayUnitNumber>"` |
| Windows | `QueryDisplayConfig` + `DisplayConfigGetDeviceInfo` (`DISPLAYCONFIG_TARGET_DEVICE_NAME`): the monitor's device path, which includes EDID manufacturer, product and instance | `"win:<monitorDevicePath>"` |
| X11 | XRandR 1.5 monitors (`XRRGetMonitors`) and the output's `EDID` property | `"x11:<edid vendor>-<product>-<serial>"`, falling back to the output name (`"x11:HDMI-1"`) |
| Wayland | `wl_output` v4 `name` (connector, `"HDMI-A-1"`) and `description`; `xdg_output` for logical geometry | `"wl:<connector>"`. Wayland gives no EDID serial: two identical projectors are told apart by connector |

Two identical displays with no serial are told apart by their unit number or
connector, so swapping their cables swaps them. Apps that care, like
campello_fui, can show an "identify" pattern on each output to check.

### Changes

macOS: `NSApplicationDidChangeScreenParametersNotification`. Windows:
`WM_DISPLAYCHANGE` and `WM_DPICHANGED` (a hidden message window). X11:
`RRScreenChangeNotify`. Wayland: registry `global` / `global_remove` for
`wl_output`, and its `done` events. Subscribers run once per burst, not once
per event (a monitor waking sends several).

---

## 2. Windows on a chosen display, full screen

```cpp
struct WindowOptions
{
    // ... as today ...

    /// Open on this display (a DisplayInfo::id): centred in its work area,
    /// or at `position` relative to its top-left. Empty, or a display that
    /// isn't connected: the platform's choice, as today.
    std::string display;

    /// Cover the whole display: no title bar or borders, above menu bars,
    /// docks and task bars. The window's size becomes the display's.
    bool full_screen = false;
};

class PlatformWindow
{
public:
    // ... as today ...

    /// Moves the window to `display` and makes it cover it (or, with
    /// `full_screen` false, restores the window, on that display).
    /// An empty id: the display the window is on now.
    virtual void setFullScreen(bool full_screen, const std::string& display = {});
    virtual bool isFullScreen() const;
    /// The display the window is on (most of its area), or empty.
    virtual std::string displayId() const;

    /// The window moved to another display (by the user, or the system,
    /// e.g. its display was disconnected).
    std::function<void()> on_display_changed;
};
```

`WindowController` forwards `setFullScreen`, `isFullScreen` and `displayId`.

### What "full screen" means here

A borderless window exactly the size of the display, above everything else
that normally sits on it. It is **not** the platform's "full screen mode":

- **macOS's native full screen** moves the window to its own Space, with an
  animation, a menu bar that slides in at the top, and Space switching that
  depends on "Displays have separate Spaces". An output that shows the
  desktop for a second while switching is a ruined take.
- **Exclusive full screen on Windows** (DXGI) changes the display mode,
  flickers when focus moves, and is unnecessary: a borderless window that
  covers its monitor gets the same direct flip from DWM, at the same
  latency.

Per platform:

| Platform | How |
|---|---|
| macOS | `NSWindowStyleMaskBorderless` (with `canBecomeKeyWindow` YES, so it still takes keys: actors type on set outputs), frame = `NSScreen.frame`, level above the menu bar and the Dock (`NSMainMenuWindowLevel + 1`), `collectionBehavior` `canJoinAllSpaces`, `fullScreenAuxiliary`, `stationary`, `ignoresCycle`. The level alone covers the menu bar and Dock, so `presentationOptions` (app-wide, and only while the app is active) isn't needed. On a display with a camera notch, `NSScreen.safeAreaInsets` becomes `WindowMetrics::padding`. |
| Windows | `WS_POPUP` (no `WS_EX_TOOLWINDOW`, so it can take focus), `SetWindowPos(HWND_TOP, monitor rect)` from `MONITORINFO::rcMonitor`, at that monitor's DPI (`WM_DPICHANGED`). Restoring brings back the previous style and rectangle. |
| X11 | Map the window on the monitor, then `_NET_WM_STATE_FULLSCREEN`, with `_NET_WM_FULLSCREEN_MONITORS` naming that monitor (window managers otherwise pick one). |
| Wayland | `xdg_toplevel_set_fullscreen(toplevel, wl_output)`: the compositor places it; clients can't position windows on Wayland, but can choose the output. Without full screen, `display` is a hint the compositor may ignore. |

### When a display goes away

The platform moves the window to a remaining display (all four do).
campello_widgets keeps the window and its full-screen state, reports
`on_display_changed` (and `on_metrics_changed`), and leaves policy to the
app: campello_fui would hide that output, and put it back full screen when
`Displays` reports its display again. The library doesn't guess (reconnect
in place, hide, close?): the right answer differs between a kiosk and a film
set.

---

## 3. A hidden cursor

`SystemMouseCursor::none`: the cursor is hidden while over a region that asks
for it (a `MouseRegion`), as with any other cursor. On a full-screen output
the whole window asks for it. macOS: `[NSCursor hide]` / `unhide` while
inside (balanced; AppKit counts). Windows: `SetCursor(nullptr)` on
`WM_SETCURSOR`. X11: a blank cursor (`XCreatePixmapCursor` with an empty
bitmap). Wayland: `wl_pointer_set_cursor` with a null surface.

## 4. Keep the display awake

```cpp
struct WindowOptions
{
    /// While this window is visible, its display doesn't sleep and the
    /// screensaver doesn't start (the machine may still be put to sleep by
    /// hand).
    bool keep_display_awake = false;
};
```

Per window, because Wayland can only inhibit idling for a surface, and
because it matches the intent: "this output must stay on". macOS:
`IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep)`,
one assertion shared by all such windows. Windows: `PowerCreateRequest` +
`PowerSetRequest(PowerRequestDisplayRequired)`. Wayland:
`zwp_idle_inhibit_manager_v1` on the window's surface. X11:
`XScreenSaverSuspend` (Xss) and, where present, the
`org.freedesktop.ScreenSaver.Inhibit` D-Bus call (loaded at run time, as
XRandR is, so no hard dependency).

---

## What campello_fui does with it

- `Output::display` becomes the display's id (a string; format version 3,
  migrating the old display numbers to "the n-th display" on first open)
  and `Output::fullScreen` is added.
- Opening outputs puts each window full screen on its display, with the
  cursor hidden and the display kept awake; an output whose display isn't
  connected shows in the outputs list as waiting, and opens when it
  connects (`Displays::subscribe`).
- An outputs editor lists `Displays::all()` with names, and an "identify"
  button draws the output's name and a test pattern on each display.

## Tests

- **Universal (no window):** `Displays::setForTesting` drives subscribers;
  `WindowOptions` defaults; id formatting from fake EDID / CoreGraphics
  values (the per-platform id builders are plain functions).
- **macOS integration (real windows, one display is enough):** a
  full-screen window on the main display has its frame and size equal to
  the screen's, is borderless, sits above the menu bar level, can become
  key and receives keys; `setFullScreen(false)` restores the earlier frame;
  `Displays::all()` returns the main display with `primary` set and a
  non-empty id that is the same on two calls. With a second display
  connected (checked by hand): opening on it by id, unplugging it moves the
  window and fires `on_display_changed`.
- **Windows and Linux:** the same integration tests, run on those machines;
  CI builds them (Linux CI can run X11 ones under Xvfb with a window manager
  for `_NET_WM_STATE_FULLSCREEN`).

## Implemented: macOS (branch `feat/displays`)

- `Displays` (`inc/campello_widgets/ui/displays.hpp`, `src/ui/displays.cpp`):
  the list, `find`, subscriptions and the test override are shared; each
  platform provides `detail::platformDisplays()` and
  `detail::platformWatchDisplays()` (`src/ui/displays_platform.hpp`), empty
  stubs except on macOS. `detail::hardwareDisplayId()` builds the ids.
- macOS (`src/macos/displays.mm`): `NSScreen.screens` (the menu-bar display
  first) with CoreGraphics vendor, model, serial and unit numbers; changes
  from `NSApplicationDidChangeScreenParametersNotification`, coalesced over
  100 ms. `campelloKeepDisplayAwake()` holds one counted
  `PreventUserIdleDisplaySleep` assertion.
- Windows (`src/macos/platform_windowing.mm`): `display`, `full_screen`,
  `setFullScreen()`, `displayId()`, `on_display_changed` and
  `keep_display_awake` as above; a full-screen window re-covers its
  display when the window moves to another screen or displays change.
  `SystemMouseCursor::none` hides the cursor (balanced `[NSCursor hide]`).
- `createMacPlatformWindowing()`: windows without `runApp()`, used by the
  integration tests.
- Tests: `Displays.*` (universal: list, subscriptions, ids, the
  `WindowController` forwarding) and `MacDisplays.*` (integration, real
  windows: the display list; a full-screen window on the last display, as
  AppKit and the window server see it (on screen, above the menu-bar and
  Dock layers, exactly over the display); leaving full screen restores the
  frame, style and level; opening on a chosen display, inside its work
  area; an unknown id; the keep-awake assertion held and released).
  Verified on a machine with two identical displays (ViewSonic XG2405,
  portrait), which report no serial number: their ids are
  `mac:5a63-d39-u1` and `mac:5a63-d39-u2`, by unit.
- Not checked yet, needing hardware or a running app: unplugging a display
  under a full-screen window, a notched display's padding, and the hidden
  cursor (tracked in `TODO.md`).

## Out of scope (later)

- **iOS / iPadOS:** external displays already arrive as
  `WindowKind::external_display` windows; listing them through `Displays`
  later is straightforward.
- **Android:** `Presentation` on a secondary display (HDMI, wireless).
- **Web:** the Fullscreen API on a canvas, and the Window Management API
  (`getScreenDetails()`) to choose a screen; both need a user gesture and a
  permission, so they need their own design.
- **Changing display modes** (resolution, refresh rate): set outputs use the
  mode the display is in; changing it is the operator's job in the OS.
- **Frame pacing per display:** each window already paces to its own
  display's refresh on macOS; this proposal doesn't change pacing.

## Questions for review

1. **Full screen as a borderless covering window, not native full screen
   (macOS Spaces) or exclusive mode (DXGI).** Recommended, for the reasons
   above. Native full screen could be added later as a separate option for
   ordinary apps, if one wants the green-button behaviour.
2. **Display ids as described** (EDID or CoreGraphics serials, falling back
   to unit number or connector). Alternative: let apps match by name and
   position themselves; fragile, and every app would redo it.
3. **On disconnect, keep the window and report; the app decides.**
   Alternative: the library hides it and brings it back.
4. **Keep-awake per window** (`keep_display_awake`), not a global switch.
5. **Order:** macOS, Windows, Linux, each released when done (a minor
   version per platform batch), or one release once all desktops are done?
   Recommended: macOS first in its own release, so campello_fui can use it
   on set while the others follow.
