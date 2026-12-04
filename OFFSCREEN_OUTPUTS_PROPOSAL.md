# Proposal: offscreen outputs, readback, scaled text and a widget tester

Status: **accepted** (2026-12-04), in progress. Decisions from review:

1. Scaled text rasterizes at the **exact** scale (no buckets).
2. Native handles in campello_gpu's public API: **yes**, as a documented escape hatch.
3. `OffscreenWindow` is a `PlatformWindow`: **agreed**.
4. Backends: **Metal, Vulkan and WebGPU** are implemented and verified on the macOS development machine; **Direct3D 12** is done later on a Windows machine (tracked in `TODO.md`).
5. `WidgetTester` lives **in campello_widgets behind a CMake option** (`BUILD_TESTING_SUPPORT`, name to settle), not a separate library.

Requested by campello_fui (a fantasy-UI authoring and playback app for film
and TV sets), but every item is general: render-to-texture, video outputs,
golden-image tests and headless tools all need the same pieces.

Items, in the proposed order of work:

| # | Library | Item | Size |
|---|---------|------|------|
| 1 | campello_widgets | Text follows the canvas scale | S |
| 2 | campello_gpu | Native handles of textures, device and queue | S |
| 3 | campello_widgets | `OffscreenWindow`: a window whose surface is a texture | M |
| 4 | campello_gpu + campello_widgets | Non-blocking frame readback | M |
| 5 | campello_widgets | `WidgetTester`: drive a widget tree headless | M |

1 and 2 are independent and small. 3 needs nothing new but benefits from 2.
4 builds on 3. 5 builds on 3 (for golden images) but its non-GPU half can
start any time.

Out of scope here, on the list for later proposals: full-screen borderless
windows on a chosen display, text measurement outside widgets, native file
dialogs, and user shaders (the largest; needs its own design).

---

## 1. Text follows the canvas scale

### Today

Text is rasterized at `TextStyle::font_size`, which every caller has already
multiplied by the device pixel ratio (`RenderText`, `RenderParagraph`,
`RenderTextField`, the perf overlay). `Renderer::drawCachedText` caches the
texture by `TextSpan`, and `drawTextTexture` places it with
`textQuadCorners()` (`src/gpu/text_quad.hpp`), which **normalizes the
transform's scale away** (it divides the axes by `sqrt(|det|)`), keeping only
rotation and position.

So `Canvas::scale(3)`, a `Transform` widget with a scale, or a
`FittedBox`-style zoom scales every shape and image but leaves text at its
unscaled size. Flutter scales text with the canvas. campello_fui works around
it by multiplying font sizes by the transform's scale before drawing.

### Proposal

In `Renderer::drawCachedText` (shared by all backends):

1. Compute the extra scale beyond the device pixel ratio:
   `s = sqrt(|det(transform 2x2)|) / dpr`.
2. If `|s - 1| < 1e-3`: today's path, unchanged (no cost for ordinary UI).
3. Otherwise rasterize at `font_size * s`, the exact scale (decision 1). The
   cache key becomes `(TextSpan, s)`. An animated zoom rasterizes a texture per
   frame; the cache's existing last-used eviction bounds memory.
4. `textQuadCorners()` keeps the quad at the rasterized size (only an
   oversize cap, below, leaves a residual factor to scale the quad by).
5. Cap the raster size (proposed 4096 px on the long side); above it, scale
   the quad up instead (soft, but bounded memory).

Layout and hit testing do not change: they are in logical pixels before any
canvas transform. Perspective transforms use the scale at the text origin.

**Backends:** Metal, Vulkan and Direct3D 12 all draw text through
`textQuadCorners()`, so all three are fixed by one change. Web: to verify which
path it uses.

**Logical font sizes (decided during implementation).** `Canvas::drawText`
used to expect the font size already multiplied by the device pixel ratio,
unlike every other canvas coordinate, so `CustomPainter` text was half size on
2× displays. It now takes logical sizes: the renderer multiplies by the whole
transform's scale (dpr included), and `RenderText`, `RenderParagraph` and
`RenderTextField` stop pre-multiplying. Breaking, noted in the CHANGELOG.

**Compatibility:** this is a visible behaviour change for any app that scaled
text itself (campello_fui will drop its workaround in the same release).
Proposed as a bug fix, noted in the CHANGELOG, no opt-out flag.

**Tests:** universal test for `textQuadCorners()` with a residual; a platform
capture test drawing the same `Text` under `Transform.scale(1)` and `(2)` and
checking the glyph bounds double.

