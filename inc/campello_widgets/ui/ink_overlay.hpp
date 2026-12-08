#pragma once

#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/ui/offset.hpp>

#include <cstdint>
#include <functional>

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
    namespace InkOverlay
    {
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
