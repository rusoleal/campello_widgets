#pragma once

#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/ui/platform_windowing.hpp>
#include <campello_gpu/constants/pixel_format.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace systems::leal::campello_gpu
{
    class Buffer;
    class Device;
    class Fence;
    class Texture;
    class TextureView;
}

namespace systems::leal::campello_widgets
{
    class Renderer;
    class View;
    class WindowController;

    /// Creation parameters for OffscreenWindow::create().
    struct OffscreenWindowOptions
    {
        Size  size{1920.0f, 1080.0f};       ///< Logical pixels.
        float device_pixel_ratio = 1.0f;    ///< Texture size = size × device_pixel_ratio.
        campello_gpu::PixelFormat format = campello_gpu::PixelFormat::bgra8unorm;
        /// Cleared to this before each frame. Transparent by default, so the
        /// content keeps its alpha for keying and compositing.
        Color clear_color = Color::transparent();

        enum class Frames
        {
            /// Like a native window: a frame after something asked for one
            /// (a rebuild, a repaint, View::requestFrame()). It is drawn at
            /// the end of the app's next frame (a post-frame callback), so
            /// it needs a running app; in a headless process the frame waits
            /// for renderFrame().
            on_demand,
            /// A frame on every TickerScheduler tick, even when nothing
            /// changed: video outputs that need a steady stream.
            every_tick,
            /// Only when the app calls renderFrame(): renders, tests.
            manual,
        };
        Frames frames = Frames::on_demand;

        /// Target textures cycled through, so a consumer can hold on to a
        /// frame while the next ones are drawn.
        int ring_size = 3;
    };

    /// One frame drawn by an OffscreenWindow.
    struct OffscreenFrame
    {
        /// The frame. Its GPU work has been submitted, not necessarily
        /// finished: read it with work on the same queue (submitted after
        /// this call), or wait. Drawn into again `ring_size` frames later.
        std::shared_ptr<campello_gpu::Texture> texture;
        uint64_t index  = 0;  ///< Frames drawn before this one.
        uint32_t width  = 0;  ///< Physical pixels.
        uint32_t height = 0;
    };

    /// One frame's pixels, read back to the CPU (OffscreenWindow::on_pixels).
    struct OffscreenPixels
    {
        /// Row `y` starts at `data + y * bytes_per_row`. Valid only during
        /// the callback: copy what you keep.
        const uint8_t* data = nullptr;
        uint32_t width         = 0;  ///< Physical pixels.
        uint32_t height        = 0;
        uint32_t bytes_per_row = 0;  ///< At least width × bytes per pixel (rows are padded).
        campello_gpu::PixelFormat format = campello_gpu::PixelFormat::bgra8unorm;
        uint64_t index = 0;          ///< The frame's OffscreenFrame::index.
    };

    /**
     * @brief A window whose surface is a GPU texture instead of a native
     *        window: video outputs, renders, previews, tests.
     *
     * It is a PlatformWindow, so it is hosted exactly like a native one: the
     * widget subtree under a `Window` widget for its controller is laid out
     * at the window's size, gets its own View, MediaQuery and Overlay, and
     * shares the app's single element tree and GPU device.
     *
     * @code
     *   auto output = OffscreenWindow::create({.size = {1920, 1080}});
     *   OffscreenWindow::of(*output)->on_frame = [](const OffscreenFrame& f) {
     *       publish(f.texture);
     *   };
     *   // in build():
     *   std::make_shared<Window>(output, content);
     * @endcode
     *
     * No input reaches it from the platform; tests can inject events into
     * its View. setTitle() and show() do nothing; requestClose() fires
     * on_close_requested on the next UI-thread turn, like a close button.
     */
    class OffscreenWindow final : public PlatformWindow
    {
    public:
        /**
         * @brief Creates an offscreen window and wraps it in a controller.
         *
         * @param device The GPU device to draw with. Default: the device the
         *        app's main window draws with (so frames can be sampled by
         *        its windows), else a new default device.
         * @return nullptr if there is no device, or no draw backend for this
         *         platform.
         */
        static std::shared_ptr<WindowController> create(
            const OffscreenWindowOptions&          options = {},
            std::shared_ptr<campello_gpu::Device>  device  = nullptr);

        /// The OffscreenWindow behind `controller`, or nullptr if it is
        /// another kind of window (or destroyed).
        static OffscreenWindow* of(const WindowController& controller) noexcept;