---

## 2. Native handles (campello_gpu)

### Today

`Texture::native` is private (an opaque backend handle struct). There is no
way to give a texture to another API in the same process.

### Implemented (campello_gpu branch `feat/native-handles`)

Named in campello_gpu's `get…` style:

```cpp
// campello_gpu
enum class Backend { metal, vulkan, directx12, webgpu };
Backend Device::getBackend();

/// Borrowed, not retained: valid while the object lives.
///   Metal: MTL::Device*        Vulkan: VkDevice  D3D12: ID3D12Device*        WebGPU: WGPUDevice
void* Device::getNativeHandle();
///   Metal: MTL::CommandQueue*  Vulkan: VkQueue   D3D12: ID3D12CommandQueue*  WebGPU: WGPUQueue
void* Device::getNativeQueueHandle();
///   Metal: MTL::Texture*       Vulkan: VkImage   D3D12: ID3D12Resource*      WebGPU: WGPUTexture
/// uint64_t, not void*: a VkImage is a 64-bit integer on 32-bit platforms.
uint64_t Texture::getNativeHandle();
```

Verified on Metal, WebGPU (headless Chrome) and Vulkan (Android device).
Direct3D 12 is written but not compiled; shareable textures for Spout
(below) wait for the Windows machine. Both are in campello_gpu's `TODO.md`.

Uses:

- **Syphon** (macOS): `SyphonMetalServer` takes the `MTLDevice` and publishes
  an `MTLTexture` on an `MTLCommandBuffer` from our queue. Handles are enough.
- **Spout** (Windows) shares DirectX 11 textures through NT shared handles.
  From DirectX 12 that needs a texture created on a shared heap and an exported
  handle: `TextureUsage::shared` at creation plus
  `void* Texture::exportSharedHandle()` (D3D12 `CreateSharedHandle`). To check:
  whether the current Spout SDK can open a D3D12-created shared texture
  directly, or needs D3D11On12.
- Interop in general (video encoders, other renderers in the same process).

Raw handles leak backend details on purpose; they are an escape hatch,
documented as such, and never used inside campello_widgets.

---

## 3. `OffscreenWindow`: a window whose surface is a texture

### Today

The pieces exist:

- `Renderer` renders a RenderBox tree into any `TextureView`
  (`buildFrame()` + `rasterFrame()`), and `requestFrameCapture()` already draws
  a frame a second time into its own texture.
- `PlatformWindow` is an interface, and `WindowController::adopt()` wraps any
  implementation ("tests, custom embedders"). The `Window` widget hosts a
  subtree of the app's single element tree in another `View`.
- `src/testing/offscreen_draw_backend*` renders offscreen for the fidelity
  tests, but it is internal.

What is missing is a public window that draws into a texture instead of a
native surface.

### Proposal

```cpp
// inc/campello_widgets/ui/offscreen_window.hpp
struct OffscreenWindowOptions {
    Size  size{1920.0f, 1080.0f};      ///< Logical pixels.
    float device_pixel_ratio = 1.0f;   ///< Texture size = size × dpr.
    campello_gpu::PixelFormat format = campello_gpu::PixelFormat::bgra8unorm;
    Color clear_color = Color::transparent();  ///< Alpha kept (keying, compositing).

    enum class Frames {
        on_demand,   ///< Like a window: when something asked for a frame.
        every_tick,  ///< Every TickerScheduler tick (video outputs).
        manual,      ///< Only on renderFrame() (renders, tests).
    } frames = Frames::on_demand;

    int ring_size = 3;  ///< Target textures cycled, so a consumer can hold one.
};

struct OffscreenFrame {
    std::shared_ptr<campello_gpu::Texture> texture;  ///< Valid until the ring wraps.
    uint64_t index;                                   ///< Frames produced so far.
    uint32_t width, height;                           ///< Physical pixels.
};

class OffscreenWindow final : public PlatformWindow {
public:
    /// Uses the app's device (the one windows share), so frames can be sampled
    /// by other windows of the app and handed to interop (item 2).
    static std::shared_ptr<WindowController> create(const OffscreenWindowOptions& options,
                                                    std::shared_ptr<campello_gpu::Device> device = {});

    /// Called on the UI thread after each frame is submitted.
    std::function<void(const OffscreenFrame&)> on_frame;

    /// manual mode: build and raster one frame now, synchronously.
    bool renderFrame();
    void setSize(Size logical_size) override;
    // setTitle / show: no-ops. requestClose: fires on_close_requested.
};
```

