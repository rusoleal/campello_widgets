#pragma once

#include <campello_widgets/ui/frame_pacing.hpp>
#include <string>

#include <campello_widgets/ui/draw_command.hpp>
#include <campello_widgets/ui/color.hpp>

#include <cstdint>
#include <functional>
#include <vector>
#include <memory>

namespace systems::leal::campello_gpu
{
    class TextureView;
    class Surface;
    class CommandEncoder;
    class Fence;
}

namespace systems::leal::campello_widgets
{

    /**
     * @brief Immutable snapshot of everything the raster phase needs for one frame.
     *
     * Produced by `Renderer::buildFrame()` on the UI thread; consumed by
     * `Renderer::rasterFrame()`, which may run on a separate raster thread.
     * Nothing in this struct is written after construction — that is the
     * whole thread-safety contract of the UI/raster split: the raster phase
     * never reads a live, UI-thread-mutable `Renderer` member, only the
     * values frozen into this package at `buildFrame()`-return time.
     */
    struct FramePackage
    {
        DrawList draw_list;

        float viewport_width  = 0.0f;
        float viewport_height = 0.0f;
        float device_pixel_ratio = 1.0f;
        Color clear_color;
        // See Renderer's constructor doc comment on `clear_target`.
        bool  clear_target = true;

        bool  has_backdrop_filter = false;
        float max_sigma_x = 0.0f;
        float max_sigma_y = 0.0f;

        std::shared_ptr<campello_gpu::TextureView> target;


        /**

         * Optional presentable surface (one per window, Phase 17). When set

         * and `target` is null, Renderer::rasterFrame() acquires the target

         * from it on the raster thread and binds the present to its own

         * command buffer (Surface::schedulePresent()) instead of the

         * device-wide Device::scheduleNextPresent() slot, which several

         * windows on separate raster threads could otherwise race on.

         */

        std::shared_ptr<campello_gpu::Surface> surface;

        // Owning handle for a platform-native drawable (e.g. CAMetalDrawable)
        // that must stay alive until raster has presented it. Platform code
        // is responsible for wrapping the native handle in a shared_ptr with
        // an appropriate release deleter; campello_widgets treats this as
        // opaque and only keeps it alive for the package's lifetime.
        std::shared_ptr<void> retained_drawable;

        uint64_t frame_id = 0; // diagnostics only

        // A refresh-paced window's frame (WindowOptions::refresh_paced): when
        // to present it, steady_clock nanoseconds (Surface::
        // setNextPresentTime()), 0 for as soon as possible; the refresh it's
        // for; and the meter that hears when it reached the display.
        uint64_t                     present_at_ns = 0;
        FrameTarget                  present_target;
        std::shared_ptr<PacingMeter> pacing;

        // Debug frame capture (see Renderer::requestFrameCapture()): when
        // non-empty, rasterFrame() also draws this frame into an offscreen
        // texture and saves it to this PNG path. Empty on normal frames.
        std::string capture_path;

        // GPU work render objects queued for this frame (see
        // Renderer::scheduleGpuUpload()), recorded at the start of its
        // command encoder, before any pass that samples what they write.
        std::vector<std::function<void(campello_gpu::CommandEncoder&)>> gpu_uploads;
        // GPU work recorded after the frame has been drawn into `target`, in
        // the same command buffer: e.g. copying the frame into a readback
        // buffer (OffscreenWindow::on_pixels). Set by whoever drives the
        // frame, between buildFrame() and rasterFrame(). Only recorded when
        // rasterFrame() draws the frame (returns true).
        std::vector<std::function<void(campello_gpu::CommandEncoder&)>> after_draw;
        // Signaled when the frame's command buffer has finished on the GPU,
        // so its results (`target`, what `after_draw` wrote) can be read
        // without waiting. Only submitted when rasterFrame() returns true.
        std::shared_ptr<campello_gpu::Fence> fence;
    };

} // namespace systems::leal::campello_widgets
