# Proposal: full-screen apps on iOS (edge to edge, background, system chrome)

Status: **implemented** (0.37.0), on the iOS `runApp()` window. Android and
the other windows: later (see the end).

Requested by campello_fui, whose iOS viewer shows a show full screen on an
iPhone or iPad on a set. On devices with a home indicator, `runApp()` lays
the tree out inside the safe area and clears the rest of the window white: a
white strip under the show. Every item is general: video players, games,
kiosks, slide shows, cameras and drawing apps want the same.

| # | Item | Size |
|---|------|------|
| 1 | The window's background colour (what it clears to) | S |
| 2 | Edge to edge: the tree gets the whole window, the safe area as `MediaQuery` padding | S |
| 3 | Hide the status bar, auto-hide the home indicator | S |
| 4 | Keep the display awake while the app is in front | S |

---

## Today

- `CampelloMTKView` and its `Renderer` clear to white; the view
  controller's view has no background colour.
- `CampelloViewController::updateSafeAreaInsets` passes the safe area to
  `Renderer::setViewInsets()`: the root is laid out in the window minus the
  insets and painted offset by them, and touches have them subtracted. The
  same insets are also `MediaQuery`'s padding.
- The status bar and the home indicator follow UIKit's defaults; an app can
  hide the status bar only from its Info.plist
  (`UIViewControllerBasedStatusBarAppearance` off, `UIStatusBarHidden`), and
  can't touch the home indicator, whose preference belongs to the view
  controller.
- An app can set `UIApplication.idleTimerDisabled` itself, but only after
  `UIApplicationMain` has started (a block queued on the main queue before
  `runApp()`).

## Design

One options struct for the `runApp()` window, in `ios/run_app.hpp`, and a
`runApp()` overload that takes it. The existing `runApp()` is the overload
with the defaults, so nothing changes for apps that don't ask.

```cpp
struct IosAppOptions {
    Color background = Color::white();
    bool  edge_to_edge = false;
    bool  status_bar_hidden = false;
    bool  home_indicator_auto_hidden = false;
    bool  keep_display_awake = false;
};
int runApp(int argc, char** argv, WidgetRef root, const IosAppOptions& options);
```

1. **Background**: the Metal view's clear colour, the `Renderer`'s and the
   draw backend's, and the controller's view `backgroundColor` (what shows
   for a moment while the window rotates).
2. **Edge to edge**: `setViewInsets(zero)`, so the root is laid out in the
   whole window from its top-left corner and touches need no offset. The
   safe area stays `MediaQuery`'s padding (from `windowMetrics`), so
   `SafeArea` keeps what must stay clear of the notch and the home
   indicator, as in Flutter, where edge to edge is the only mode.
3. **System chrome**: `prefersStatusBarHidden` and
   `prefersHomeIndicatorAutoHidden` on `CampelloViewController`, from the
   options. The status bar one works with view-controller-based status bar
   appearance (Info.plist's default).
4. **Keep awake**: `idleTimerDisabled` in
   `application:didFinishLaunchingWithOptions:`. Named like
   `WindowOptions::keep_display_awake` on the desktop.

The options are a property of `CampelloViewController` (`appearance`):
the main window's gets `runApp()`'s, the others (WindowController windows,
scenes the user opens, external displays) the defaults, as today.

## Choices

- **Per `runApp()` window, not a global setting.** A secondary window or an
  external display may want otherwise; `WindowOptions` could carry the same
  fields later.
- **Edge to edge is opt-in.** Turning it on by default would move every
  existing iOS app's content under the status bar.
- **No deferred system gestures yet.** A kiosk may want the first swipe up
  from the bottom edge to only show the home indicator
  (`preferredScreenEdgesDeferringSystemGestures`); add it when someone
  needs it.

## Later

- **Android**: the same struct's ideas for `runApp(ANativeActivity*, ...)`:
  the window's background, edge to edge (`WindowInsets` into `MediaQuery`
  padding only), hiding the system bars (immersive mode), keep screen on.
- **Secondary windows**: the same fields in `WindowOptions` on iOS.

## Verification

iOS is compile-only in CI. Checked in the iPad Simulator with campello_fui's
viewer (an iPad with a home indicator): with `edge_to_edge` and a black
background the show fills the window, no strip; without options, the window
is as before.
