#pragma once

#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/ui/offset.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace systems::leal::campello_gpu
{
    class CommandEncoder;
    class Device;
    class Texture;
}

namespace systems::leal::campello_widgets
{

    /**
     * @brief A hardware ink layer: an overlay above the main window for "wet"
     * stylus ink, the newest stroke segments, shown as soon as the pen moves
     * instead of with the app's next frame.
     *
     * A normal frame reaches the glass after the system compositor's pass, on
     * Android about two refreshes after the pen sample. This layer is drawn on
     * the CPU straight from the input handler, into a buffer the display can
     * scan out directly: Android 13+, a child `ASurfaceControl` of the window
     * with an `AHardwareBuffer` in front-buffer mode
     * (`AHARDWAREBUFFER_USAGE_FRONT_BUFFER`), the mechanism behind Android's
     * low-latency ink libraries. Whether the display really scans it out
     * directly (an overlay plane) or the compositor still composes it is up to
     * the device.
     *
     * The app keeps drawing every stroke normally. The overlay only shows the
     * same ink earlier: once the frame containing the stroke is on screen,
     * `clear()` it. Ink on the overlay covers everything below it, UI
     * included, until cleared.
     *
     * Main thread only. Everywhere else (and on Android before 13, or before
     * the window exists) `isAvailable()` is false and the calls do nothing.
     */
    /**
     * @brief One dab on the ink layer, in the layer buffer's pixels: what
     * `InkOverlay::stampCircle()` / `stamp()` queue, as handed to a GPU
     * renderer. The buffer may be rotated against the window (it is kept in
     * the panel's orientation), so `rotation` already includes that turn.
     */
    struct InkStamp
    {
        float x = 0, y = 0;    ///< centre, buffer pixels
        float radius = 0;      ///< buffer pixels
        float rotation = 0;    ///< radians, clockwise in buffer space
        float color[4] = {};   ///< premultiplied RGBA, 0–1
    };

    namespace InkOverlay
    {
        /**
         * @brief Draws the queued stamps into the layer on the GPU: records
         * a render pass into `target` (the layer's buffer, `rgba8unorm`) on
         * `encoder`. When `clear` is true the target must be cleared to
         * transparent first (loadOp clear); otherwise its contents kept
         * (loadOp load). `buffer_to_logical` maps a target pixel (u, v) to
         * logical window coordinates (those of `stamp()`), row-major 2×3:
         * x = m[0]·u + m[1]·v + m[2], y = m[3]·u + m[4]·v + m[5]. Called on
         * the ink thread.
         */
        using GpuRenderer = std::function<void(campello_gpu::CommandEncoder& encoder,
                                               const std::shared_ptr<campello_gpu::Texture>& target,
                                               const std::vector<InkStamp>& stamps, bool clear,
                                               const float buffer_to_logical[6])>;

        /**
         * @brief GPU mode: stamps are drawn by `renderer` on `device` into a
         * GPU-renderable layer buffer, instead of on the CPU. Takes effect
         * when the layer is (re)created (set it before the first stamp).
         * Falls back to the CPU when the device can't render into the
         * layer's buffer. nullptr renderer: back to the CPU.
         */
        void setGpuRenderer(std::shared_ptr<campello_gpu::Device> device, GpuRenderer renderer);

        /** @brief Whether the layer is drawn on the GPU (see setGpuRenderer()). */
        bool isGpu();

        /**
         * @brief Queues a dab with a rotation (radians, clockwise in window
         * space); same coordinates as `stampCircle()`. The CPU path draws it
         * as a circle; a GPU renderer may use the rotation (brush textures).
         */
        void stamp(Offset center, float radius, float rotation, const Color& color);

        /** @brief Whether the overlay can be drawn into now. */
        bool isAvailable();

        /** @brief Whether the overlay's buffer is front-buffered (the display may scan it out directly). */
        bool isFrontBuffered();

        /**
         * @brief Draws a filled, antialiased circle, in the same logical
         * coordinates as `PointerEvent::position`. Shown on the next
         * `present()` (or earlier, where the display scans the buffer out
         * directly).
         */
        void stampCircle(Offset center, float radius, const Color& color);

        /**
         * @brief Shows everything stamped so far. Returns a number identifying
         * this update (increasing; 0 when nothing was presented), as passed
         * to the displayed listener.
         */
        uint64_t present();

        /** @brief Removes all ink from the overlay, and hides it until the next stamp. */
        void clear();

        /**
         * @brief Called, from any thread, when an update from `present()` is on
         * screen: its number and when it reached the display
         * (CLOCK_MONOTONIC, ns; the compositor's latch time where the
         * display time isn't known). nullptr to stop.
         */
        void setDisplayedListener(std::function<void(uint64_t update, uint64_t display_ns)> listener);
    }

    namespace detail
    {
        /**
         * @brief Platform layer: the window the overlay belongs to (Android:
         * `ANativeWindow*`, or nullptr when it goes away) and its activity
         * (Android: `ANativeActivity*`), its device pixel ratio, and the
         * origin of `PointerEvent::position` in physical pixels (the
         * safe-area inset).
         */
        void setInkOverlayTarget(void* native_window, void* activity, float dpr,
                                 float origin_x, float origin_y);
    }

} // namespace systems::leal::campello_widgets
