#pragma once

#include <cstdint>
#include <functional>

namespace systems::leal::campello_widgets
{

    /**
     * @brief How exact a reported presentation time is.
     *
     *  displayed — the time the frame actually reached the display (iOS:
     *              `-[CAMetalDrawable presentedTime]`).
     *  submitted — the time the frame was handed to the system compositor
     *              (the raster thread queued its present). The frame reaches
     *              the glass later, by an amount only a camera can measure.
     */
    enum class FramePresentKind : uint8_t
    {
        displayed,
        submitted,
    };

    /**
     * @brief Display options for low-latency drawing.
     */
    struct DisplayOptions
    {
        /// Front-buffer rendering: draw into the image the display is
        /// scanning out, instead of queueing finished frames. Saves the 1–2
        /// refreshes a queued frame waits before it is shown, the main
        /// remaining delay when inking with a stylus. Frames are completed
        /// off-screen and copied in one step, so a half-drawn frame is never
        /// shown, but a refresh can show the new frame above a line and the
        /// previous one below (tearing). That is invisible when a frame adds
        /// a little ink, and visible with large changes such as scrolling or
        /// animations, so turn it on only for drawing screens.
        ///
        /// Android (Vulkan `VK_KHR_shared_presentable_image`) only; elsewhere,
        /// or where the device lacks it, nothing changes. Re-read every
        /// frame, so it can be toggled at runtime. `isFrontBufferActive()`
        /// says whether it really took effect.
        static inline bool front_buffer_rendering = false;

        /// Whether the main window currently renders front-buffered (set by
        /// the platform layer once a frame has been rendered that way).
        static inline bool front_buffer_active = false;

        /// Wide colour: windows made on a Display P3 screen
        /// (`screenShowsDisplayP3()`) draw into a 16-bit float surface in
        /// extended-range sRGB (`rgba16float`, `kCGColorSpaceExtendedSRGB`).
        /// sRGB colours land where they did, so nothing else changes; values
        /// below 0 or above 1 (a P3 colour converted to sRGB) reach the
        /// screen instead of being clipped. Twice the surface's memory and
        /// bandwidth.
        ///
        /// macOS and iOS only; elsewhere, or on an sRGB screen, nothing
        /// changes. Read when a window's surface is made: set it before
        /// runApp(). `wide_color_active` says whether the main window got it.
        static inline bool wide_color = false;

        /// Whether the main window draws wide (set by the platform layer).
        static inline bool wide_color_active = false;
    };

    /**
     * @brief Per-frame identifiers and presentation times, for measuring
     * input-to-display latency.
     *
     * The renderer gives every painted frame an id. While a frame is being
     * painted, `buildingFrameId()` returns it, so a render object can note
     * which input it drew into which frame. When the platform learns that
     * the frame was presented, the listener receives its id and time.
     *
     * Times are `std::chrono::steady_clock` nanoseconds, the same clock as
     * `PointerEvent::timestamp_ns`.
     */
    namespace FrameTimings
    {
        using Listener = std::function<void(uint64_t frame_id, uint64_t present_ns, FramePresentKind kind)>;

        /// Sets the listener; nullptr removes it. Called on any thread (the
        /// raster thread, or Metal's presentation callback thread), so it
        /// must be thread-safe. Set it on the UI thread.
        void setListener(Listener listener);

        /// Id of the frame being painted, or 0 outside paint. UI thread.
        uint64_t buildingFrameId() noexcept;

        /// Id of the most recently painted frame (0 before the first).
        uint64_t lastFrameId() noexcept;

        /// The current steady_clock time in nanoseconds.
        uint64_t nowNs() noexcept;

        // ---- Used by the renderer and the platform bridges -------------

        /// Starts painting a new frame and returns its id. UI thread.
        uint64_t beginFrame() noexcept;

        /// Ends the paint that `beginFrame()` started. UI thread.
        void endFrame() noexcept;

        /// Reports that frame `frame_id` was presented at `present_ns`.
        /// Ignored for frame id 0. Any thread.
        void reportPresented(uint64_t frame_id, uint64_t present_ns, FramePresentKind kind);
    }

} // namespace systems::leal::campello_widgets