It is hosted exactly like a native window, so app code does not change:

```cpp
auto out = OffscreenWindow::create({.size = {1920, 1080}, .frames = Frames::every_tick});
static_cast<OffscreenWindow&>(out->platformWindow()).on_frame = [](const OffscreenFrame& f) {
    syphon.publish(f.texture);  // or NDI, or a preview widget
};
// in build():  std::make_shared<Window>(out, outputContent())
```

Details to settle in review:

- **Accessing the window from the controller:** `WindowController` may need a
  `platformWindow()` accessor, or `create()` returns both.
- **Threading:** first version renders on the UI thread (`buildFrame` then
  `rasterFrame`), without the raster thread windows use. Simple and
  deterministic; revisit if it costs frame time.
- **No device yet** (a CLI that renders without opening any window): create a
  default device (`Device::createDefaultDevice(nullptr)`) and install the
  `TickerScheduler` / `FrameScheduler` the renderer expects. To check what
  `runApp()` sets up that a headless process must set up itself.
- **Showing a texture in another window:** a `TextureImage` widget that draws
  an `OffscreenFrame` (preview monitors, multiviewers) would follow naturally.

Tests: platform test that renders a `ColoredBox` and a `Text` into an
`OffscreenWindow`, reads back (item 4) and checks pixels; universal test of
the frame policies with a fake device if possible.

### Implemented (campello_widgets branch `feat/offscreen-window`)

`inc/campello_widgets/ui/offscreen_window.hpp`, `src/ui/offscreen_window.cpp`,
as proposed above, with these answers to the open details:

- **Window from the controller:** `OffscreenWindow::of(controller)` (the
  controller already had `platformWindow()`).
- **Which device:** new `PlatformWindowing::device()`, implemented by every
  platform (macOS, iOS, Android, web, X11, Wayland, Windows). The app's device
  is known before the first frame, e.g. in `initState()`, when the main
  window's renderer does not exist yet. Fallbacks: the primary View's
  renderer's device, then a new default device.
- **When frames are drawn:** not in a posted task. A frame request queues a
  `PostFrameCallbacks` callback and asks the primary View for a frame, so the
  offscreen frame is drawn at the end of the app's next frame, inside the
  platform's frame callback. On the web this is required: the first frame of
  a backend waits for its pipelines (`emscripten_sleep`), and a `setTimeout`
  task that yields while the browser's animation frame also yields aborts
  under ASYNCIFY. Replaced renderers are released on a posted task for the
  same reason. Without an app (headless), frames wait for `renderFrame()`.
- **Draw backend:** `createDrawBackend()` now builds Vulkan (Linux, Android,
  web) and Direct3D (Windows) too, not only Metal.
- **Preview:** the existing `RawImage` widget already shows a frame's texture
  in another window; no new widget was needed.
- **Headless setup** (no `runApp()`): `manual` frames work with only a device,
  as the tests show. A CLI render command will confirm whether anything else
  is needed (the `TickerScheduler` for animations).

Verified: `tests/platform/test_offscreen_window.cpp` (7 tests: pixels, 2×
size, ring, resize, the `Window` widget path, on-demand frames) on Metal and
on Vulkan (Android, Adreno 618). A scratch app (an `every_tick` window whose
texture the main window previews with `RawImage`) ran at a steady ~60 fps,
without errors, in Chrome (WebGPU) and natively on macOS. The Linux, Windows
and iOS changes are one-line `device()` getters; iOS was syntax-checked
against the simulator SDK, Linux and Windows are not compiled here.

---

## 4. Non-blocking frame readback

### Today

`Texture::download()` is synchronous. On Metal, `Texture::downloadAsync()`
calls `download()` and then the callback, so it blocks too.
`requestFrameCapture()` rasters the whole frame a second time and blocks on the
download: fine for a debug PNG, far too slow for video at 60 fps.

### Proposal

**campello_gpu:** make `Texture::downloadAsync()` really asynchronous on every
backend: encode `copyTextureToBuffer` into a staging buffer, commit, and call
back from the command buffer's completion (marshalled to the main thread, as
`Buffer::downloadAsync` documents). Plus a variant that records the copy on a
caller's `CommandEncoder`, so the copy goes in the same submission as the
frame:

```cpp
void CommandEncoder::copyTextureToBufferAsync(std::shared_ptr<Texture> src,
                                              std::shared_ptr<Buffer> staging,
                                              std::function<void(bool)> on_complete);
```