        ~OffscreenWindow() override;

        /// Called on the UI thread after each frame is submitted: outside a
        /// build, so it may call setState().
        std::function<void(const OffscreenFrame&)> on_frame;

        /**
         * @brief Set to read every frame back to the CPU (NDI, video files,
         *        image sequences, streaming, golden tests).
         *
         * Called on the UI thread, in frame order, once the GPU has finished
         * the frame, usually a frame or two after on_frame. Reading back
         * never waits: the copy is recorded in the frame's own command
         * buffer and picked up once the GPU is done. If `ring_size`
         * frames are still waiting for the GPU or for this callback, the
         * next frame's pixels are skipped and counted in droppedFrames():
         * a video output prefers a missing frame to a late one.
         */
        std::function<void(const OffscreenPixels&)> on_pixels;

        /// Frames whose pixels were not read back (see on_pixels).
        uint64_t droppedFrames() const noexcept { return dropped_frames_; }

        /**
         * @brief Delivers the pixels of the frames the GPU has finished.
         *
         * Runs by itself in an app (each frame, and at the end of the app's
         * frames while readbacks are pending). A headless process calls it,
         * or passes `wait` to block until every frame drawn so far has been
         * delivered (e.g. after the last frame of a render).
         *
         * It runs the device's `processEvents()`, which also delivers the
         * app's own asynchronous results on that device.
         */
        void pollPixels(bool wait = false);

        /**
         * @brief Builds and draws a frame now, on the calling (UI) thread.
         *
         * The way to draw in Frames::manual mode, and usable in any mode.
         * Never call it from inside a build, layout or paint.
         *
         * @param force Draw even if nothing changed since the last frame.
         * @return true if a frame was drawn (on_frame was called).
         */
        bool renderFrame(bool force = true);

        /// The last frame drawn, if any.
        const OffscreenFrame* lastFrame() const noexcept { return has_frame_ ? &last_frame_ : nullptr; }
        uint64_t frameCount() const noexcept { return frame_count_; }
        const OffscreenWindowOptions& options() const noexcept { return options_; }
        const std::shared_ptr<campello_gpu::Device>& device() const noexcept { return device_; }

        // PlatformWindow
        View& view() override { return *view_; }
        void  setRootRenderBox(std::shared_ptr<RenderBox> root) override;
        void  setTitle(const std::string&) override {}
        void  setSize(Size logical_size) override;
        WindowMetrics metrics() const override;
        void  show() override {}
        void  requestClose() override;

    private:
        OffscreenWindow(const OffscreenWindowOptions& options, std::shared_ptr<campello_gpu::Device> device);

        void scheduleFrame();
        void retireRenderer();
        void queueFrame();
        void ensureTargets(uint32_t width, uint32_t height);
        struct Readback;
        std::shared_ptr<Readback> freeReadback(uint32_t width, uint32_t height);
        void startReadback(const std::shared_ptr<Readback>& r);
        void schedulePoll();
        uint32_t physicalWidth() const noexcept;
        uint32_t physicalHeight() const noexcept;

        struct Target
        {
            std::shared_ptr<campello_gpu::Texture>     texture;
            std::shared_ptr<campello_gpu::TextureView> view;
        };

        OffscreenWindowOptions                 options_;
        std::shared_ptr<campello_gpu::Device>  device_;
        std::unique_ptr<View>                  view_;
        std::shared_ptr<RenderBox>             root_;
        std::shared_ptr<Renderer>              renderer_;
        std::vector<Target>                    targets_;
        uint32_t                               target_width_  = 0;
        uint32_t                               target_height_ = 0;
        uint64_t                               frame_count_   = 0;
        OffscreenFrame                         last_frame_;
        bool                                   has_frame_     = false;
        bool                                   frame_pending_ = false;
        bool                                   rendering_     = false;
        uint64_t                               ticker_id_     = 0;
        /// on_pixels: staging buffers, and how many wait for the GPU.
        std::vector<std::shared_ptr<Readback>> readbacks_;
        int                                    in_flight_ = 0;
        uint64_t                               dropped_frames_ = 0;
        bool                                   poll_scheduled_ = false;
        /// Shared with posted tasks, which may outlive this window.
        std::shared_ptr<bool>                  alive_;
    };

} // namespace systems::leal::campello_widgets