**campello_widgets:** `OffscreenWindow` gains a pixel stream:

```cpp
struct OffscreenPixels {
    const uint8_t* data; uint32_t width, height, bytes_per_row;
    campello_gpu::PixelFormat format; uint64_t index;
};
std::function<void(const OffscreenPixels&)> on_pixels;  ///< Set to enable readback.
```

A ring of staging buffers (`ring_size`) is recorded into each frame's own
command buffer, so there is no second raster and no stall. If the consumer
falls behind, the oldest pending frame is dropped and counted
(`droppedFrames()`); a video output prefers a dropped frame to a late one.

`requestFrameCapture()` can then be reimplemented on top of this, removing its
second raster pass.

Uses: NDI (CPU frames), PNG/EXR sequence rendering, pixel streaming to a
network receiver, golden-image tests. Direct3D 12 readback is already an open
item; this proposal would close it.

### Implemented (campello_gpu `feat/async-readback`, campello_widgets `feat/frame-readback`)

Different from the proposal in three places:

- **No new asynchronous API in campello_gpu.** Everything needed already
  existed: `copyTextureToBuffer()` into a `mapRead` buffer, `submit()` with a
  `Fence`, `Fence::isSignaled()` (a poll), then `Buffer::downloadAsync()`,
  which on Metal and Vulkan is a plain copy out of mapped memory and on
  WebGPU resolves on the event loop. A callback fired by GPU completion
  can't reach the app's UI thread from campello_gpu on Vulkan or Direct3D
  (there is no run loop to post to), while the widget frame loop already
  polls fences every frame. So `Texture::downloadAsync()` stays as it is; its
  documentation now says it blocks except on WebGPU and points to the fenced
  pattern (test `Readback.FencedCopyThenDownloadAsync`).
- **A Vulkan bug was found and fixed:** `copyTextureToBuffer()` ignored
  `bytesPerRow` and packed rows tightly, so rows padded to WebGPU's 256-byte
  alignment came out skewed on Vulkan only (test
  `Readback.CopyTextureToBufferHonoursBytesPerRow`, which fails without the
  fix on Android). **campello_widgets needs a campello_gpu release with this
  fix**; until then, readback on Vulkan is right only when a row is already a
  multiple of 256 bytes.
- **Which frame is dropped:** the newest frame's pixels, not the oldest
  pending ones. A staging buffer still in use by the GPU can't be reused
  without waiting, which is what this item avoids.

campello_widgets:

- `FramePackage::after_draw` (GPU work recorded after drawing, in the same
  command buffer) and `FramePackage::fence` (signaled when it completes).
  The renderer knows nothing about readback.
- `OffscreenWindow::on_pixels`, `OffscreenPixels`, `droppedFrames()`,
  `pollPixels(bool wait)`. Polled at the start of each frame and at the end
  of the app's frames while readbacks are in flight; `pollPixels(true)`
  waits, for headless renders.
- Not done: reimplementing `requestFrameCapture()` on top of this (it still
  draws the frame a second time); kept for later.

Verified: `OffscreenWindow.PixelsArriveInFrameOrder`,
`EveryFrameIsDeliveredOrCountedAsDropped`, `PixelsFollowAResize` on Metal
and on Vulkan (Android, Adreno 618, built against the local campello_gpu with
the fix);
the scratch app streaming 640×360 frames with `every_tick`: macOS (144 Hz
display) no drops, pixels one frame after drawing; Chrome (WebGPU) no drops,
1.5 frames on average.

---

## 5. `WidgetTester`: drive a widget tree headless

### Today

Input can already be injected: `View::pointerDispatcher().handlePointerEvent()`
and `FocusManager::handleKeyEvent()` are what platform layers call, the
Wayland self-tests inject events into each window's View, and
`tests/universal/test_modal_popup.cpp` has a fake `PlatformWindowing`.
`TickerScheduler::tick(now_ms)` takes the time explicitly. What is missing is a
public, convenient harness, so each app does not reinvent it.

### Proposal

A small library, `campello_widgets_testing` (`inc/campello_widgets/testing/`),
linked by test targets only:

```cpp
class WidgetTester {
public:
    explicit WidgetTester(Size size = {800, 600}, float dpr = 1.0f);

    void pumpWidget(WidgetRef root);                  ///< Mount, build, lay out.
    void pump(std::chrono::milliseconds dt = {});     ///< Advance a fake clock, tick, rebuild.
    void pumpAndSettle(std::chrono::milliseconds timeout = std::chrono::seconds(10));

    void tap(Offset at);
    void drag(Offset from, Offset delta, int steps = 5);
    void sendKey(const KeyEvent& event);
    void typeText(std::string_view utf8);

    /// The first render box whose widget has this key, or null.
    RenderBox* findByKey(const Key& key);
    Rect       globalRect(RenderBox* box);

    /// GPU only (via OffscreenWindow + readback): pixels of the current frame.
    std::optional<Image> renderToImage();
};
```

Two modes:

- **Without GPU** (universal tests): build, layout, hit testing, gestures,
  focus, state. Runs anywhere, like today's universal tests.
- **With GPU** (platform tests): `renderToImage()` for golden images, using
  item 3 and 4.

Uses: campello_fui editor tests (select, drag, keyframe toggles, undo), and
campello_widgets' own tests, which today build these pieces ad hoc.

### Implemented (campello_widgets branch `feat/widget-tester`)

`inc/campello_widgets/testing/widget_tester.hpp`, `src/testing/widget_tester.cpp`.
Differences from the sketch above:

- **Part of `campello_widgets`, not a separate library** (as decided): the
  CMake option `CAMPELLO_WIDGETS_TESTER` (off by default, on with
  `BUILD_TESTS`) compiles it in and defines `CAMPELLO_WIDGETS_HAS_TESTER`.
- **Finders return `Element*`**: `findByKey`, `findText`, `findWidget<W>()`,
  `findWhere`/`findAllWhere`. Positions come from `rectOf(element)` /
  `centerOf(element)` instead of `globalRect(RenderBox*)`: there is no general
  `localToGlobal`, so the tester records where each render object was painted
  (through transforms, clips and scroll offsets) with a new paint hook.
- Input: `tap`, `longPress`, `drag` (by position or element), `hover`,
  `scroll`, `sendPointerEvent`, `sendKey(KeyCode, modifiers)` /
  `sendKeyEvent`, `enterText` (was `typeText`; returns false when no field has
  focus). Touch by default (`pointer_kind`). Input does not pump, as in Flutter.
- `pumpAndSettle(step, timeout)` returns whether it settled. It waits for
  tickers, rebuilds, layout and posted tasks, not frame requests (a focused
  field's blinking cursor requests frames forever).
- `renderToImage(background)` uses its own `Renderer` and the item 4
  `after_draw` copy plus fence, waited synchronously, not an
  `OffscreenWindow`: a test wants this frame now, not a stream. Returns a
  `TestImage` (RGBA8, tightly packed).

Small library additions it needed:

- `setMonotonicClockForTesting()`; `currentMonotonicMs()` is now defined in
  the library. Frame ticks, text-edit undo coalescing, cursor blink and the
  scroll views' wheel gating read it instead of `steady_clock`, so the fake
  clock drives them.
- `detail::setPaintObserver()` (called at the top of `RenderObject::paint`).
- `TickerScheduler::hasListeners()`, `Element::hasDirtyElements()`.

Verified: macOS (963 universal tests including 5 for the tester, 30
integration tests including 3 GPU ones), Android/Vulkan (963 and 14), web
(the tester's universal tests under Node).

Not done: migrating the existing ad hoc harnesses (`test_modal_popup.cpp`
and others) to the tester; golden-file helpers; `renderToImage()` on the web
(the fence wait sleeps, which needs ASYNCIFY and a frame callback). One
tester at a time, on one thread.

---

## Release plan

1. campello_gpu minor release: item 2, the async half of item 4.
2. campello_widgets minor release: items 1, 3, 4 (widgets half) and 5, with
   the campello_gpu pin updated.
3. Each item lands Metal-first with tests. Vulkan and web where cheap in the
   same release; anything left (expected: Direct3D 12 for 3 and 4) is listed
   in `TODO.md` as follow-up.
4. campello_fui updates its pins, drops its text-scale workaround, and builds
   Syphon output and the render command on top.

## Questions for review

1. Text: are 2^(1/8) scale buckets acceptable, or should static text rasterize
   at the exact scale and only animated text use buckets?
2. Native handles: acceptable as a documented escape hatch in campello_gpu's
   public API?
3. `OffscreenWindow` as a `PlatformWindow` (reuses `Window`, `View`, multi-window
   machinery), rather than a separate `OffscreenRenderer` API: agreed?
4. Required backends per release: Metal only, or Metal + Vulkan?
5. `WidgetTester` as a separate library target, or inside campello_widgets
   behind a CMake option?
