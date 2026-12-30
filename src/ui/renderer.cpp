#include "gpu/reduced_blur.hpp"
#include <campello_widgets/ui/renderer.hpp>
#include <campello_widgets/ui/quad_warp.hpp>
#include <campello_widgets/ui/frame_timings.hpp>
#include <campello_widgets/ui/pixel_image.hpp>
#include <campello_widgets/ui/text_system.hpp>
#include <campello_widgets/ui/gesture_constants.hpp>
#include <campello_widgets/ui/raster_thread.hpp>
#include <campello_gpu/surface.hpp>
#include <campello_widgets/ui/view.hpp>
#include <campello_widgets/ui/paint_context.hpp>
#include <campello_widgets/ui/post_frame_callbacks.hpp>
#include <campello_widgets/ui/microtask.hpp>
#include <campello_widgets/widgets/element.hpp>
#include <campello_widgets/ui/debug_flags.hpp>
#include <campello_widgets/ui/box_constraints.hpp>
#include <campello_widgets/ui/pointer_dispatcher.hpp>
#include <campello_widgets/ui/ticker.hpp>
#include <campello_widgets/ui/text_span.hpp>
#include <campello_widgets/ui/text_style.hpp>
#include <campello_widgets/ui/thread_checker.hpp>
#include "gpu/path_tessellation.hpp"
#include "gpu/text_quad.hpp"
#include "diagnostics/frame_capture.hpp"
#include <vector_math/vector3.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>

#include <campello_gpu/device.hpp>
#include <campello_gpu/fence.hpp>
#include <campello_gpu/command_encoder.hpp>
#include <campello_gpu/render_pass_encoder.hpp>
#include <campello_gpu/texture.hpp>
#include <campello_gpu/texture_view.hpp>
#include <campello_gpu/constants/texture_type.hpp>
#include <campello_gpu/constants/texture_usage.hpp>
#include <campello_gpu/descriptors/begin_render_pass_descriptor.hpp>

#include <algorithm>
#include <atomic>

// The built-in fragment programs (CMakeLists.txt: src/shaders/bloom/generated).
#include "bloom_combine_program.h"
#include "bloom_down_program.h"
#include "color_matrix_program.h"
#include <optional>
#include <variant>

namespace GPU = systems::leal::campello_gpu;

namespace
{
    // Whether a layer in `list` blends with what's under it in a way
    // `backend` does by copying it (the main pass then draws into a texture
    // it can copy from, Renderer::rasterFrame()).
    bool copiesUnderALayerIn(const systems::leal::campello_widgets::DrawList& list,
                             const systems::leal::campello_widgets::IDrawBackend& backend)
    {
        using namespace systems::leal::campello_widgets;
        for (const auto& command : list)
            if (const auto* layer = std::get_if<SaveLayerCmd>(&command))
                if (blendsWithDestination(layer->paint.blend_mode) &&
                    !backend.compositesInPlace(layer->paint.blend_mode))
                    return true;
        return false;
    }
}

namespace systems::leal::campello_widgets
{
    // A shape's local bounds grown to cover its stroke: half the stroke
    // width, times `join_factor` for corners (a miter reaches further).
    static Rect outsetBy(const Rect& r, float d)
    {
        return Rect::fromLTWH(r.x - d, r.y - d, r.width + 2.0f * d, r.height + 2.0f * d);
    }

    static Rect outsetForStroke(const Rect& r, const Paint& paint, float join_factor)
    {
        if (paint.style != PaintStyle::stroke) return r;
        return outsetBy(r, paint.stroke_width * 0.5f * join_factor);
    }

    // The backends' circle, oval, rounded-rect and arc pipelines place the
    // shape from two transformed corners of its box, so they only hold for
    // a transform that moves and scales without turning, skewing or
    // mirroring (circles, rounded rects and arcs: by one factor, since their
    // radii are scaled by one). Under any other transform the shape is drawn
    // as the equivalent path, which every backend transforms per vertex.
    static bool fitsShapePipeline(const Matrix4& t, bool uniform_only)
    {
        const auto ex = t * systems::leal::vector_math::Vector4<float>(1.0f, 0.0f, 0.0f, 0.0f);
        const auto ey = t * systems::leal::vector_math::Vector4<float>(0.0f, 1.0f, 0.0f, 0.0f);
        const float sx = ex.x();
        const float sy = ey.y();
        if (sx <= 0.0f || sy <= 0.0f) return false;  // mirrored or collapsed
        constexpr float tolerance = 1e-4f;
        if (std::fabs(ex.y()) > tolerance * sx || std::fabs(ey.x()) > tolerance * sy) return false;
        if (uniform_only && std::fabs(sx - sy) > tolerance * std::max(sx, sy)) return false;
        return true;
    }

    /// `cmd` as a DrawPathCmd if it's a shape its pipeline can't draw under
    /// `t` (fitsShapePipeline()); nothing otherwise.
    static std::optional<DrawCommand> shapeAsPath(const DrawCommand& cmd, const Matrix4& t)
    {
        return std::visit([&](const auto& c) -> std::optional<DrawCommand> {
            using T = std::decay_t<decltype(c)>;
            Path path;
            if constexpr (std::is_same_v<T, DrawCircleCmd>)
            {
                if (fitsShapePipeline(t, true)) return std::nullopt;
                path.addOval(Rect::fromLTWH(c.center.x - c.radius, c.center.y - c.radius,
                                            c.radius * 2.0f, c.radius * 2.0f));
                return DrawCommand{DrawPathCmd{std::move(path), c.paint}};
            }
            else if constexpr (std::is_same_v<T, DrawOvalCmd>)
            {
                if (fitsShapePipeline(t, false)) return std::nullopt;
                path.addOval(c.rect);
                return DrawCommand{DrawPathCmd{std::move(path), c.paint}};
            }
            else if constexpr (std::is_same_v<T, DrawRRectCmd>)
            {
                if (fitsShapePipeline(t, true)) return std::nullopt;
                path.addRRect(c.rrect);
                return DrawCommand{DrawPathCmd{std::move(path), c.paint}};
            }
            else if constexpr (std::is_same_v<T, DrawArcCmd>)
            {
                if (fitsShapePipeline(t, true)) return std::nullopt;
                if (c.use_center)
                {
                    // A pie: from the centre, round the arc and back.
                    path.moveTo(c.rect.x + c.rect.width * 0.5f, c.rect.y + c.rect.height * 0.5f);
                    path.arcTo(c.rect, c.start_angle, c.sweep_angle, false);
                    path.close();
                }
                else
                {
                    path.addArc(c.rect, c.start_angle, c.sweep_angle);
                }
                return DrawCommand{DrawPathCmd{std::move(path), c.paint}};
            }
            else
            {
                return std::nullopt;
            }
        }, cmd);
    }

    namespace
    {
        // A layer's paint changes its pixels before it's composited
        // (Renderer::filterLayerPaint()).
        bool filtersLayer(const Paint& p) noexcept
        {
            return p.image_filter || (p.color_filter && p.color_filter->kind == ColorFilterKind::matrix);
        }

        // Mirrors the Gaussian kernel radius the blur shader actually uses
        // (shaders/metal/widgets.metal: RADIUS = min(ceil(2.5 * sigma), 12))
        // so the dirty-region margin matches how far blur sampling actually
        // reaches, on each axis, beyond a BackdropFilter's exact footprint.
        constexpr float kBlurMarginFactor = 2.5f;
        constexpr float kBlurMarginCap    = 12.0f;

        // Builds the translated child DrawList used by applyClipShape(),
        // applyShaderMask(), and applySaveLayer() to paint an offscreen
        // child so its content lands at (0,0) in the child texture.
        //
        // A PushTransformCmd{translate(-dx,-dy)} alone is NOT enough: the
        // main dispatch loop's PushClipRectCmd/PushClipRRectCmd/
        // PushClipOvalCmd handlers assign `current_clip = c.rect` (or
        // equivalent) directly, without applying `current_transform` —
        // correct for the normal case, where Canvas::clipRect() etc. have
        // already baked the active transform into the stored rect at
        // capture time, so re-applying it at replay would double it. But
        // that assumption breaks here: these commands were captured
        // against the *original* canvas transform, before this function's
        // synthetic offset existed, so their stored geometry is still in
        // absolute canvas space. Replayed as-is, a clip nested inside this
        // offscreen child (e.g. RenderImage's own clipRect for
        // BoxFit.none/fitHeight, nested inside a ClipRRect ancestor) ends
        // up clipping to a region entirely outside the child texture's
        // small (0,0)-origin bounds — hiding the content completely rather
        // than just cropping it, which is exactly what going through this
        // path is supposed to produce for an oversized child.
        //
        // Manually shifting each clip command's own stored geometry by the
        // same (-dx,-dy) here keeps it consistent with the synthetic
        // transform. PushClipPathCmd is left untranslated — Path has no
        // translate() yet — so a path-shaped clip nested inside one of
        // these offscreen composites remains a known gap.
        DrawList translateChildCommands(const DrawList& child_cmds, float dx, float dy)
        {
            DrawList translated;
            translated.reserve(child_cmds.size() + 2);
            translated.push_back(PushTransformCmd{
                Matrix4::translate(vector_math::Vector3<float>(-dx, -dy, 0.0f))});

            for (const auto& cc : child_cmds)
            {
                std::visit([&](auto arg) {
                    using T = std::decay_t<decltype(arg)>;
                    if constexpr (std::is_same_v<T, PushClipRectCmd>)
                    {
                        arg.rect.x -= dx;
                        arg.rect.y -= dy;
                    }
                    else if constexpr (std::is_same_v<T, PushClipRRectCmd>)
                    {
                        arg.rrect.rect.x -= dx;
                        arg.rrect.rect.y -= dy;
                    }
                    else if constexpr (std::is_same_v<T, PushClipOvalCmd>)
                    {
                        arg.rect.x -= dx;
                        arg.rect.y -= dy;
                    }
                    translated.push_back(arg);
                }, cc);
            }

            translated.push_back(PopTransformCmd{});
            return translated;
        }
    }

    Renderer::Renderer(
        std::shared_ptr<campello_gpu::Device> device,
        std::shared_ptr<RenderBox>            root_render_object,
        Color                                 clear_color,
        bool                                  clear_target)
        : device_(std::move(device))
        , root_(std::move(root_render_object))
        , clear_color_(clear_color)
        , clear_target_(clear_target)
    {
        detail::currentRenderer().store(this, std::memory_order_release);
    }

    Renderer::~Renderer()
    {
        // Device::submit() is pipelined (kFramesInFlight-deep, doesn't
        // block), so the last couple of submitted frames' command buffers
        // may still be executing on the GPU here. The caches below
        // (text_texture_cache_, clip_shape_gpu_cache_, ...) hold
        // Texture/BindGroup shared_ptrs whose destructors free the
        // underlying GPU handles immediately and unconditionally; freeing
        // one still referenced by an in-flight command buffer is a
        // validation error (and undefined behaviour without validation
        // layers). Wait here, before any member below is torn down by the
        // implicit reverse-declaration-order destruction that follows this
        // body, so every one of those immediate frees is safe.
        if (device_)
            device_->waitForIdle();

        if (detail::currentRenderer().load(std::memory_order_acquire) == this)
            detail::currentRenderer().store(nullptr, std::memory_order_release);
        // Layout set RenderObject's active backend to ours; don't leave it
        // pointing at a deleted backend (text layout calls through it).
        RenderObject::clearActiveBackend(draw_backend_.get());
    }

    // ------------------------------------------------------------------
    // Public API
    // ------------------------------------------------------------------

    void Renderer::setDevicePixelRatio(float dpr) noexcept
    {
        // Clamp to reasonable range to avoid division by zero or nonsense values
        if (dpr < 0.1f) dpr = 0.1f;
        if (dpr > 10.0f) dpr = 10.0f;
        
        if (device_pixel_ratio_ != dpr) {
            device_pixel_ratio_ = dpr;
            // Mark root as needing layout since the coordinate system changed
            if (root_) root_->markNeedsLayout();
        }
    }

    void Renderer::setDisplayRefreshHz(float hz) noexcept
    {
        if (hz < 1.0f) hz = 1.0f;
        if (hz > 1000.0f) hz = 1000.0f;
        display_refresh_hz_ = hz;
    }

    std::optional<FramePackage> Renderer::buildFrame(float viewport_width, float viewport_height)
    {
        ThreadChecker::instance().assertOnBoundThread("Renderer::buildFrame");
        const uint64_t now_ms = currentMonotonicMs();

        // With several windows (Phase 17) each one's frame runs here in
        // turn on the UI thread: make this window ambient, and make this
        // renderer the one paint()-time dirty-region notes and other
        // currentRenderer() users report to. It used to be set only by the
        // constructor, so the last-created window's renderer won.
        View::Scope view_scope(view_ ? view_ : View::current());
        detail::currentRenderer().store(this, std::memory_order_release);

        PointerDispatcher* dispatcher = (view_ && View::isAlive(view_))
            ? &view_->pointerDispatcher() : PointerDispatcher::activeDispatcher();
        if (dispatcher)
            dispatcher->tick(now_ms);

        if (auto* ts = TickerScheduler::active())
            ts->tick(now_ms);

        // The app's own downloadAsync() and getGPUExecutionTimeAsync() on
        // this device: before the build, so what they change is in this frame.
        if (delivers_gpu_results_ && device_)
            device_->processEvents();

        // Microtasks scheduled since the last event (scheduleMicrotask()
        // asks for this frame) run before the build.
        Microtasks::drain();

        pollCaptureEnvironment();

        // "Build" phase: widget rebuild, layout, and paint-command recording —
        // mirrors Flutter's UI-thread timing. Bracketed with wall-clock
        // timestamps so the overlay shows actual work cost, not request rate.
        const auto build_start = std::chrono::steady_clock::now();
        const bool print_sub_phases = DebugFlags::printRasterSubPhaseTimings;
        auto       sub_phase_start  = build_start;
        auto markBuildSubPhase = [&](const char* label)
        {
            if (!print_sub_phases) return;
            const auto now = std::chrono::steady_clock::now();
            std::fprintf(stderr, "  [build]  %-16s %6.3f ms\n", label,
                std::chrono::duration<float, std::milli>(now - sub_phase_start).count());
            sub_phase_start = now;
        };

        Element::buildScope();
        markBuildSubPhase("buildScope");

        layoutPass(viewport_width, viewport_height);
        markBuildSubPhase("layoutPass");

        // Consume the paint-requested latch instead of checking
        // root_->needsPaint(): markNeedsPaint() now stops propagating once
        // it reaches a repaint boundary (see RenderObject::
        // isRepaintBoundary()'s doc), so a dirty leaf under a boundary
        // never reaches root — root's own flag can no longer answer "does
        // anything need painting." See notePaintRequested()'s doc.
        if (!root_ || !std::exchange(paint_requested_, false)) {
            if (print_sub_phases)
                std::fprintf(stderr, "[buildFrame] skip: paint_not_requested\n");
            PostFrameCallbacks::runPending();
            return std::nullopt;
        }

        // Generate the draw list once (headless — no encoder). This also
        // paints the performance overlay, which reads raster_sampler_ —
        // guard with sampler_mutex_ since rasterFrame() may be writing it
        // concurrently on a separate raster thread.
        DrawList draw_list;
        const uint64_t frame_id = FrameTimings::beginFrame();
        {
            std::lock_guard<std::mutex> lock(sampler_mutex_);
            draw_list = generateDrawList(viewport_width, viewport_height);
        }
        FrameTimings::endFrame();
        markBuildSubPhase("generateDrawList");

        const auto build_end = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> lock(sampler_mutex_);
            build_sampler_.recordDuration(
                std::chrono::duration<float, std::milli>(build_end - build_start).count());
        }

        if (draw_list.empty()) {
            if (print_sub_phases)
                std::fprintf(stderr, "[buildFrame] skip: draw_list empty\n");
            PostFrameCallbacks::runPending();
            return std::nullopt;
        }
        if (print_sub_phases)
            std::fprintf(stderr, "[buildFrame] submitting draw_list size=%zu\n", draw_list.size());

        // Snapshot everything the raster phase needs into an immutable
        // package — the raster phase must never read these Renderer
        // members live, since buildFrame() may be called again (for the
        // next frame) while rasterFrame() is still processing this one.
        //
        // has_backdrop_filter_ tells us at least one BackdropFilter painted
        // this frame, but the capture pass it gates is only worth its cost
        // if content within blur range of one of those filters actually
        // changed — evaluated now, after the full paint walk, since a
        // filter can sample content painted anywhere in the frame,
        // including subtrees walked after it (see anyRegionDirty()'s doc).
        const float margin_x = std::min(max_sigma_x_ * kBlurMarginFactor, kBlurMarginCap);
        const float margin_y = std::min(max_sigma_y_ * kBlurMarginFactor, kBlurMarginCap);
        const bool  needs_backdrop_capture = has_backdrop_filter_ &&
            anyRegionDirty(backdrop_regions_, margin_x, margin_y,
                           dirty_rects_, dirty_region_overflowed_);

        if (DebugFlags::printDirtyRegionTrace)
        {
            static uint64_t frame_no = 0;
            std::fprintf(stderr,
                "[dirty] frame %llu: dirty_rects=%zu overflowed=%d backdrop_regions=%zu "
                "margin=(%.1f,%.1f) has_backdrop_filter=%d -> needs_capture=%d\n",
                static_cast<unsigned long long>(frame_no++), dirty_rects_.size(),
                dirty_region_overflowed_ ? 1 : 0, backdrop_regions_.size(),
                margin_x, margin_y, has_backdrop_filter_ ? 1 : 0,
                needs_backdrop_capture ? 1 : 0);
            for (const Rect& r : backdrop_regions_)
                std::fprintf(stderr, "[dirty]   backdrop region (%.0f,%.0f %.0fx%.0f)\n",
                             r.x, r.y, r.width, r.height);
        }

        FramePackage package;
        package.draw_list           = std::move(draw_list);
        package.viewport_width      = viewport_width;
        package.viewport_height     = viewport_height;
        package.device_pixel_ratio  = device_pixel_ratio_;
        package.clear_color         = clear_color_;
        package.clear_target        = clear_target_;
        package.has_backdrop_filter = needs_backdrop_capture;
        package.max_sigma_x         = max_sigma_x_;
        package.max_sigma_y         = max_sigma_y_;
        package.capture_path        = std::exchange(pending_capture_path_, std::string{});
        package.gpu_uploads         = std::exchange(pending_gpu_uploads_, {});
        package.frame_id            = frame_id;

        // Consume-and-clear the pending drawable, mirroring the old
        // single-threaded contract exactly. Wrapped in a non-owning
        // shared_ptr<void> so back-compat callers (setPendingDrawable() +
        // renderFrame(), used by iOS/Android/Windows/Linux today) need no
        // changes; platforms adopting a real raster thread should instead
        // assign package.retained_drawable directly with an owning deleter
        // after buildFrame() returns (see RasterThread-based platforms).
        if (pending_drawable_) {
            package.retained_drawable = std::shared_ptr<void>(pending_drawable_, [](void*) {});
            pending_drawable_ = nullptr;
        }

        PostFrameCallbacks::runPending();
        return package;
    }

    void Renderer::scheduleGpuUpload(std::function<void(campello_gpu::CommandEncoder&)> upload)
    {
        if (upload) pending_gpu_uploads_.push_back(std::move(upload));
    }

    bool Renderer::rasterFrame(const FramePackage& package)
    {
        // Each window's renderer must always be rasterized on the same raster
        // thread (its window's). Bound on the first call from a RasterThread
        // worker; platforms that rasterize on the UI thread aren't checked.
        if (RasterThread::isCurrentThreadRasterThread())
        {
            const auto self = std::this_thread::get_id();
            std::thread::id expected{};
            if (!raster_thread_id_.compare_exchange_strong(expected, self) && expected != self)
            {
#ifndef NDEBUG
                std::fprintf(stderr, "[campello_widgets] FATAL: Renderer::rasterFrame called from "
                                     "a different raster thread than this renderer's.\n");
                std::abort();
#endif
            }
        }

        // target may be nullptr on Vulkan — that signals "render to swapchain".
        // campello_gpu's beginRenderPass acquires the swapchain image automatically
        // when view == nullptr, so we do not guard against null here.
        std::shared_ptr<campello_gpu::TextureView> target = package.target;

        // Per-window surface: acquire this frame's image here, on the raster
        // thread that will also present it (see FramePackage::surface).
        if (!target && package.surface)
        {
            target = package.surface->acquireNextTexture();
            if (!target) return false;  // minimised / out of date / GPU behind: skip
        }

        ++frame_counter_;
        applyQueuedReplayEvictions();
        evictStaleGpuCaches();

        const float dpr = package.device_pixel_ratio;
        if (draw_backend_) {
            draw_backend_->setViewport(package.viewport_width, package.viewport_height);
            draw_backend_->setDevicePixelRatio(dpr);
            backend_dpr_ = dpr;
        }

        // "Raster" phase: GPU command encoding + submission — mirrors
        // Flutter's raster-thread timing. Note this measures CPU-side
        // encode/submit cost, not full async GPU execution time (which would
        // need a completion-handler timestamp).
        const auto raster_start = std::chrono::steady_clock::now();
        const bool print_sub_phases = DebugFlags::printRasterSubPhaseTimings;
        auto       sub_phase_start  = raster_start;
        auto markSubPhase = [&](const char* label)
        {
            if (!print_sub_phases) return;
            const auto now = std::chrono::steady_clock::now();
            std::fprintf(stderr, "  [raster] %-16s %6.3f ms\n", label,
                std::chrono::duration<float, std::milli>(now - sub_phase_start).count());
            sub_phase_start = now;
        };

        auto encoder = device_->createCommandEncoder();
        markSubPhase("create encoder");
        if (!encoder) { std::fprintf(stderr, "[raster] createCommandEncoder returned null\n"); return false; }

        for (const auto& upload : package.gpu_uploads) upload(*encoder);

        // Store frame-scoped context so flushDrawList can restart render passes.
        frame_encoder_ = encoder.get();
        frame_target_  = target;

        // Age out frame_bd_view_ from two generations ago — see its doc
        // comment in renderer.hpp for why this can no longer just be a
        // rasterFrame()-local variable. Unconditional (not just when this
        // frame has a backdrop filter) so a stretch of filter-less frames
        // still ages the retained views out instead of holding them forever.
        prev2_frame_bd_view_.reset();
        prev2_frame_bd_view_ = std::move(prev_frame_bd_view_);
        prev_frame_bd_view_  = std::move(frame_bd_view_);

        // ------------------------------------------------------------------
        // Pass 0: offscreen work (blurred shapes, text and box shadows)
        // before any pass on the target, so the passes below composite it
        // without ending and restarting (OFFSCREEN_PREPASS_PROPOSAL.md).
        // ------------------------------------------------------------------
        pass_restarts_ = 0;
        prepared_offscreen_.clear();
        prepareOffscreen(package.draw_list, package.viewport_width, package.viewport_height, dpr);
        markSubPhase("prepare");

        // ------------------------------------------------------------------
        // Pass 1 (optional): backdrop capture
        // Render the full scene to `backdrop_tex_` with backdrop-filter
        // children skipped.  The result is then blurred for use in Pass 2.
        // ------------------------------------------------------------------
        // frame_bd_view_ (declared in renderer.hpp) stays alive across the
        // two generations after this frame — see its doc comment there. A
        // rasterFrame()-local variable was only safe while
        // Device::submit() blocked until the GPU finished before returning.
        if (package.has_backdrop_filter && draw_backend_)
        {
            const uint32_t tw = static_cast<uint32_t>(package.viewport_width);
            const uint32_t th = static_cast<uint32_t>(package.viewport_height);

            // Allocate (or reuse) the backdrop texture.
            if (!backdrop_tex_ || backdrop_tex_w_ != tw || backdrop_tex_h_ != th)
            {
                const GPU::PixelFormat fmt = draw_backend_->offscreenPixelFormat();
                backdrop_tex_ = device_->createTexture(
                    GPU::TextureType::tt2d, fmt, tw, th, 1, 1, 1,
                    static_cast<GPU::TextureUsage>(
                        static_cast<int>(GPU::TextureUsage::renderTarget) |
                        static_cast<int>(GPU::TextureUsage::textureBinding) |
                        static_cast<int>(GPU::TextureUsage::copySrc)));
                backdrop_tex_w_ = tw;
                backdrop_tex_h_ = th;
            }

            // Render scene (backdrop-only mode) into backdrop_tex_.
            // arrayLayerCount = 1 (non-array 2D texture) — the default (-1,
            // an unsigned sentinel) produces an out-of-bounds slice range
            // that Metal's argument validation rejects.
            frame_bd_view_ = backdrop_tex_->createView(draw_backend_->offscreenPixelFormat(), 1);
            GPU::ColorAttachment bd_ca{};
            bd_ca.view          = frame_bd_view_;
            bd_ca.loadOp        = GPU::LoadOp::clear;
            bd_ca.storeOp       = GPU::StoreOp::store;
            bd_ca.clearValue[0] = package.clear_color.r;
            bd_ca.clearValue[1] = package.clear_color.g;
            bd_ca.clearValue[2] = package.clear_color.b;
            bd_ca.clearValue[3] = package.clear_color.a;

            GPU::BeginRenderPassDescriptor bd_desc{};
            bd_desc.colorAttachments = {bd_ca};

            auto bd_rpe = encoder->beginRenderPass(bd_desc);
            markSubPhase("backdrop begin");
            target_texture_ = backdrop_tex_;
            flushDrawList(package.draw_list, bd_rpe, frame_bd_view_,
                          package.viewport_width, package.viewport_height, dpr,
                          /*backdrop_pass=*/true);
            target_texture_.reset();
            markSubPhase("backdrop flush");
            bd_rpe->end();

            // Blur the captured backdrop.
            blurred_backdrop_tex_ = draw_backend_->blurTexture(
                backdrop_tex_, package.max_sigma_x, package.max_sigma_y, *encoder);
            markSubPhase("backdrop blur");
        }

        // ------------------------------------------------------------------
        // Pass 2 (main): render to the swapchain target.
        // BackdropFilter regions draw the pre-blurred backdrop_tex_.
        // ShaderMask regions spawn their own offscreen sub-passes.
        // ------------------------------------------------------------------
        // A layer blending with what's under it (blendsWithDestination())
        // reads the pass's target, which a swapchain image can't be: such a
        // frame draws into scene_tex_, then onto the target as it is. Only
        // a target this renderer clears: one that keeps what another
        // renderer drew can't be copied into the scene first.
        std::shared_ptr<campello_gpu::TextureView> pass_target = target;
        const bool through_scene = package.clear_target && draw_backend_ &&
                                   draw_backend_->supportsDestinationBlends() &&
                                   copiesUnderALayerIn(package.draw_list, *draw_backend_);
        if (through_scene)
        {
            const auto tw = static_cast<uint32_t>(package.viewport_width);
            const auto th = static_cast<uint32_t>(package.viewport_height);
            if (!scene_tex_ || scene_tex_w_ != tw || scene_tex_h_ != th)
            {
                scene_tex_ = device_->createTexture(
                    GPU::TextureType::tt2d, draw_backend_->offscreenPixelFormat(), tw, th, 1, 1, 1,
                    static_cast<GPU::TextureUsage>(
                        static_cast<int>(GPU::TextureUsage::renderTarget) |
                        static_cast<int>(GPU::TextureUsage::textureBinding) |
                        static_cast<int>(GPU::TextureUsage::copySrc)));
                scene_view_ = scene_tex_ ? scene_tex_->createView(draw_backend_->offscreenPixelFormat(), 1) : nullptr;
                scene_tex_w_ = tw;
                scene_tex_h_ = th;
            }
            if (scene_view_) pass_target = scene_view_;
        }
        const bool scene = pass_target != target;

        GPU::ColorAttachment main_ca{};
        main_ca.view          = pass_target;
        main_ca.loadOp        = package.clear_target ? GPU::LoadOp::clear : GPU::LoadOp::load;
        main_ca.storeOp       = GPU::StoreOp::store;
        main_ca.clearValue[0] = package.clear_color.r;
        main_ca.clearValue[1] = package.clear_color.g;
        main_ca.clearValue[2] = package.clear_color.b;
        main_ca.clearValue[3] = package.clear_color.a;

        GPU::BeginRenderPassDescriptor main_desc{};
        main_desc.colorAttachments = {main_ca};

        auto main_rpe = encoder->beginRenderPass(main_desc);
        markSubPhase("main begin");

        if (!main_rpe) {
            std::fprintf(stderr, "[raster] beginRenderPass returned null\n");
            prepared_offscreen_.clear();
            frame_encoder_ = nullptr;
            frame_target_.reset();
            // createCommandEncoder() already advanced the frames-in-flight
            // ring and reset this generation's fence before we ever got
            // here (see DeviceData::beginFrameRing()). That fence can only
            // be signaled by a submission referencing it — discarding the
            // encoder without submitting leaves it permanently unsignaled,
            // and every future frame that cycles back to this same ring
            // slot (or, if a swapchain image was acquired, this same image
            // index) then hangs forever waiting on it. Submit the
            // (possibly empty) command buffer so the ring stays healthy;
            // this drops one frame instead of freezing the app.
            auto cmd_buffer = encoder->finish();
            if (cmd_buffer) {
                submitWithRetirement(std::move(cmd_buffer));
            }
            return false;
        }

        target_texture_ = scene ? scene_tex_ : nullptr;
        flushDrawList(package.draw_list, main_rpe, pass_target,
                      package.viewport_width, package.viewport_height, dpr,
                      /*backdrop_pass=*/false);
        target_texture_.reset();
        markSubPhase("main flush");
        if (main_rpe) main_rpe->end();
        if (scene)
        {
            // The scene onto the target, as it is: one quad, blending off.
            GPU::ColorAttachment ca{};
            ca.view    = target;
            ca.loadOp  = GPU::LoadOp::clear;
            ca.storeOp = GPU::StoreOp::store;
            GPU::BeginRenderPassDescriptor desc{};
            desc.colorAttachments = {ca};
            if (auto rpe = encoder->beginRenderPass(desc))
            {
                const Rect all = Rect::fromLTWH(0.0f, 0.0f, package.viewport_width, package.viewport_height);
                draw_backend_->setViewportSize(package.viewport_width, package.viewport_height);
                Paint as_is;
                as_is.color      = Color::white();
                as_is.blend_mode = BlendMode::src;
                draw_backend_->saveLayerComposite(scene_tex_, SaveLayerCmd{all, as_is}, Matrix4::identity(), all, *rpe);
                rpe->end();
            }
        }
        markSubPhase("main end");
        prepared_offscreen_.clear();
        last_pass_restarts_ = pass_restarts_;
        if (print_sub_phases)
            std::fprintf(stderr, "  [raster] pass restarts    %d\n", pass_restarts_);

        for (const auto& record : package.after_draw) record(*encoder);

        frame_encoder_ = nullptr;
        frame_target_.reset();

        // Schedule swapchain presentation just before our submit() so that
        // nested submit() calls (e.g. from offscreen renderers triggered
        // during the layout pass) cannot steal the drawable.
        if (package.retained_drawable && !package.surface && !capture_pass_) {
            device_->scheduleNextPresent(package.retained_drawable.get());
        }

        auto cmd_buffer = encoder->finish();
        // A per-window surface presents with *this* command buffer only.
        if (package.surface && cmd_buffer && !capture_pass_) {
            // A refresh-paced frame: presented for its refresh, and the
            // window's meter told what to expect (the platform reports when
            // it reached the display).
            if (package.present_at_ns) {
                // Half a refresh before it: "at a time" is the first refresh
                // at or after it, and the predicted refresh time can fall a
                // hair after the real one, which would hold every frame one
                // refresh too long (and raise the latency for ever).
                const uint64_t early = package.present_target.period_ns / 2;
                package.surface->setNextPresentTime(package.present_at_ns > early ? package.present_at_ns - early
                                                                                  : package.present_at_ns);
                if (package.pacing) package.pacing->expect(package.frame_id, package.present_target);
            }
            package.surface->schedulePresent(cmd_buffer);
        }
        markSubPhase("finish");

        // TEMP diagnostic — measuring real GPU execution time (not just
        // CPU-side submit cost) via campello_gpu's CommandBuffer::
        // getGPUExecutionTime(), to find out whether the ~3x vsync-callback
        // throttle measured via Perfetto on Android/Adreno is explained by
        // actual GPU hardware time exceeding one frame budget. Retains a
        // second shared_ptr so this doesn't disturb submit()'s own
        // genCommandBuffer[gen] lifetime tracking. waitForIdle() below
        // deliberately introduces a real GPU-vs-CPU sync point (the time
        // is only known once the GPU is done) — acceptable for occasional
        // diagnostic frames, never for every frame. Remove before committing.
        static int s_gpu_time_frame = 0;
        const bool measure_gpu_time = print_sub_phases && (++s_gpu_time_frame % 10 == 0);
        std::shared_ptr<GPU::CommandBuffer> cmd_buffer_for_timing =
            measure_gpu_time ? cmd_buffer : nullptr;

        submitWithRetirement(std::move(cmd_buffer), capture_pass_ ? nullptr : package.fence);
        markSubPhase("submit");

        if (cmd_buffer_for_timing) {
            device_->waitForIdle();
            const uint64_t gpu_ns = cmd_buffer_for_timing->getGPUExecutionTime();
            std::fprintf(stderr, "  [raster] %-16s %6.3f ms (real GPU time)\n",
                "GPU_EXEC", gpu_ns / 1e6);
        }

        if (print_sub_phases)
            std::fprintf(stderr, "  [raster] %-16s %6.3f ms\n", "TOTAL",
                std::chrono::duration<float, std::milli>(
                    std::chrono::steady_clock::now() - raster_start).count());

        if (capture_pass_) {
            return true;  // offscreen redraw for a capture: not a presented frame
        }
        if (!package.capture_path.empty()) {
            captureFrame(package);
        }

        const auto raster_end = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> lock(sampler_mutex_);
            raster_sampler_.recordDuration(
                std::chrono::duration<float, std::milli>(raster_end - raster_start).count());

            const uint64_t present_now_ms = std::chrono::duration_cast<
                std::chrono::milliseconds>(raster_end.time_since_epoch()).count();
            recordPresentSample(present_fps_sampler_, last_present_ms_, present_now_ms);
        }

        return true;
    }

    void Renderer::requestFrameCapture(std::string png_path)
    {
        pending_capture_path_ = std::move(png_path);
        forceRefresh();
        notePaintRequested();
        FrameScheduler::scheduleFrame();
    }

    void Renderer::pollCaptureEnvironment()
    {
        ++build_ticks_;
        if (!env_capture_read_) {
            env_capture_read_ = true;
            if (const char* path = std::getenv("CAMPELLO_WIDGETS_CAPTURE"); path && *path) {
                env_capture_path_ = path;
                // Several windows (Phase 17) each have a renderer: "{renderer}"
                // in the path becomes 0, 1, 2... in the order renderers start.
                static int s_capture_renderer_index = 0;
                if (const auto at = env_capture_path_.find("{renderer}"); at != std::string::npos)
                    env_capture_path_.replace(at, 10, std::to_string(s_capture_renderer_index++));
                env_capture_tick_ = 60;
                if (const char* frame = std::getenv("CAMPELLO_WIDGETS_CAPTURE_FRAME"))
                    env_capture_tick_ = std::strtoull(frame, nullptr, 10);
            }
        }
        if (!env_capture_path_.empty() && build_ticks_ >= env_capture_tick_) {
            requestFrameCapture(std::exchange(env_capture_path_, std::string{}));
        }
    }

    void Renderer::captureFrame(const FramePackage& package)
    {
        namespace GPU = campello_gpu;
        const uint32_t w = static_cast<uint32_t>(package.viewport_width);
        const uint32_t h = static_cast<uint32_t>(package.viewport_height);
        const GPU::PixelFormat format =
            draw_backend_ ? draw_backend_->offscreenPixelFormat() : GPU::PixelFormat::bgra8unorm;
        auto texture = (w > 0 && h > 0)
            ? device_->createTexture(GPU::TextureType::tt2d, format, w, h, 1, 1, 1,
                  static_cast<GPU::TextureUsage>(
                      static_cast<int>(GPU::TextureUsage::renderTarget) |
                      static_cast<int>(GPU::TextureUsage::copySrc)))
            : nullptr;
        auto view = texture ? texture->createView(format, 1) : nullptr;
        if (!view) {
            std::fprintf(stderr, "[campello_widgets] frame capture: could not create a %ux%u target\n", w, h);
            return;
        }

        // Same frame, drawn again into our own texture: the presented one
        // (e.g. a CAMetalDrawable) usually can't be read back.
        FramePackage copy = package;
        copy.target = view;
        copy.retained_drawable.reset();
        copy.capture_path.clear();
        copy.after_draw.clear();  // already recorded with the frame
        copy.fence.reset();
        copy.clear_target = true;
        capture_pass_ = true;
        const bool drawn = rasterFrame(copy);
        capture_pass_ = false;

        std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4);
        if (!drawn || !texture->download(0, 0, pixels.data(), pixels.size())) {
            std::fprintf(stderr, "[campello_widgets] frame capture: drawing or reading back the frame failed\n");
            return;
        }
        if (detail::writeFramePng(package.capture_path, w, h, pixels.data(), format)) {
            std::fprintf(stderr, "[campello_widgets] frame captured to %s (%ux%u)\n",
                         package.capture_path.c_str(), w, h);
        }
    }

    void Renderer::recordPresentSample(
        campello_gpu::FrameTimeSampler& sampler,
        uint64_t&                       last_ms,
        uint64_t                        now_ms,
        uint64_t                        idle_gap_reset_ms)
    {
        if (last_ms != 0 && now_ms - last_ms > idle_gap_reset_ms)
            sampler.reset();
        sampler.record(now_ms);
        last_ms = now_ms;
    }

    std::shared_ptr<campello_gpu::Texture> Renderer::pixelTexture(const std::shared_ptr<const PixelImage>& image)
    {
        auto it = pixel_texture_cache_.find(image.get());
        // The same address can be a new image once the old one is gone.
        if (it != pixel_texture_cache_.end() && it->second.image.lock() != image)
        {
            retireTexture(std::move(it->second.texture));
            pixel_texture_cache_.erase(it);
            it = pixel_texture_cache_.end();
        }
        if (it == pixel_texture_cache_.end())
        {
            auto texture = image->createTexture(device_.get());
            if (!texture) return nullptr;
            it = pixel_texture_cache_.emplace(image.get(), PixelTextureEntry{image, std::move(texture), 0}).first;
        }
        it->second.last_used_frame = frame_counter_;
        return it->second.texture;
    }

    bool Renderer::renderFrame(
        std::shared_ptr<campello_gpu::TextureView> target,
        float viewport_width,
        float viewport_height)
    {
        auto package = buildFrame(viewport_width, viewport_height);
        if (!package) return false;
        package->target = std::move(target);
        return rasterFrame(*package);
    }

    // ------------------------------------------------------------------
    // Private
    // ------------------------------------------------------------------

    void Renderer::layoutPass(float viewport_width, float viewport_height)
    {
        if (!root_) return;

        // Reset per-frame backdrop tracking before traversal.
        has_backdrop_filter_ = false;
        max_sigma_x_         = 0.0f;
        max_sigma_y_         = 0.0f;
        backdrop_regions_.clear();

        // Reset per-frame dirty-region tracking before traversal.
        dirty_rects_.clear();
        dirty_region_overflowed_ = false;

        // Convert physical viewport dimensions to logical pixels for layout.
        // All widget layout operates in logical (device-independent) pixels.
        const float logical_viewport_width  = viewport_width  / device_pixel_ratio_;
        const float logical_viewport_height = viewport_height / device_pixel_ratio_;

        // view_insets_ is already in logical points (set from platform
        // safeAreaInsets which are in points, not physical pixels).
        const EdgeInsets& logical_insets = view_insets_;

        const float safe_width  = logical_viewport_width  - logical_insets.horizontal();
        const float safe_height = logical_viewport_height - logical_insets.vertical();

        const BoxConstraints screen_constraints =
            BoxConstraints::tight(safe_width, safe_height);

        RenderObject::setActiveBackend(draw_backend_.get());
        RenderObject::setActiveDevicePixelRatio(device_pixel_ratio_);
        root_->layout(screen_constraints);
        // Note: We don't clear the backend here because it's needed for text
        // measurement during hit testing (e.g., TextField cursor positioning).
        // ~Renderer() and setDrawBackend() clear it.
    }

    DrawList Renderer::generateDrawList(float viewport_width, float viewport_height)
    {
        if (!root_) return {};

        // Headless PaintContext: collects draw commands without a GPU encoder.
        // The backend must be active during paint so that render objects that call
        // measureText() (e.g. RenderTextField for cursor/selection positioning)
        // get real metrics instead of the fallback estimate.
        PaintContext ctx(viewport_width, viewport_height);
        // Backend and DPR are already set from layoutPass, but we set them again
        // in case layoutPass was skipped.
        RenderObject::setActiveBackend(draw_backend_.get());
        RenderObject::setActiveDevicePixelRatio(device_pixel_ratio_);
        const Offset paint_origin{view_insets_.left, view_insets_.top};
        RenderObject::setActivePaintOriginOffset(paint_origin);
        root_->paint(ctx, paint_origin);
        // Note: We don't clear the backend here because it's needed for text
        // measurement during hit testing (e.g., TextField cursor positioning).
        // ~Renderer() and setDrawBackend() clear it.

        // Debug overlays below position themselves using plain arithmetic
        // against the viewport size (e.g. "bottom-left corner"), so — unlike
        // the widget tree above, which only ever consumes paint_origin plus
        // its own already-logical layout results — they need genuinely
        // logical dimensions here, matching layoutPass()'s identical
        // conversion. viewport_width/height are physical pixels (the
        // caller passes drawableSize/physical_width straight through on
        // every platform); using them unconverted put the overlay several
        // times its own height below the visible logical area — invisible
        // once the dpr-scale transform pushed it further off-screen still.
        const float logical_viewport_width  = viewport_width  / device_pixel_ratio_;
        const float logical_viewport_height = viewport_height / device_pixel_ratio_;

        if (DebugFlags::showPerformanceOverlay)
            paintPerformanceOverlay(ctx, logical_viewport_width, logical_viewport_height);

        if (DebugFlags::showDebugBanner)
        {
            constexpr float kBannerH  = 24.0f;
            constexpr float kBannerW  = 96.0f;
            const float     bx        = logical_viewport_width - kBannerW;

            ctx.canvas().drawRect(
                Rect::fromLTWH(bx, 0.0f, kBannerW, kBannerH),
                Paint::filled(Color::fromRGBA(0.85f, 0.08f, 0.08f, 0.90f)));

            TextStyle debug_style{Color::white(), 11.0f, {}};
            ctx.canvas().drawText(
                TextSpan{"DEBUG", debug_style},
                Offset{bx + 18.0f, 6.0f});
        }

        if (DebugFlags::paintPointersEnabled)
        {
            if (auto* pd = PointerDispatcher::activeDispatcher())
            {
                const auto& positions = pd->recentPointerPositions();
                for (const auto& pos : positions)
                {
                    const float radius = 6.0f;
                    ctx.canvas().drawCircle(
                        Offset{pos.x, pos.y}, radius,
                        Paint::filled(Color::fromRGBA(0.90f, 0.20f, 0.20f, 0.60f)));
                }
            }
        }

        return ctx.commands();
    }

    void Renderer::flushDrawList(
        const DrawList&                                    commands,
        std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe,
        std::shared_ptr<campello_gpu::TextureView>         target_view,
        float viewport_width,
        float viewport_height,
        float dpr,
        bool  backdrop_pass)
    {
        if (!draw_backend_) return;

        // Notify the backend that a new render pass is starting so it can
        // reset any GPU state caches (e.g. scissor) that beginRenderPass()
        // invalidated. Called once per flushDrawList() invocation, which
        // corresponds to one beginRenderPass() call at the enclosing level.
        draw_backend_->onBeginFlush();

        // Seed the transform with the DPR scale so all logical draw-command
        // coordinates are converted to physical pixels before the Metal
        // shaders divide by the physical viewport to produce NDC. `dpr` is
        // read from the caller's FramePackage, not the device_pixel_ratio_
        // member — this may run on the raster thread while the UI thread
        // has already moved on to building the next frame.
        Matrix4 current_transform = Matrix4::identity();
        current_transform.data[0] = dpr;
        current_transform.data[5] = dpr;
        Rect                 current_clip      = Rect::fromLTWH(0, 0, viewport_width, viewport_height);
        std::vector<Matrix4> transform_stack;
        std::vector<Rect>    clip_stack;

        // ShaderMask accumulation state.
        bool                  in_shader_mask  = false;
        DrawList              shader_mask_cmds;
        DrawShaderMaskBeginCmd shader_mask_info{Rect{}, LinearGradient{}};

        // SaveLayer accumulation state.
        bool                  in_save_layer  = false;
        int                   save_layer_depth  = 0;  // layers opened inside it, not yet closed
        int                   shader_mask_depth = 0;  // the same for shader masks
        DrawList              save_layer_cmds;
        SaveLayerCmd          save_layer_info{Rect{}, Paint{}};
        const void*           save_layer_key = nullptr;
        const void*           shader_mask_key = nullptr;
        const void*           clip_shape_key  = nullptr;

        // ClipRRect/ClipOval accumulation state. Unlike ShaderMask, clip
        // pushes share a single generic PopClipRectCmd with plain
        // PushClipRectCmd, so the matching pop is found by tracking the
        // nesting depth of every clip push/pop encountered while
        // accumulating (rather than a dedicated end command).
        bool     in_clip_shape    = false;
        int      clip_shape_depth = 0;
        DrawList clip_shape_cmds;
        Rect     clip_shape_bounds;
        float    clip_shape_corner_r = 0.0f;
        bool     clip_shape_is_oval  = false;

        // DrawSurface incremental-update accumulation state.
        bool                       in_surface_update = false;
        DrawList                   surface_update_cmds;
        DrawSurfaceUpdateBeginCmd  surface_update_info{};

        // BackdropFilter child-skip counter (can nest theoretically).
        int backdrop_skip_depth = 0;

        // Stack of active CacheReplayBeginCmd/EndCmd regions — see
        // CacheReplayBeginCmd's doc comment and clip_shape_gpu_cache_'s.
        // Elements are (region_id, incarnation_id, next bracket index to
        // assign). A fresh stack local to this flushDrawList() call
        // correctly handles nested replay regions: the recursive
        // flushDrawList() calls inside applyClipShape()/applyShaderMask()
        // (for the offscreen child-content pass) each get their own local
        // stack, so a CacheReplayBeginCmd/EndCmd pair nested inside an
        // accumulating clip-shape/shader-mask bracket's child_cmds —
        // preserved verbatim by the accumulation branches below, which
        // never special-case these markers — is only ever interpreted by
        // the recursive call that actually re-walks that nested content.
        std::vector<std::tuple<const void*, uint64_t, size_t>> replay_region_stack;

        // Per-draw-command-type timing breakdown (diagnostic only — see
        // DebugFlags::printRasterSubPhaseTimings doc comment).
        const bool print_breakdown = !backdrop_pass && !preparing_offscreen_ && DebugFlags::printRasterSubPhaseTimings;
        // prepareOffscreen()'s walk: only the offscreen work of the commands
        // at this level runs; nothing is drawn on a target, and the
        // accumulated regions below (masks, layers, clip shapes, surfaces)
        // are left to the main pass.
        const bool preparing = preparing_offscreen_;
        struct TypeStats { int count = 0; float ms = 0.0f; };
        TypeStats rect_stats, text_stats, image_stats, circle_stats, oval_stats, rrect_stats, line_stats;
        TypeStats backdrop_stats; // BackdropFilter's main-pass composite draw — previously untimed.
        // applyClipShape/applyShaderMask/applyBoxShadow run their own
        // offscreen render passes and were previously entirely outside
        // timeDraw()'s accounting, leaving a large unexplained gap between
        // the itemized categories above and the reported main-flush total.
        TypeStats clip_shape_stats, shader_mask_stats, shadow_stats;
        auto timeDraw = [&](TypeStats& stats, auto&& fn)
        {
            if (!print_breakdown) { fn(); return; }
            const auto t0 = std::chrono::steady_clock::now();
            fn();
            stats.ms += std::chrono::duration<float, std::milli>(
                std::chrono::steady_clock::now() - t0).count();
            ++stats.count;
        };

        for (const auto& original : commands)
        {
            // A turned, skewed or mirrored shape: drawn as its path.
            const std::optional<DrawCommand> as_path = shapeAsPath(original, current_transform);
            const DrawCommand& cmd = as_path ? *as_path : original;
            std::visit([&](auto&& c)
            {
                using T = std::decay_t<decltype(c)>;

                // ── ShaderMask child accumulation ────────────────────────
                if (in_shader_mask)
                {
                    // A mask inside it is one of its children: its end isn't this one's.
                    if constexpr (std::is_same_v<T, DrawShaderMaskBeginCmd>)
                    {
                        ++shader_mask_depth;
                        shader_mask_cmds.push_back(c);
                    }
                    else if constexpr (std::is_same_v<T, DrawShaderMaskEndCmd>)
                    {
                        if (shader_mask_depth > 0)
                        {
                            --shader_mask_depth;
                            shader_mask_cmds.push_back(c);
                            return;
                        }
                        in_shader_mask = false;
                        const void* rid  = nullptr;
                        uint64_t    rinc = 0;
                        size_t      ridx = 0;
                        if (!replay_region_stack.empty())
                        {
                            auto& top = replay_region_stack.back();
                            rid  = std::get<0>(top);
                            rinc = std::get<1>(top);
                            ridx = std::get<2>(top)++;
                        }
                        timeDraw(shader_mask_stats, [&] {
                            applyShaderMask(shader_mask_info, shader_mask_cmds,
                                            rpe, target_view, viewport_width, viewport_height, dpr,
                                            current_transform, current_clip, rid, rinc, ridx,
                                            shader_mask_key);
                        });
                        shader_mask_cmds.clear();
                    }
                    else
                    {
                        // Accumulate all commands (including nested begin/end).
                        shader_mask_cmds.push_back(c);
                    }
                    return;
                }

                // ── SaveLayer child accumulation ─────────────────────────
                if (in_save_layer)
                {
                    // A layer inside it (a mask, say) is one of its children:
                    // its end isn't this one's.
                    if constexpr (std::is_same_v<T, SaveLayerCmd>)
                    {
                        ++save_layer_depth;
                        save_layer_cmds.push_back(c);
                    }
                    else if constexpr (std::is_same_v<T, SaveLayerEndCmd>)
                    {
                        if (save_layer_depth > 0)
                        {
                            --save_layer_depth;
                            save_layer_cmds.push_back(c);
                            return;
                        }
                        in_save_layer = false;
                        const void* rid  = nullptr;
                        uint64_t    rinc = 0;
                        size_t      ridx = 0;
                        if (!replay_region_stack.empty())
                        {
                            auto& top = replay_region_stack.back();
                            rid  = std::get<0>(top);
                            rinc = std::get<1>(top);
                            ridx = std::get<2>(top)++;
                        }
                        applySaveLayer(save_layer_info, save_layer_cmds,
                                       rpe, target_view, viewport_width, viewport_height, dpr,
                                       current_transform, current_clip, rid, rinc, ridx, save_layer_key);
                        save_layer_cmds.clear();
                    }
                    else
                    {
                        save_layer_cmds.push_back(c);
                    }
                    return;
                }

                // ── ClipRRect/ClipOval child accumulation ────────────────
                if (in_clip_shape)
                {
                    if constexpr (std::is_same_v<T, PushClipRectCmd>   ||
                                  std::is_same_v<T, PushClipRRectCmd>  ||
                                  std::is_same_v<T, PushClipOvalCmd>   ||
                                  std::is_same_v<T, PushClipPathCmd>)
                    {
                        ++clip_shape_depth;
                        clip_shape_cmds.push_back(c);
                    }
                    else if constexpr (std::is_same_v<T, PopClipRectCmd>)
                    {
                        --clip_shape_depth;
                        if (clip_shape_depth == 0)
                        {
                            in_clip_shape = false;
                            const void* rid  = nullptr;
                            uint64_t    rinc = 0;
                            size_t      ridx = 0;
                            if (!replay_region_stack.empty())
                            {
                                auto& top = replay_region_stack.back();
                                rid  = std::get<0>(top);
                                rinc = std::get<1>(top);
                                ridx = std::get<2>(top)++;
                            }
                            timeDraw(clip_shape_stats, [&] {
                                applyClipShape(clip_shape_bounds, clip_shape_corner_r,
                                               clip_shape_is_oval, clip_shape_cmds,
                                               rpe, target_view, viewport_width, viewport_height, dpr,
                                               current_transform, current_clip, rid, rinc, ridx,
                                               clip_shape_key);
                            });
                            clip_shape_cmds.clear();
                        }
                        else
                        {
                            clip_shape_cmds.push_back(c);
                        }
                    }
                    else
                    {
                        clip_shape_cmds.push_back(c);
                    }
                    return;
                }

                // ── DrawSurface incremental-update accumulation ──────────
                if (in_surface_update)
                {
                    if constexpr (std::is_same_v<T, DrawSurfaceUpdateEndCmd>)
                    {
                        in_surface_update = false;
                        if (!preparing)
                            applyDrawSurfaceUpdate(surface_update_info, surface_update_cmds,
                                                   rpe, target_view, viewport_width, viewport_height, dpr);
                        surface_update_cmds.clear();
                    }
                    else
                    {
                        surface_update_cmds.push_back(c);
                    }
                    return;
                }

                // ── BackdropFilter child skipping (backdrop-capture pass) ─
                if (backdrop_pass)
                {
                    if constexpr (std::is_same_v<T, DrawBackdropFilterBeginCmd>)
                    {
                        ++backdrop_skip_depth;
                        return;
                    }
                    if constexpr (std::is_same_v<T, DrawBackdropFilterEndCmd>)
                    {
                        if (backdrop_skip_depth > 0) --backdrop_skip_depth;
                        return;
                    }
                    if (backdrop_skip_depth > 0) return; // skip children
                }

                // ── Main dispatch ────────────────────────────────────────
                // Shared by every Paint::mask_blur_sigma branch below --
                // same replay_region_stack -> (region_id, incarnation_id,
                // bracket_index++) computation the other offscreen-capture
                // commands each already do inline (see e.g. DrawShadowCmd
                // below) -- factored out here since it would otherwise
                // repeat 4 times in this one dispatch block.
                auto currentReplayKey = [&]() -> std::tuple<const void*, uint64_t, size_t>
                {
                    if (replay_region_stack.empty()) return {nullptr, uint64_t{0}, size_t{0}};
                    auto& top = replay_region_stack.back();
                    return {std::get<0>(top), std::get<1>(top), std::get<2>(top)++};
                };

                // Paint::mask_blur_sigma on any shape: draw it blurred
                // through applyMaskFilterBlur() (its local `bounds` must
                // cover everything it draws, stroke included), else as is.
                using DrawFn = std::function<void(const Matrix4&, const Rect&, GPU::RenderPassEncoder&)>;
                // `&cmd` keys the texture prepareOffscreen() made for this
                // command (the same address in both walks of the frame's list).
                auto blurredOr = [&](TypeStats& stats, const Paint& paint, const Rect& bounds, const DrawFn& draw)
                {
                    if (paint.mask_blur_sigma.has_value() && *paint.mask_blur_sigma > 0.0f)
                    {
                        auto [rid, rinc, ridx] = currentReplayKey();
                        timeDraw(stats, [&] {
                            applyMaskFilterBlur(bounds, *paint.mask_blur_sigma, draw,
                                rpe, target_view, viewport_width, viewport_height, dpr,
                                current_transform, current_clip, rid, rinc, ridx, &cmd);
                        });
                    }
                    else if (!preparing)
                    {
                        timeDraw(stats, [&] { draw(current_transform, current_clip, *rpe); });
                    }
                };

                // Draws that have no offscreen work: nothing to prepare.
                if constexpr (std::is_same_v<T, DrawImageCmd> || std::is_same_v<T, DrawTintedImageCmd> ||
                              std::is_same_v<T, DrawVerticesCmd> || std::is_same_v<T, DrawBackdropFilterBeginCmd>)
                {
                    if (preparing) return;
                }

                if constexpr (std::is_same_v<T, DrawRectCmd>)
                {
                    blurredOr(rect_stats, c.paint, outsetForStroke(c.rect, c.paint, 1.4143f),
                        [&](const Matrix4& t, const Rect& cl, GPU::RenderPassEncoder& enc) {
                            draw_backend_->drawRect(c, t, cl, enc);
                        });
                }
                else if constexpr (std::is_same_v<T, DrawTextCmd>)
                {
                    if (c.blur_sigma > 0.0f)
                    {
                        // A text shadow (TextStyle::shadows, see Canvas::drawText).
                        const TextMetrics m = TextSystem::instance().measure(c.span);
                        // Glyphs can overhang their advance box a little.
                        const float slack = c.span.style.font_size * 0.25f + 1.0f;
                        const Rect bounds = Rect::fromLTWH(c.origin.x - slack, c.origin.y - slack,
                                                           m.width + 2.0f * slack, m.height() + 2.0f * slack);
                        auto [rid, rinc, ridx] = currentReplayKey();
                        timeDraw(text_stats, [&] {
                            applyMaskFilterBlur(bounds, c.blur_sigma,
                                [&](const Matrix4& t, const Rect& cl, GPU::RenderPassEncoder& enc) {
                                    drawCachedText(c, t, cl, enc);
                                },
                                rpe, target_view, viewport_width, viewport_height, dpr,
                                current_transform, current_clip, rid, rinc, ridx, &cmd);
                        });
                    }
                    else if (!preparing)
                    {
                        timeDraw(text_stats, [&] { drawCachedText(c, current_transform, current_clip, *rpe); });
                    }
                }
                else if constexpr (std::is_same_v<T, DrawImageCmd>)
                {
                    if (!c.texture && c.pixels)
                    {
                        // A device-free image: this renderer's texture of it.
                        DrawImageCmd resolved = c;
                        resolved.texture = pixelTexture(c.pixels);
                        if (resolved.texture)
                            timeDraw(image_stats, [&] { draw_backend_->drawImage(resolved, current_transform, current_clip, *rpe); });
                    }
                    else
                    {
                        timeDraw(image_stats, [&] { draw_backend_->drawImage(c, current_transform, current_clip, *rpe); });
                    }
                }
                else if constexpr (std::is_same_v<T, DrawTintedImageCmd>)
                {
                    timeDraw(image_stats, [&] { draw_backend_->drawTintedImage(c, current_transform, current_clip, *rpe); });
                }
                else if constexpr (std::is_same_v<T, DrawCircleCmd>)
                {
                    const Rect bounds{c.center.x - c.radius, c.center.y - c.radius, c.radius * 2.0f, c.radius * 2.0f};
                    blurredOr(circle_stats, c.paint, outsetForStroke(bounds, c.paint, 1.0f),
                        [&](const Matrix4& t, const Rect& cl, GPU::RenderPassEncoder& enc) {
                            draw_backend_->drawCircle(c, t, cl, enc);
                        });
                }
                else if constexpr (std::is_same_v<T, DrawOvalCmd>)
                {
                    blurredOr(oval_stats, c.paint, outsetForStroke(c.rect, c.paint, 1.0f),
                        [&](const Matrix4& t, const Rect& cl, GPU::RenderPassEncoder& enc) {
                            draw_backend_->drawOval(c, t, cl, enc);
                        });
                }
                else if constexpr (std::is_same_v<T, DrawRRectCmd>)
                {
                    blurredOr(rrect_stats, c.paint, outsetForStroke(c.rrect.rect, c.paint, 1.4143f),
                        [&](const Matrix4& t, const Rect& cl, GPU::RenderPassEncoder& enc) {
                            draw_backend_->drawRRect(c, t, cl, enc);
                        });
                }
                else if constexpr (std::is_same_v<T, DrawLineCmd>)
                {
                    // Lines are always stroked; a square cap reaches a corner's diagonal.
                    const Rect span = Rect::fromLTRB(std::min(c.p1.x, c.p2.x), std::min(c.p1.y, c.p2.y),
                                                     std::max(c.p1.x, c.p2.x), std::max(c.p1.y, c.p2.y));
                    blurredOr(line_stats, c.paint, outsetBy(span, c.paint.stroke_width * 0.5f * 1.4143f),
                        [&](const Matrix4& t, const Rect& cl, GPU::RenderPassEncoder& enc) {
                            draw_backend_->drawLine(c, t, cl, enc);
                        });
                }
                else if constexpr (std::is_same_v<T, DrawPointsCmd>)
                {
                    if (c.points.empty()) return;
                    float l = c.points[0].x, t0 = c.points[0].y, r = l, b = t0;
                    for (const auto& pt : c.points)
                    {
                        l = std::min(l, pt.x); r = std::max(r, pt.x);
                        t0 = std::min(t0, pt.y); b = std::max(b, pt.y);
                    }
                    blurredOr(line_stats, c.paint,
                        outsetBy(Rect::fromLTRB(l, t0, r, b), c.paint.stroke_width * 0.5f * 1.4143f + 1.0f),
                        [&](const Matrix4& t, const Rect& cl, GPU::RenderPassEncoder& enc) {
                            draw_backend_->drawPoints(c, t, cl, enc);
                        });
                }
                else if constexpr (std::is_same_v<T, DrawArcCmd>)
                {
                    blurredOr(circle_stats, c.paint, outsetForStroke(c.rect, c.paint, 1.4143f),
                        [&](const Matrix4& t, const Rect& cl, GPU::RenderPassEncoder& enc) {
                            draw_backend_->drawArc(c, t, cl, enc);
                        });
                }
                else if constexpr (std::is_same_v<T, DrawPathCmd>)
                {
                    const bool blurred = c.paint.mask_blur_sigma.has_value() && *c.paint.mask_blur_sigma > 0.0f;
                    // fillType only matters when contours can interact --
                    // see applyPathFillWinding()'s doc comment. A single
                    // contour renders identically either way, so leave the
                    // common case on the existing fast path untouched.
                    bool routed_through_fill_winding = false;
                    if (c.paint.style == PaintStyle::fill)
                    {
                        auto contours_tv = buildPathContours(c.path);
                        if (contours_tv.size() > 1)
                        {
                            std::vector<std::vector<Offset>> contours;
                            contours.reserve(contours_tv.size());
                            for (const auto& contour : contours_tv)
                            {
                                std::vector<Offset> pts;
                                pts.reserve(contour.size());
                                for (const auto& v : contour) pts.push_back({v.x, v.y});
                                contours.push_back(std::move(pts));
                            }
                            auto [rid, rinc, ridx] = currentReplayKey();
                            if (preparing)
                            {
                                // Not prepared yet: the main pass makes it.
                            }
                            else if (blurred)
                            {
                                timeDraw(circle_stats, [&] {
                                    applyBlurredPathFill(contours, c, rpe, target_view, viewport_width,
                                        viewport_height, dpr, current_transform, current_clip, rid, rinc, ridx);
                                });
                            }
                            else
                            {
                                timeDraw(circle_stats, [&] {
                                    applyPathFillWinding(contours, c.path.fillType(), c.paint.color,
                                        rpe, target_view, viewport_width, viewport_height, dpr,
                                        current_transform, current_clip, c, rid, rinc, ridx);
                                });
                            }
                            routed_through_fill_winding = true;
                        }
                    }
                    if (!routed_through_fill_winding)
                    {
                        // A miter join can reach miter_limit half-widths out.
                        const float miter = c.paint.stroke_join == StrokeJoin::miter
                            ? std::max(1.4143f, c.paint.stroke_miter_limit) : 1.4143f;
                        blurredOr(circle_stats, c.paint, outsetForStroke(c.path.getBounds(), c.paint, miter),
                            [&](const Matrix4& t, const Rect& cl, GPU::RenderPassEncoder& enc) {
                                draw_backend_->drawPath(c, t, cl, enc);
                            });
                    }
                }
                else if constexpr (std::is_same_v<T, DrawVerticesCmd>)
                {
                    timeDraw(circle_stats, [&] { draw_backend_->drawVertices(c, current_transform, current_clip, *rpe); });
                }
                else if constexpr (std::is_same_v<T, PushTransformCmd>)
                {
                    transform_stack.push_back(current_transform);
                    current_transform = current_transform * c.transform;
                }
                else if constexpr (std::is_same_v<T, PopTransformCmd>)
                {
                    if (!transform_stack.empty())
                    {
                        current_transform = transform_stack.back();
                        transform_stack.pop_back();
                    }
                }
                else if constexpr (std::is_same_v<T, PushClipRectCmd>)
                {
                    clip_stack.push_back(current_clip);
                    current_clip = c.rect;
                }
                else if constexpr (std::is_same_v<T, PushClipPathCmd>)
                {
                    // No general path-shaped clip yet — fall back to the
                    // path's bounding box (better than no clip at all).
                    clip_stack.push_back(current_clip);
                    current_clip = current_clip.intersection(c.path.getBounds());
                }
                else if constexpr (std::is_same_v<T, PushClipRRectCmd> ||
                                    std::is_same_v<T, PushClipOvalCmd>)
                {
                    // Begin accumulating this clip scope's commands so they
                    // can be rendered offscreen and composited through an
                    // SDF rounded-rect/ellipse mask — see applyClipShape().
                    in_clip_shape    = true;
                    clip_shape_key   = &cmd;  // keys its prepared texture
                    clip_shape_depth = 1;
                    clip_shape_cmds.clear();
                    if constexpr (std::is_same_v<T, PushClipRRectCmd>)
                    {
                        clip_shape_bounds   = c.rrect.rect;
                        clip_shape_corner_r = c.rrect.radius_x;
                        clip_shape_is_oval  = false;
                    }
                    else
                    {
                        clip_shape_bounds   = c.rect;
                        clip_shape_corner_r = 0.0f;
                        clip_shape_is_oval  = true;
                    }
                }
                else if constexpr (std::is_same_v<T, PopClipRectCmd>)
                {
                    if (!clip_stack.empty())
                    {
                        current_clip = clip_stack.back();
                        clip_stack.pop_back();
                    }
                }
                else if constexpr (std::is_same_v<T, DrawBackdropFilterBeginCmd>)
                {
                    // Main pass: draw the pre-blurred backdrop region.
                    if (!backdrop_pass && blurred_backdrop_tex_)
                    {
                        timeDraw(backdrop_stats, [&] {
                            draw_backend_->drawBackdropFilter(
                                c, blurred_backdrop_tex_,
                                current_transform, current_clip, *rpe);
                        });
                    }
                    // Children that follow will render on top of the blur.
                }
                else if constexpr (std::is_same_v<T, DrawBackdropFilterEndCmd>)
                {
                    // No-op in the main pass.
                }
                else if constexpr (std::is_same_v<T, DrawShaderMaskBeginCmd>)
                {
                    in_shader_mask  = true;
                    shader_mask_info = c;
                    shader_mask_key  = &cmd;  // keys its prepared texture
                }
                else if constexpr (std::is_same_v<T, DrawShaderMaskEndCmd>)
                {
                    // Mismatched end — ignore.
                }
                else if constexpr (std::is_same_v<T, SaveLayerCmd>)
                {
                    in_save_layer  = true;
                    save_layer_info = c;
                    save_layer_key  = &cmd;  // keys its prepared texture
                }
                else if constexpr (std::is_same_v<T, SaveLayerEndCmd>)
                {
                    // Mismatched end — ignore.
                }
                else if constexpr (std::is_same_v<T, DrawSurfaceUpdateBeginCmd>)
                {
                    in_surface_update  = true;
                    surface_update_info = c;
                }
                else if constexpr (std::is_same_v<T, DrawSurfaceUpdateEndCmd>)
                {
                    // Mismatched end — ignore.
                }
                else if constexpr (std::is_same_v<T, CacheReplayBeginCmd>)
                {
                    replay_region_stack.push_back({c.region_id, c.incarnation_id, size_t{0}});
                }
                else if constexpr (std::is_same_v<T, CacheReplayEndCmd>)
                {
                    if (!replay_region_stack.empty())
                        replay_region_stack.pop_back();
                }
                else if constexpr (std::is_same_v<T, DrawShadowCmd>)
                {
                    const void* rid  = nullptr;
                    uint64_t    rinc = 0;
                    size_t      ridx = 0;
                    if (!replay_region_stack.empty())
                    {
                        auto& top = replay_region_stack.back();
                        rid  = std::get<0>(top);
                        rinc = std::get<1>(top);
                        ridx = std::get<2>(top)++;
                    }
                    timeDraw(shadow_stats, [&] {
                        applyBoxShadow(c, rpe, target_view, viewport_width, viewport_height,
                                       dpr, current_transform, current_clip, rid, rinc, ridx, &cmd);
                    });
                }

                // DrawPathCmd is dispatched above; any unhandled command
                // types silently fall through.

            }, cmd);
        }

        if (print_breakdown)
        {
            auto printType = [](const char* label, const TypeStats& s)
            {
                if (s.count == 0) return;
                std::fprintf(stderr, "    %-8s n=%-5d total=%6.3f ms  avg=%6.4f ms\n",
                    label, s.count, s.ms, s.ms / s.count);
            };
            std::fprintf(stderr, "  [flush breakdown]\n");
            printType("rect",   rect_stats);
            printType("text",   text_stats);
            printType("image",  image_stats);
            printType("circle", circle_stats);
            printType("oval",   oval_stats);
            printType("rrect",  rrect_stats);
            printType("line",   line_stats);
            printType("backdrop", backdrop_stats);
            printType("clipshape", clip_shape_stats);
            printType("shadermask", shader_mask_stats);
            printType("shadow", shadow_stats);
        }
    }

    void Renderer::applyShaderMask(
        const DrawShaderMaskBeginCmd&                      cmd,
        const DrawList&                                    child_cmds,
        std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe,
        std::shared_ptr<campello_gpu::TextureView>         target_view,
        float viewport_width,
        float viewport_height,
        float dpr,
        const Matrix4& transform,
        const Rect&    clip,
        const void*    replay_region_id,
        uint64_t       replay_incarnation_id,
        size_t         replay_bracket_index,
        const void*    command_key)
    {
        if (!draw_backend_ || !frame_encoder_ || child_cmds.empty()) return;

        // Made by the prepare walk: only the composite is left.
        if (!preparing_offscreen_ && command_key && rpe)
        {
            auto it = prepared_offscreen_.find(command_key);
            if (it != prepared_offscreen_.end())
            {
                if (auto* fs = std::get_if<std::shared_ptr<FragmentShader>>(&cmd.shader); fs && *fs)
                    compositeFragmentShaderMask(cmd, *fs, it->second.texture, rpe, target_view,
                                                dpr, transform, clip);
                else
                    draw_backend_->drawShaderMaskComposite(it->second.texture, cmd, transform, clip, *rpe);
                return;
            }
        }
        // The prepare walk draws the children now and keeps them for the
        // pass they're composited into (see applySaveLayer()).
        if (preparing_offscreen_ && !command_key) return;
        const bool preparing = preparing_offscreen_;

        // Cache-hit path: this exact bracket was already composited on a
        // previous frame this same replay region was seen, and the region
        // being replayed at all guarantees its content is byte-for-byte
        // unchanged — see shader_mask_gpu_cache_'s doc comment. Reuse the
        // cached texture directly, skipping the capture-and-composite work
        // below entirely.
        const std::tuple<const void*, uint64_t, size_t> cache_key{
            replay_region_id, replay_incarnation_id, replay_bracket_index};
        if (replay_region_id != nullptr)
        {
            auto it = shader_mask_gpu_cache_.find(cache_key);
            if (it != shader_mask_gpu_cache_.end())
            {
                it->second.last_used_frame = frame_counter_;
                if (preparing) return;  // the main pass composites it from the cache
                if (auto* fs = std::get_if<std::shared_ptr<FragmentShader>>(&cmd.shader); fs && *fs)
                    compositeFragmentShaderMask(cmd, *fs, it->second.texture, rpe, target_view,
                                                dpr, transform, clip);
                else
                    draw_backend_->drawShaderMaskComposite(
                        it->second.texture, it->second.cmd, transform, clip, *rpe);
                return;
            }
        }

        // Offscreen texture must be in physical pixels so that the DPR-scaled
        // draw commands (from flushDrawList's initial DPR transform) fill it correctly.
        const uint32_t tw = static_cast<uint32_t>(std::ceil(cmd.bounds.width  * dpr));
        const uint32_t th = static_cast<uint32_t>(std::ceil(cmd.bounds.height * dpr));
        if (tw == 0 || th == 0) return;

        // See applyClipShape()'s identical comment: a texture that will be
        // stashed in shader_mask_gpu_cache_ for future identity-replay
        // reuse must not come from the backend's size-keyed rotating pool.
        auto child_tex = (replay_region_id != nullptr)
            ? draw_backend_->createDedicatedOffscreenTexture(tw, th)
            : draw_backend_->createOffscreenTexture(tw, th);
        if (!child_tex) return;

        // End the current main render pass.
        if (!preparing) rpe->end();

        // Translate child commands so they paint at (0,0) in the offscreen
        // tex — see translateChildCommands()'s doc for why this can't be
        // a bare PushTransformCmd wrap.
        DrawList translated = translateChildCommands(child_cmds, cmd.bounds.x, cmd.bounds.y);
        // Render the ShaderMask's children into child_tex.
        const bool child_rpe = drawChildrenOffscreen(child_tex, translated, tw, th, dpr,
                                                     viewport_width, viewport_height);

        // Restart whatever render pass was active before this composite.
        if (!preparing) rpe = restartRenderPass(target_view);

        // Composite child_tex × shader mask → main pass.
        // Pass the DPR transform so the compositor places the result in physical pixels.
        if (child_rpe)
        {
            if (preparing) addPrepared(command_key, PreparedOffscreen{child_tex, cmd.bounds});
            else if (auto* fs = std::get_if<std::shared_ptr<FragmentShader>>(&cmd.shader); fs && *fs)
                compositeFragmentShaderMask(cmd, *fs, child_tex, rpe, target_view,
                                            dpr, transform, clip);
            else
                draw_backend_->drawShaderMaskComposite(
                    child_tex, cmd, transform, clip, *rpe);

            // Populate the cache so a *future* identity-replay of this same
            // region can reuse this composite instead of recapturing it —
            // see shader_mask_gpu_cache_'s doc comment. Only meaningful
            // when we're actually inside a replay region: outside one,
            // region_id is nullptr and there is no stable key to store
            // under (a fresh, non-replayed record has no guarantee its
            // bracket sequence will repeat next frame the way a replay's
            // does).
            if (replay_region_id != nullptr)
            {
                ShaderMaskGpuCacheEntry entry;
                entry.texture         = child_tex;
                entry.cmd             = cmd;
                entry.last_used_frame = frame_counter_;
                shader_mask_gpu_cache_[cache_key] = std::move(entry);
            }
        }
    }

    void Renderer::applyClipShape(
        const Rect&                                        bounds,
        float                                               corner_radius,
        bool                                                is_oval,
        const DrawList&                                    child_cmds,
        std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe,
        std::shared_ptr<campello_gpu::TextureView>         target_view,
        float viewport_width,
        float viewport_height,
        float dpr,
        const Matrix4& transform,
        const Rect&    clip,
        const void*    replay_region_id,
        uint64_t       replay_incarnation_id,
        size_t         replay_bracket_index,
        const void*    command_key)
    {
        if (!draw_backend_ || !frame_encoder_ || child_cmds.empty()) return;

        // Made by the prepare walk: only the composite is left.
        if (!preparing_offscreen_ && command_key && rpe)
        {
            auto it = prepared_offscreen_.find(command_key);
            if (it != prepared_offscreen_.end())
            {
                draw_backend_->drawClipShapeComposite(
                    it->second.texture, bounds, corner_radius, is_oval, transform, clip, *rpe);
                return;
            }
        }
        if (preparing_offscreen_ && !command_key) return;
        const bool preparing = preparing_offscreen_;

        // Cache-hit path — see applyShaderMask()'s identical comment and
        // clip_shape_gpu_cache_'s doc comment.
        const std::tuple<const void*, uint64_t, size_t> cache_key{
            replay_region_id, replay_incarnation_id, replay_bracket_index};
        if (replay_region_id != nullptr)
        {
            auto it = clip_shape_gpu_cache_.find(cache_key);
            if (it != clip_shape_gpu_cache_.end())
            {
                it->second.last_used_frame = frame_counter_;
                if (preparing) return;  // the main pass composites it from the cache
                draw_backend_->drawClipShapeComposite(
                    it->second.texture, it->second.bounds, it->second.corner_radius,
                    it->second.is_oval, transform, clip, *rpe);
                return;
            }
        }

        // A NaN/Infinite bounds (seen in practice from a degenerate layout
        // upstream — e.g. a GridView row computed against a transient
        // zero/negative viewport extent) must not reach createOffscreenTexture():
        // casting an infinite or NaN float to uint32_t is undefined behavior,
        // and the resulting garbage width/height corrupts the D3D12 debug
        // layer's descriptor tracking (CreateRenderTargetView raising
        // D3D12SDKLayers!ReportCorruption) rather than failing gracefully.
        if (!std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
            bounds.width <= 0.0f || bounds.height <= 0.0f)
            return;

        const uint32_t tw = static_cast<uint32_t>(std::ceil(bounds.width  * dpr));
        const uint32_t th = static_cast<uint32_t>(std::ceil(bounds.height * dpr));
        if (tw == 0 || th == 0) return;

        // A texture that's about to be stashed in clip_shape_gpu_cache_ for
        // future identity-replay reuse must not come from the backend's
        // size-keyed rotating pool (createOffscreenTexture()) — see
        // IDrawBackend::createDedicatedOffscreenTexture()'s doc comment.
        // Content that WON'T be cached (replay_region_id == nullptr, i.e.
        // this is a fresh, non-replayed record) keeps using the pool, which
        // is exactly the case it's designed for.
        auto child_tex = (replay_region_id != nullptr)
            ? draw_backend_->createDedicatedOffscreenTexture(tw, th)
            : draw_backend_->createOffscreenTexture(tw, th);
        if (!child_tex) return;

        if (!preparing) rpe->end();

        // See translateChildCommands()'s doc for why this can't be a
        // bare PushTransformCmd wrap.
        DrawList translated = translateChildCommands(child_cmds, bounds.x, bounds.y);
        const bool child_rpe = drawChildrenOffscreen(child_tex, translated, tw, th, dpr,
                                                     viewport_width, viewport_height);

        if (!preparing) rpe = restartRenderPass(target_view);

        if (child_rpe)
        {
            if (preparing) addPrepared(command_key, PreparedOffscreen{child_tex, bounds});
            else draw_backend_->drawClipShapeComposite(
                child_tex, bounds, corner_radius, is_oval, transform, clip, *rpe);

            // Populate the cache for a future replay — see
            // applyShaderMask()'s identical comment.
            if (replay_region_id != nullptr)
            {
                ClipShapeGpuCacheEntry entry;
                entry.texture         = child_tex;
                entry.bounds          = bounds;
                entry.corner_radius   = corner_radius;
                entry.is_oval         = is_oval;
                entry.last_used_frame = frame_counter_;
                clip_shape_gpu_cache_[cache_key] = std::move(entry);
            }
        }
    }

    namespace
    {
        // The fraction of `dpr` a shape drawn with `transform` (which carries
        // the pixel ratio) covers on screen, at most 1: a shape the
        // transform shrinks needs no more pixels than it shows.
        float rasterScale(const Matrix4& transform, float dpr)
        {
            const auto& m = transform.data;
            const float on_screen = std::max(std::hypot(m[0], m[4]), std::hypot(m[1], m[5]));
            if (!std::isfinite(on_screen) || on_screen <= 0.0f || !(dpr > 0.0f)) return 1.0f;
            return std::clamp(on_screen / dpr, 1.0f / 16.0f, 1.0f);
        }
    }

    void Renderer::applyBoxShadow(
        const DrawShadowCmd&                                cmd,
        std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe,
        std::shared_ptr<campello_gpu::TextureView>         target_view,
        float viewport_width,
        float viewport_height,
        float dpr,
        const Matrix4& transform,
        const Rect&    clip,
        const void*    replay_region_id,
        uint64_t       replay_incarnation_id,
        size_t         replay_bracket_index,
        const void*    command_key)
    {
        if (!draw_backend_ || !frame_encoder_) return;
        if (!preparing_offscreen_ && drawPrepared(command_key, transform, clip, rpe)) return;

        // Cache-hit path — see applyClipShape()'s identical comment and
        // shadow_gpu_cache_'s doc comment.
        const std::tuple<const void*, uint64_t, size_t> cache_key{
            replay_region_id, replay_incarnation_id, replay_bracket_index};
        if (replay_region_id != nullptr)
        {
            auto it = shadow_gpu_cache_.find(cache_key);
            if (it != shadow_gpu_cache_.end())
            {
                it->second.last_used_frame = frame_counter_;
                if (preparing_offscreen_) return;  // the main pass draws it from the cache
                const Rect& cb = it->second.bounds;
                const float cm = it->second.margin;
                DrawImageCmd img_cmd{
                    it->second.texture,
                    Rect::fromLTWH(0.0f, 0.0f, 1.0f, 1.0f),
                    Rect::fromLTWH(cb.x - cm, cb.y - cm,
                                   cb.width + 2.0f * cm, cb.height + 2.0f * cm),
                    1.0f };
                draw_backend_->drawImage(img_cmd, transform, clip, *rpe);
                return;
            }
        }

        // The shadow is drawn analytically for a rounded rect:
        // simpleRRectShape() gives it for the common case (this is the sole
        // DrawShadowCmd producer). Falling back to the path's bounding box
        // with a square corner still draws a reasonable shadow rather than
        // none for any future non-simple-shape caller.
        RRect rr;
        if (auto simple = cmd.path.simpleRRectShape())
            rr = *simple;
        else
            rr = RRect{cmd.path.getBounds(), 0.0f};

        const Rect& bounds = rr.rect;
        if (!std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
            bounds.width <= 0.0f || bounds.height <= 0.0f)
            return;

        // cmd.elevation carries the shadow's blur_radius (see
        // RenderDecoratedBox::paintDecoration) — convert to a Gaussian sigma
        // via the same radius→sigma formula Flutter's BoxShadow.blurSigma
        // uses, so a given blur_radius produces comparably soft results.
        const float sigma  = cmd.elevation * 0.57735f + 0.5f;
        const float margin = std::min(sigma * 3.0f, 48.0f); // ~3-sigma cutoff, capped

        const float padded_w = bounds.width  + 2.0f * margin;
        const float padded_h = bounds.height + 2.0f * margin;

        // Render (fill + both blur passes) at reduced resolution for
        // softer shadows — a box shadow's blurred output is inherently
        // low-frequency content, so halving the working resolution (and
        // halving sigma to match, keeping the same blur extent relative to
        // the shadow's logical size — see the comment at the blurTexture()
        // call below) is visually indistinguishable once linearly upsampled
        // back to `bounds` at composite time, but cuts the pixel count
        // blur.frag's O(sigma) per-pixel tap loop runs over by 4x. Found
        // via a real device measurement (Galaxy Tab S7 FE, Adreno): the
        // Gaussian blur passes alone accounted for roughly half of this
        // renderer's entire per-frame GPU execution time (measured via
        // CommandBuffer::getGPUExecutionTime()) on a typical UI frame with
        // ~5 box-shadows. Small/crisp shadows (sigma below the threshold)
        // skip downsampling entirely — the softening only becomes
        // perceptually free once the blur itself is already wide enough to
        // dominate over the resolution loss.
        const float downsample    = (sigma >= 1.5f) ? 2.0f : 1.0f;
        // At most at its scale on screen: a shape the transform shrinks
        // (a show fitted to a smaller screen) is drawn and blurred at that
        // size, its sigma with it; it looks the same once composited.
        const float raster        = rasterScale(transform, dpr);
        const float effective_dpr = dpr * raster / downsample;

        const uint32_t tw = static_cast<uint32_t>(std::ceil(padded_w * effective_dpr));
        const uint32_t th = static_cast<uint32_t>(std::ceil(padded_h * effective_dpr));
        if (tw == 0 || th == 0) return;

        // Prepare walk: joins the batch, as in applyMaskFilterBlur().
        if (preparing_offscreen_ && blur_jobs_ && command_key && replay_region_id == nullptr)
        {
            Matrix4 dpr_scale = Matrix4::identity();
            dpr_scale.data[0] = effective_dpr;
            dpr_scale.data[5] = effective_dpr;
            const Rect  local_bounds = Rect::fromLTWH(margin, margin, bounds.width, bounds.height);
            const Color color        = cmd.color;
            auto draw = [this, rr, color, local_bounds](const Matrix4& t, const Rect& cl,
                                                        GPU::RenderPassEncoder& enc) {
                if (rr.radius_x > 0.0f || rr.radius_y > 0.0f)
                {
                    DrawRRectCmd c{RRect{local_bounds, rr.radius_x, rr.radius_y}, Paint::filled(color)};
                    draw_backend_->drawRRect(c, t, cl, enc);
                }
                else
                {
                    DrawRectCmd c{local_bounds, Paint::filled(color)};
                    draw_backend_->drawRect(c, t, cl, enc);
                }
            };
            blur_jobs_->push_back(BlurJob{command_key, std::move(draw), dpr_scale,
                Rect::fromLTWH(0.0f, 0.0f, padded_w, padded_h), tw, th, sigma * raster / downsample,
                Rect::fromLTWH(bounds.x - margin, bounds.y - margin, padded_w, padded_h)});
            return;
        }

        // See applyClipShape()'s identical comment: a texture that will be
        // stashed in shadow_gpu_cache_ for future identity-replay reuse
        // must not come from the backend's size-keyed rotating pool.
        auto shadow_tex = (replay_region_id != nullptr)
            ? draw_backend_->createDedicatedOffscreenTexture(tw, th)
            : draw_backend_->createOffscreenTexture(tw, th);
        if (!shadow_tex) return;

        if (!preparing_offscreen_) rpe->end();

        std::shared_ptr<campello_gpu::Texture> blurred;
        auto shadow_rpe = draw_backend_->beginOffscreenPass(shadow_tex, *frame_encoder_);
        if (shadow_rpe)
        {
            draw_backend_->setViewportSize(static_cast<float>(tw), static_cast<float>(th));

            // Fill the shape — padded by `margin` on every side so the blur
            // has room to spread without clipping against the texture edge
            // — with the shadow's own color/alpha; blurring then diffuses
            // that alpha into a soft-edged shadow.
            //
            // The offscreen texture (and this pass's viewport, set above)
            // is sized in *physical* pixels (padded_w/h * dpr), but
            // local_bounds below is logical — so the transform must carry
            // the same dpr scale flushDrawList's own current_transform
            // seeds every other draw call with, or the shape is rasterized
            // at 1/dpr its intended size in the texture's top-left corner
            // (invisible at dpr==1, but shrunk-and-shifted at dpr>1, e.g.
            // iOS's Retina displays).
            Matrix4 dpr_scale  = Matrix4::identity();
            dpr_scale.data[0]  = effective_dpr;
            dpr_scale.data[5]  = effective_dpr;
            const Rect     texture_clip = Rect::fromLTWH(0.0f, 0.0f, padded_w, padded_h);
            const Rect     local_bounds = Rect::fromLTWH(margin, margin, bounds.width, bounds.height);
            if (rr.radius_x > 0.0f || rr.radius_y > 0.0f)
            {
                DrawRRectCmd rrect_cmd{
                    RRect{local_bounds, rr.radius_x, rr.radius_y},
                    Paint::filled(cmd.color) };
                draw_backend_->drawRRect(rrect_cmd, dpr_scale, texture_clip, *shadow_rpe);
            }
            else
            {
                DrawRectCmd rect_cmd{ local_bounds, Paint::filled(cmd.color) };
                draw_backend_->drawRect(rect_cmd, dpr_scale, texture_clip, *shadow_rpe);
            }

            shadow_rpe->end();

            // Scale sigma down by the same factor the texture resolution
            // was reduced by — blur.frag's kernel is expressed in texels of
            // *this* texture, so halving the texture's texel density while
            // leaving sigma unchanged would make the blur look half as wide
            // (in logical terms) as intended. Scaling both together keeps
            // sigma-as-a-fraction-of-the-padded-region identical to the
            // non-downsampled path, so the result is the same blur, just
            // computed over fewer texels.
            const float blur_sigma = sigma * raster / downsample;
            // Drawn stretched over the padded bounds: any size will do; kept
            // when a replay cache holds it.
            BlurOptions blur_options;
            blur_options.any_size = true;
            blur_options.keep     = replay_region_id != nullptr;
            blurred = draw_backend_->blurTexture(shadow_tex, blur_sigma, blur_sigma, *frame_encoder_, blur_options);

            draw_backend_->setViewportSize(viewport_width, viewport_height);
        }

        if (preparing_offscreen_)
        {
            if (blurred && command_key)
                addPrepared(command_key, PreparedOffscreen{
                    blurred, Rect::fromLTWH(bounds.x - margin, bounds.y - margin, padded_w, padded_h)});
        }
        else
        {
            rpe = restartRenderPass(target_view);
        }

        if (blurred)
        {
            if (!preparing_offscreen_)
            {
                DrawImageCmd img_cmd{
                    blurred,
                    Rect::fromLTWH(0.0f, 0.0f, 1.0f, 1.0f),
                    Rect::fromLTWH(bounds.x - margin, bounds.y - margin, padded_w, padded_h),
                    1.0f };
                draw_backend_->drawImage(img_cmd, transform, clip, *rpe);
            }

            // Populate the cache for a future replay — see
            // applyClipShape()'s identical comment.
            if (replay_region_id != nullptr)
            {
                ShadowGpuCacheEntry entry;
                entry.texture         = blurred;
                entry.bounds          = bounds;
                entry.margin          = margin;
                entry.last_used_frame = frame_counter_;
                shadow_gpu_cache_[cache_key] = std::move(entry);
            }
        }
    }

    // The fill of a multi-contour path as triangles for renderPathFillWinding():
    // every contour ear-clipped (triangulateContour()), shifted so `bounds`'
    // top-left lands at (0,0) and scaled by dpr -- the backend draws them
    // straight into physical-pixel texture space. Empty if nothing to draw.
    static std::vector<Offset> fillTriangles(const std::vector<std::vector<Offset>>& contours, float dpr,
                                             Rect& bounds, uint32_t& tw, uint32_t& th)
    {
        float min_x =  std::numeric_limits<float>::max(), max_x = -std::numeric_limits<float>::max();
        float min_y =  std::numeric_limits<float>::max(), max_y = -std::numeric_limits<float>::max();
        for (const auto& contour : contours)
            for (const auto& p : contour)
            {
                min_x = std::min(min_x, p.x); max_x = std::max(max_x, p.x);
                min_y = std::min(min_y, p.y); max_y = std::max(max_y, p.y);
            }
        bounds = Rect::fromLTRB(min_x, min_y, max_x, max_y);
        if (!std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
            bounds.width <= 0.0f || bounds.height <= 0.0f)
            return {};
        tw = static_cast<uint32_t>(std::ceil(bounds.width  * dpr));
        th = static_cast<uint32_t>(std::ceil(bounds.height * dpr));
        if (tw == 0 || th == 0) return {};

        std::vector<Offset> triangles;
        for (const auto& contour : contours)
        {
            PathContour tess_contour;
            tess_contour.reserve(contour.size());
            for (const auto& p : contour) tess_contour.push_back({p.x, p.y});

            std::vector<PathTessVertex> tris;
            triangulateContour(tess_contour, tris);
            for (const auto& v : tris)
                triangles.push_back({(v.x - bounds.x) * dpr, (v.y - bounds.y) * dpr});
        }
        return triangles;
    }

    void Renderer::applyBlurredPathFill(
        const std::vector<std::vector<Offset>>&            contours,
        const DrawPathCmd&                                  cmd,
        std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe,
        std::shared_ptr<campello_gpu::TextureView>         target_view,
        float viewport_width,
        float viewport_height,
        float dpr,
        const Matrix4& transform,
        const Rect&    clip,
        const void*    replay_region_id,
        uint64_t       replay_incarnation_id,
        size_t         replay_bracket_index)
    {
        if (!draw_backend_ || !frame_encoder_) return;
        const float sigma = cmd.paint.mask_blur_sigma.value_or(0.0f);
        Rect bounds;
        uint32_t tw = 0, th = 0;
        const std::vector<Offset> triangles = fillTriangles(contours, dpr, bounds, tw, th);
        if (triangles.empty()) return;

        // Cached blur from an identical replay: nothing to fill first.
        const bool cached = replay_region_id != nullptr &&
            mask_blur_gpu_cache_.count({replay_region_id, replay_incarnation_id, replay_bracket_index}) > 0;

        // The fill with its holes (fill type) into a texture, then that
        // texture blurred like any shape.
        std::shared_ptr<campello_gpu::Texture> fill;
        if (!cached)
        {
            rpe->end();
            fill = draw_backend_->renderPathFillWinding(triangles, cmd.path.fillType(), cmd.paint.color, tw, th,
                                                        *frame_encoder_);
            rpe = restartRenderPass(target_view);
        }
        applyMaskFilterBlur(bounds, sigma,
            [&](const Matrix4& t, const Rect& cl, campello_gpu::RenderPassEncoder& enc) {
                if (fill)
                {
                    DrawImageCmd img_cmd{fill, Rect::fromLTWH(0.0f, 0.0f, 1.0f, 1.0f), bounds, 1.0f};
                    draw_backend_->drawImage(img_cmd, t, cl, enc);
                }
                else
                {
                    draw_backend_->drawPath(cmd, t, cl, enc);  // no stencil fill: holes are filled
                }
            },
            rpe, target_view, viewport_width, viewport_height, dpr, transform, clip,
            replay_region_id, replay_incarnation_id, replay_bracket_index);
    }

    void Renderer::applyPathFillWinding(
        const std::vector<std::vector<Offset>>&            contours,
        Path::FillType                                     fill_type,
        const Color&                                        color,
        std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe,
        std::shared_ptr<campello_gpu::TextureView>         target_view,
        float viewport_width,
        float viewport_height,
        float dpr,
        const Matrix4& transform,
        const Rect&    clip,
        const DrawPathCmd& fallback_cmd,
        const void*    replay_region_id,
        uint64_t       replay_incarnation_id,
        size_t         replay_bracket_index)
    {
        if (!draw_backend_ || !frame_encoder_) return;
        (void)viewport_width; (void)viewport_height; // unused: no restart-viewport dance needed (no GPU post-process pass)

        // Cache-hit path — see applyClipShape()'s identical comment and
        // path_fill_gpu_cache_'s doc comment. Avoids reallocating a fresh
        // stencil+color texture pair on every repaint of unchanged content
        // (e.g. every frame while a ListView ancestor scrolls) — see that
        // doc comment for why this matters beyond raw performance on at
        // least one Vulkan/Android driver.
        const std::tuple<const void*, uint64_t, size_t> cache_key{
            replay_region_id, replay_incarnation_id, replay_bracket_index};
        if (replay_region_id != nullptr)
        {
            auto it = path_fill_gpu_cache_.find(cache_key);
            if (it != path_fill_gpu_cache_.end())
            {
                it->second.last_used_frame = frame_counter_;
                const Rect& cb = it->second.bounds;
                DrawImageCmd img_cmd{
                    it->second.texture,
                    Rect::fromLTWH(0.0f, 0.0f, 1.0f, 1.0f),
                    cb, 1.0f };
                draw_backend_->drawImage(img_cmd, transform, clip, *rpe);
                return;
            }
        }

        Rect bounds;
        uint32_t tw = 0, th = 0;
        const std::vector<Offset> triangles = fillTriangles(contours, dpr, bounds, tw, th);
        if (triangles.empty()) return;

        rpe->end();
        auto tex = draw_backend_->renderPathFillWinding(triangles, fill_type, color, tw, th, *frame_encoder_);
        rpe = restartRenderPass(target_view);

        if (tex)
        {
            DrawImageCmd img_cmd{tex, Rect::fromLTWH(0.0f, 0.0f, 1.0f, 1.0f), bounds, 1.0f};
            draw_backend_->drawImage(img_cmd, transform, clip, *rpe);

            if (replay_region_id != nullptr)
            {
                ShadowGpuCacheEntry entry;
                entry.texture         = tex;
                entry.bounds          = bounds;
                entry.margin          = 0.0f;
                entry.last_used_frame = frame_counter_;
                path_fill_gpu_cache_[cache_key] = std::move(entry);
            }
        }
        else
        {
            // Backend doesn't support stencil fill yet -- fall back to the
            // pre-fillType behavior (plain concatenated ear-clip fill, no
            // hole subtraction) rather than drawing nothing.
            draw_backend_->drawPath(fallback_cmd, transform, clip, *rpe);
        }
    }

    void Renderer::applyMaskFilterBlur(
        const Rect&                                        bounds,
        float                                               sigma,
        const std::function<void(const Matrix4&, const Rect&, campello_gpu::RenderPassEncoder&)>& draw_shape,
        std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe,
        std::shared_ptr<campello_gpu::TextureView>         target_view,
        float viewport_width,
        float viewport_height,
        float dpr,
        const Matrix4& transform,
        const Rect&    clip,
        const void*    replay_region_id,
        uint64_t       replay_incarnation_id,
        size_t         replay_bracket_index,
        const void*    command_key)
    {
        if (!draw_backend_ || !frame_encoder_) return;
        if (!preparing_offscreen_ && drawPrepared(command_key, transform, clip, rpe)) return;

        // Cache-hit path — see applyClipShape()'s identical comment and
        // mask_blur_gpu_cache_'s doc comment.
        const std::tuple<const void*, uint64_t, size_t> cache_key{
            replay_region_id, replay_incarnation_id, replay_bracket_index};
        if (replay_region_id != nullptr)
        {
            auto it = mask_blur_gpu_cache_.find(cache_key);
            if (it != mask_blur_gpu_cache_.end())
            {
                it->second.last_used_frame = frame_counter_;
                if (preparing_offscreen_) return;  // the main pass draws it from the cache
                const Rect& cb = it->second.bounds;
                const float cm = it->second.margin;
                DrawImageCmd img_cmd{
                    it->second.texture,
                    Rect::fromLTWH(0.0f, 0.0f, 1.0f, 1.0f),
                    Rect::fromLTWH(cb.x - cm, cb.y - cm,
                                   cb.width + 2.0f * cm, cb.height + 2.0f * cm),
                    1.0f };
                draw_backend_->drawImage(img_cmd, transform, clip, *rpe);
                return;
            }
        }

        if (!std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
            bounds.width <= 0.0f || bounds.height <= 0.0f)
            return;

        // Same padding/downsample recipe as applyBoxShadow() -- see its
        // identical comments for the full rationale (the device
        // measurement behind downsampling applies equally here, this is
        // the same blur pass).
        const float margin = std::min(sigma * 3.0f, 48.0f);

        const float padded_w = bounds.width  + 2.0f * margin;
        const float padded_h = bounds.height + 2.0f * margin;

        const float downsample    = (sigma >= 1.5f) ? 2.0f : 1.0f;
        // At most at its scale on screen: a shape the transform shrinks
        // (a show fitted to a smaller screen) is drawn and blurred at that
        // size, its sigma with it; it looks the same once composited.
        const float raster        = rasterScale(transform, dpr);
        const float effective_dpr = dpr * raster / downsample;

        const uint32_t tw = static_cast<uint32_t>(std::ceil(padded_w * effective_dpr));
        const uint32_t th = static_cast<uint32_t>(std::ceil(padded_h * effective_dpr));
        if (tw == 0 || th == 0) return;

        // Prepare walk: the shape and its blur join the batch of every blur
        // at this level (one atlas, see runBlurJobs()), unless a replay
        // cache keeps the result, which needs a texture of its own.
        if (preparing_offscreen_ && blur_jobs_ && command_key && replay_region_id == nullptr)
        {
            Matrix4 dpr_scale = Matrix4::identity();
            dpr_scale.data[0] = effective_dpr;
            dpr_scale.data[5] = effective_dpr;
            blur_jobs_->push_back(BlurJob{command_key, draw_shape,
                dpr_scale * Matrix4::translate({margin - bounds.x, margin - bounds.y, 0.0f}),
                Rect::fromLTWH(0.0f, 0.0f, padded_w, padded_h), tw, th, sigma * raster / downsample,
                Rect::fromLTWH(bounds.x - margin, bounds.y - margin, padded_w, padded_h)});
            return;
        }

        // See applyClipShape()'s identical comment: a texture that will be
        // stashed in mask_blur_gpu_cache_ for future identity-replay reuse
        // must not come from the backend's size-keyed rotating pool.
        auto shape_tex = (replay_region_id != nullptr)
            ? draw_backend_->createDedicatedOffscreenTexture(tw, th)
            : draw_backend_->createOffscreenTexture(tw, th);
        if (!shape_tex) return;

        if (!preparing_offscreen_) rpe->end();

        std::shared_ptr<campello_gpu::Texture> blurred;
        auto shape_rpe = draw_backend_->beginOffscreenPass(shape_tex, *frame_encoder_);
        if (shape_rpe)
        {
            draw_backend_->setViewportSize(static_cast<float>(tw), static_cast<float>(th));

            // Draw the shape itself (its own real Paint -- fill or stroke,
            // whichever it already is) padded by `margin` on every side so
            // the blur has room to spread without clipping against the
            // texture edge. See applyBoxShadow()'s identical comment for
            // why the transform must carry effective_dpr.
            Matrix4 dpr_scale = Matrix4::identity();
            dpr_scale.data[0] = effective_dpr;
            dpr_scale.data[5] = effective_dpr;
            const Rect texture_clip = Rect::fromLTWH(0.0f, 0.0f, padded_w, padded_h);

            // Shift so `bounds`' own top-left lands at (margin, margin) in
            // the padded texture -- draw_shape() draws in the shape's
            // original local coordinate space, so the shift is folded into
            // the transform rather than the geometry itself.
            Matrix4 shift = Matrix4::translate({margin - bounds.x, margin - bounds.y, 0.0f});
            Matrix4 local_transform = dpr_scale * shift;

            draw_shape(local_transform, texture_clip, *shape_rpe);

            shape_rpe->end();

            // See applyBoxShadow()'s identical comment for why sigma scales
            // down by the same factor as the texture resolution.
            const float blur_sigma = sigma * raster / downsample;
            // Drawn stretched over the padded bounds: any size will do; kept
            // when a replay cache holds it.
            BlurOptions blur_options;
            blur_options.any_size = true;
            blur_options.keep     = replay_region_id != nullptr;
            blurred = draw_backend_->blurTexture(shape_tex, blur_sigma, blur_sigma, *frame_encoder_, blur_options);

            draw_backend_->setViewportSize(viewport_width, viewport_height);
        }

        if (preparing_offscreen_)
        {
            if (blurred && command_key)
                addPrepared(command_key, PreparedOffscreen{
                    blurred, Rect::fromLTWH(bounds.x - margin, bounds.y - margin, padded_w, padded_h)});
        }
        else
        {
            rpe = restartRenderPass(target_view);
        }

        if (blurred)
        {
            if (!preparing_offscreen_)
            {
                DrawImageCmd img_cmd{
                    blurred,
                    Rect::fromLTWH(0.0f, 0.0f, 1.0f, 1.0f),
                    Rect::fromLTWH(bounds.x - margin, bounds.y - margin, padded_w, padded_h),
                    1.0f };
                draw_backend_->drawImage(img_cmd, transform, clip, *rpe);
            }

            if (replay_region_id != nullptr)
            {
                ShadowGpuCacheEntry entry;
                entry.texture         = blurred;
                entry.bounds          = bounds;
                entry.margin          = margin;
                entry.last_used_frame = frame_counter_;
                mask_blur_gpu_cache_[cache_key] = std::move(entry);
            }
        }
    }

    void Renderer::applySaveLayer(
        const SaveLayerCmd&                                cmd,
        const DrawList&                                    child_cmds,
        std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe,
        std::shared_ptr<campello_gpu::TextureView>         target_view,
        float viewport_width,
        float viewport_height,
        float dpr,
        const Matrix4& transform,
        const Rect&    clip,
        const void*    replay_region_id,
        uint64_t       replay_incarnation_id,
        size_t         replay_bracket_index,
        const void*    command_key)
    {
        if (!draw_backend_ || !frame_encoder_ || child_cmds.empty()) return;

        // Where the layer lands: on its bounds, or (saveLayerWarped()) on
        // its corners in perspective. The backends' composite draws the
        // quad through this matrix with w, so the warp is exact.
        std::optional<Matrix4> warp;
        if (cmd.warp) warp = quadWarp(cmd.bounds, *cmd.warp);
        const Matrix4 placed = warp ? transform * *warp : transform;

        // Made by the prepare walk: only the composite is left.
        if (!preparing_offscreen_ && command_key && rpe)
        {
            auto it = prepared_offscreen_.find(command_key);
            if (it != prepared_offscreen_.end())
            {
                compositeLayer(it->second.texture, cmd, placed, clip, rpe, target_view, viewport_width, viewport_height);
                return;
            }
        }
        // The prepare walk makes the layer now and keeps it for the pass
        // it's drawn into; without a key there's nothing to keep it by.
        if (preparing_offscreen_ && !command_key) return;
        const bool preparing = preparing_offscreen_;

        // The layer is rasterized at its scale on screen (`transform`
        // includes the pixel ratio), not just the pixel ratio: a screen
        // previewed small doesn't render full size, and one scaled up stays
        // sharp. Capped so a huge scale can't ask for a huge texture.
        {
            const auto& m = transform.data;
            const float sx = std::hypot(m[0], m[4]);
            const float sy = std::hypot(m[1], m[5]);
            float scale = std::max(sx, sy);
            // A warped layer too: its content's clips are in the canvas's
            // pixels, so a larger raster for a stretched corner would leave
            // the content short of the layer's far edges.
            if (std::isfinite(scale) && scale > 0.0f)
            {
                const float longest = std::max(cmd.bounds.width, cmd.bounds.height);
                if (longest > 0.0f)
                    scale = std::min(scale, 8192.0f / longest);
                dpr = scale;
            }
        }

        const std::tuple<const void*, uint64_t, size_t> cache_key{
            replay_region_id, replay_incarnation_id, replay_bracket_index};
        if (replay_region_id != nullptr)
        {
            auto it = save_layer_gpu_cache_.find(cache_key);
            if (it != save_layer_gpu_cache_.end())
            {
                it->second.last_used_frame = frame_counter_;
                auto layer = it->second.texture;
                if (filtersLayer(cmd.paint))
                {
                    // The cached layer is the unfiltered content: the filter
                    // (its uniforms may have changed) runs every time.
                    if (!preparing) rpe->end();
                    layer = filterLayerPaint(cmd.paint, layer, cmd.bounds.width, cmd.bounds.height, dpr);
                    if (preparing)
                    {
                        if (layer) addPrepared(command_key, PreparedOffscreen{layer, cmd.bounds});
                        return;
                    }
                    rpe = restartRenderPass(target_view);
                }
                if (preparing) return;  // the main pass draws it from the cache
                compositeLayer(layer, cmd, placed, clip, rpe, target_view, viewport_width, viewport_height);
                return;
            }
        }

        if (!std::isfinite(cmd.bounds.width) || !std::isfinite(cmd.bounds.height) ||
            cmd.bounds.width <= 0.0f || cmd.bounds.height <= 0.0f)
            return;

        const uint32_t tw = static_cast<uint32_t>(std::ceil(cmd.bounds.width  * dpr));
        const uint32_t th = static_cast<uint32_t>(std::ceil(cmd.bounds.height * dpr));
        if (tw == 0 || th == 0) return;

        auto child_tex = (replay_region_id != nullptr)
            ? draw_backend_->createDedicatedOffscreenTexture(tw, th)
            : draw_backend_->createOffscreenTexture(tw, th);
        if (!child_tex) return;

        if (!preparing) rpe->end();

        // See translateChildCommands()'s doc for why this can't be a
        // bare PushTransformCmd wrap.
        DrawList translated = translateChildCommands(child_cmds, cmd.bounds.x, cmd.bounds.y);
        const bool child_rpe = drawChildrenOffscreen(child_tex, translated, tw, th, dpr,
                                                     viewport_width, viewport_height);

        auto composite_tex = child_tex;
        if (child_rpe && filtersLayer(cmd.paint))
            composite_tex = filterLayerPaint(cmd.paint, child_tex, cmd.bounds.width, cmd.bounds.height, dpr);

        if (!preparing) rpe = restartRenderPass(target_view);

        if (child_rpe)
        {
            if (preparing) addPrepared(command_key, PreparedOffscreen{composite_tex, cmd.bounds});
            else compositeLayer(composite_tex, cmd, placed, clip, rpe, target_view, viewport_width, viewport_height);

            if (replay_region_id != nullptr)
            {
                SaveLayerGpuCacheEntry entry;
                entry.texture         = child_tex;
                entry.cmd             = cmd;
                entry.last_used_frame = frame_counter_;
                save_layer_gpu_cache_[cache_key] = std::move(entry);
            }
        }
    }

    std::shared_ptr<campello_gpu::Texture> Renderer::runFragmentShader(
        const FragmentShader&                                       shader,
        std::uint32_t width, std::uint32_t height,
        const std::vector<std::shared_ptr<campello_gpu::Texture>>&  inputs,
        std::shared_ptr<campello_gpu::Texture>                      mask,
        float logical_w, float logical_h, float dpr)
    {
        if (!draw_backend_ || !frame_encoder_ || width == 0 || height == 0)
            return nullptr;
        const FragmentProgram& program = shader.program();
        if (!draw_backend_->supportsFragmentProgram(program))
        {
            if (fragment_programs_warned_.insert(program.id()).second)
                std::fprintf(stderr,
                    "[campello_widgets] fragment program '%s' can't run on this backend "
                    "(not supported yet, or not compiled for it): drawn without it\n",
                    program.name().c_str());
            return nullptr;
        }
        auto out = draw_backend_->createOffscreenTexture(width, height);
        if (!out)
            return nullptr;

        FragmentBuiltins builtins;
        builtins.size[0]     = logical_w;
        builtins.size[1]     = logical_h;
        builtins.pixel_ratio = dpr;
        builtins.use_mask    = mask ? 1.0f : 0.0f;
        if (!draw_backend_->runFragmentProgram(shader, out, inputs, std::move(mask), builtins, *frame_encoder_))
            return nullptr;
        return out;
    }

    std::shared_ptr<campello_gpu::Texture> Renderer::filterLayer(
        const ImageFilter&                      filter,
        std::shared_ptr<campello_gpu::Texture>  layer,
        float logical_w, float logical_h, float dpr)
    {
        if (!layer || !draw_backend_ || !frame_encoder_)
            return layer;
        switch (filter.kind)
        {
        case ImageFilterKind::gaussianBlur:
        case ImageFilterKind::liquidGlass:  // a layer has nothing to refract: blur it
        {
            // Same units as BackdropFilter: sigma in texels.
            auto blurred = draw_backend_->blurTexture(layer, filter.sigma_x, filter.sigma_y, *frame_encoder_);
            return blurred ? blurred : layer;
        }
        case ImageFilterKind::shader:
        {
            if (!filter.fragment_shader)
                return layer;
            auto out = runFragmentShader(*filter.fragment_shader,
                                         static_cast<std::uint32_t>(layer->getWidth()),
                                         static_cast<std::uint32_t>(layer->getHeight()),
                                         {layer}, nullptr, logical_w, logical_h, dpr);
            return out ? out : layer;
        }
        case ImageFilterKind::bloom:
            return bloomLayer(filter, std::move(layer), logical_w, logical_h, dpr);
        case ImageFilterKind::compose:
        {
            if (filter.inner)
                layer = filterLayer(*filter.inner, std::move(layer), logical_w, logical_h, dpr);
            if (filter.outer)
                layer = filterLayer(*filter.outer, std::move(layer), logical_w, logical_h, dpr);
            return layer;
        }
        }
        return layer;
    }

    namespace
    {
        const FragmentProgram* colorMatrixProgram()
        {
            static const std::shared_ptr<FragmentProgram> program =
                FragmentProgram::fromDesc(color_matrix_program::desc());
            return program.get();
        }
    }

    std::shared_ptr<campello_gpu::Texture> Renderer::filterLayerPaint(
        const Paint&                            paint,
        std::shared_ptr<campello_gpu::Texture>  layer,
        float logical_w, float logical_h, float dpr)
    {
        if (paint.image_filter)
            layer = filterLayer(*paint.image_filter, std::move(layer), logical_w, logical_h, dpr);
        if (!layer || !paint.color_filter || paint.color_filter->kind != ColorFilterKind::matrix)
            return layer;
        const FragmentProgram* program = colorMatrixProgram();
        if (!program)
            return layer;
        auto shader = program->fragmentShader();
        const auto& v = paint.color_filter->values;
        static constexpr const char* kRows[4] = {"row0", "row1", "row2", "row3"};
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t col = 0; col < 4; ++col)
                shader->setFloat(kRows[row], v[row * 5 + col], col);
            shader->setFloat("offset", v[row * 5 + 4], row);
        }
        auto out = runFragmentShader(*shader, static_cast<std::uint32_t>(layer->getWidth()),
                                     static_cast<std::uint32_t>(layer->getHeight()), {layer}, nullptr,
                                     logical_w, logical_h, dpr);
        return out ? out : layer;
    }

    namespace
    {
        // The built-in programs behind ImageFilter::bloom (src/shaders/bloom/).
        struct BloomPrograms
        {
            std::shared_ptr<FragmentProgram> down    = FragmentProgram::fromDesc(bloom_down_program::desc());
            std::shared_ptr<FragmentProgram> combine = FragmentProgram::fromDesc(bloom_combine_program::desc());
        };
        const BloomPrograms& bloomPrograms()
        {
            static const BloomPrograms programs;
            return programs;
        }
    }

    // Bloom, all on the GPU with fragment programs and the backend's blur:
    //   1. halve the layer, keeping what is brighter than the threshold;
    //   2. halve again until the glow's sigma is at most ~4 texels there
    //      (the blur kernel's reach), each step a 16-texel tent;
    //   3. blur that small texture with what is left of the sigma;
    //   4. add it back over the layer, upscaled with a tent.
    // The sigma is in logical pixels: texels = sigma * (layer texels per
    // logical pixel), so the glow keeps its size at any zoom.
    namespace
    {
        /// Float formats keep values above 1 (and below 0): what is drawn
        /// above white stays there instead of being capped.
        bool unboundedFormat(campello_gpu::PixelFormat format) noexcept
        {
            using F = campello_gpu::PixelFormat;
            switch (format)
            {
            case F::r16float: case F::rg16float: case F::rgba16float:
            case F::r32float: case F::rg32float: case F::rgba32float:
            case F::rg11b10ufloat: case F::rgb9e5ufloat:
                return true;
            default:
                return false;
            }
        }
    }

    std::shared_ptr<campello_gpu::Texture> Renderer::bloomLayer(
        const ImageFilter&                      filter,
        std::shared_ptr<campello_gpu::Texture>  layer,
        float logical_w, float logical_h, float dpr)
    {
        const BloomPrograms& programs = bloomPrograms();
        if (!programs.down || !programs.combine || filter.intensity <= 0.0f || logical_w <= 0.0f)
            return layer;

        const auto lw = static_cast<std::uint32_t>(layer->getWidth());
        const auto lh = static_cast<std::uint32_t>(layer->getHeight());
        const float texels_per_logical = static_cast<float>(lw) / logical_w;
        const float sigma = std::max(filter.glow_sigma, 0.0f) * texels_per_logical;

        constexpr float kMaxSigmaPerLevel = 4.0f;  // blurTexture() reaches 12 texels: 3 sigma
        int levels = 1;
        while (levels < 8 && sigma / static_cast<float>(1 << levels) > kMaxSigmaPerLevel &&
               (lw >> (levels + 1)) >= 2 && (lh >> (levels + 1)) >= 2)
            ++levels;

        auto down = programs.down->fragmentShader();
        const float threshold = std::clamp(filter.threshold, 0.0f, 1.0f);
        down->setFloat("threshold", threshold);
        down->setFloat("knee", std::max(threshold * 0.5f, 0.05f));

        std::shared_ptr<campello_gpu::Texture> glow = layer;
        for (int level = 1; level <= levels; ++level)
        {
            down->setFloat("prefilter", level == 1 ? 1.0f : 0.0f);
            const std::uint32_t w = std::max<std::uint32_t>(lw >> level, 1);
            const std::uint32_t h = std::max<std::uint32_t>(lh >> level, 1);
            glow = runFragmentShader(*down, w, h, {glow}, nullptr, logical_w, logical_h,
                                     dpr / static_cast<float>(1 << level));
            if (!glow)
                return layer;  // the backend can't (logged once)
        }

        const float level_sigma = sigma / static_cast<float>(1 << levels);
        if (level_sigma > 0.25f)
        {
            auto blurred = draw_backend_->blurTexture(glow, level_sigma, level_sigma, *frame_encoder_);
            if (blurred)
                glow = std::move(blurred);
        }

        auto combine = programs.combine->fragmentShader();
        combine->setFloat("intensity", filter.intensity);
        // 8-bit targets cap colour at alpha (valid premultiplied, at most
        // white); float ones keep the glow's light above white.
        combine->setFloat("unbounded",
                          draw_backend_ && unboundedFormat(draw_backend_->offscreenPixelFormat()) ? 1.0f : 0.0f);
        auto out = runFragmentShader(*combine, lw, lh, {layer, glow}, nullptr, logical_w, logical_h, dpr);
        return out ? out : layer;
    }

    void Renderer::compositeFragmentShaderMask(
        const DrawShaderMaskBeginCmd&                      cmd,
        const std::shared_ptr<FragmentShader>&             shader,
        std::shared_ptr<campello_gpu::Texture>             child_tex,
        std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe,
        std::shared_ptr<campello_gpu::TextureView>         target_view,
        float dpr,
        const Matrix4& transform,
        const Rect&    clip)
    {
        rpe->end();
        auto shaded = runFragmentShader(*shader,
                                        static_cast<std::uint32_t>(child_tex->getWidth()),
                                        static_cast<std::uint32_t>(child_tex->getHeight()),
                                        {}, child_tex, cmd.bounds.width, cmd.bounds.height, dpr);
        rpe = restartRenderPass(target_view);
        if (!shaded)
            return;
        SaveLayerCmd layer{cmd.bounds, Paint{}};
        draw_backend_->saveLayerComposite(shaded, layer, transform, clip, *rpe);
    }

    void Renderer::retireTexture(std::shared_ptr<campello_gpu::Texture> texture)
    {
        if (texture)
            pending_retire_textures_.push_back(std::move(texture));
    }

    void Renderer::retireBindGroup(std::shared_ptr<campello_gpu::BindGroup> bind_group)
    {
        if (bind_group)
            pending_retire_bind_groups_.push_back(std::move(bind_group));
    }

    void Renderer::submitWithRetirement(std::shared_ptr<campello_gpu::CommandBuffer> cmd_buffer,
                                        std::shared_ptr<campello_gpu::Fence> fence)
    {
        if (pending_retire_textures_.empty() && pending_retire_bind_groups_.empty())
        {
            if (fence) device_->submit(std::move(cmd_buffer), std::move(fence));
            else       device_->submit(std::move(cmd_buffer));
        }
        else
        {
            // Fenced overload: non-blocking, same as the plain one above —
            // see retireTexture()'s/pending_retire_textures_'s doc comment
            // for why this frame's evicted resources can't be freed until
            // this specific submission's Fence confirms the GPU is done.
            // The caller's fence (FramePackage::fence) tracks the same
            // submission, so it serves both.
            if (!fence) fence = device_->createFence();
            device_->submit(std::move(cmd_buffer), fence);

            RetiredGpuBatch batch;
            batch.fence       = std::move(fence);
            batch.textures    = std::move(pending_retire_textures_);
            batch.bind_groups = std::move(pending_retire_bind_groups_);
            retired_gpu_batches_.push_back(std::move(batch));

            pending_retire_textures_.clear();
            pending_retire_bind_groups_.clear();
        }

        reclaimSignaledRetirements();
    }

    void Renderer::reclaimSignaledRetirements()
    {
        for (auto it = retired_gpu_batches_.begin(); it != retired_gpu_batches_.end(); )
        {
            // isSignaled() is a non-blocking poll — safe to call every
            // frame. Erasing here is what actually drops the last
            // shared_ptr to each retired Texture/BindGroup, now provably
            // safe since the GPU confirmed it's done with them.
            if (it->fence->isSignaled())
                it = retired_gpu_batches_.erase(it);
            else
                ++it;
        }
    }

    void Renderer::evictReplayCacheEntries(const void* region_id) noexcept
    {
        try
        {
            std::lock_guard<std::mutex> lock(replay_evictions_mutex_);
            queued_replay_evictions_.push_back(region_id);
        }
        catch (...)
        {
            // Out of memory: the idle sweep reclaims the entries later.
        }
    }

    void Renderer::applyQueuedReplayEvictions()
    {
        std::vector<const void*> queued;
        {
            std::lock_guard<std::mutex> lock(replay_evictions_mutex_);
            queued.swap(queued_replay_evictions_);
        }
        for (const void* region_id : queued) evictReplayCacheEntriesNow(region_id);
    }

    void Renderer::evictReplayCacheEntriesNow(const void* region_id)
    {
        auto eraseByRegion = [&](auto& cache)
        {
            for (auto it = cache.begin(); it != cache.end(); )
            {
                if (std::get<0>(it->first) == region_id)
                {
                    retireTexture(std::move(it->second.texture));
                    it = cache.erase(it);
                }
                else
                    ++it;
            }
        };
        eraseByRegion(clip_shape_gpu_cache_);
        eraseByRegion(shader_mask_gpu_cache_);
        eraseByRegion(shadow_gpu_cache_);
        eraseByRegion(save_layer_gpu_cache_);
        eraseByRegion(mask_blur_gpu_cache_);
        eraseByRegion(path_fill_gpu_cache_);
    }

    void Renderer::evictStaleGpuCaches()
    {
        auto sweep = [&](auto& cache, uint64_t max_age)
        {
            for (auto it = cache.begin(); it != cache.end(); )
            {
                if (frame_counter_ - it->second.last_used_frame > max_age)
                {
                    retireTexture(std::move(it->second.texture));
                    it = cache.erase(it);
                }
                else
                    ++it;
            }
        };
        sweep(clip_shape_gpu_cache_, kClipShapeCacheMaxAgeFrames);
        sweep(shader_mask_gpu_cache_, kClipShapeCacheMaxAgeFrames);
        sweep(shadow_gpu_cache_, kClipShapeCacheMaxAgeFrames);
        sweep(save_layer_gpu_cache_, kClipShapeCacheMaxAgeFrames);
        sweep(mask_blur_gpu_cache_, kClipShapeCacheMaxAgeFrames);
        sweep(path_fill_gpu_cache_, kClipShapeCacheMaxAgeFrames);

        for (auto it = pixel_texture_cache_.begin(); it != pixel_texture_cache_.end(); )
        {
            if (it->second.image.expired() ||
                frame_counter_ - it->second.last_used_frame > kTextTextureCacheMaxAgeFrames)
            {
                retireTexture(std::move(it->second.texture));
                it = pixel_texture_cache_.erase(it);
            }
            else
                ++it;
        }

        for (auto it = text_texture_cache_.begin(); it != text_texture_cache_.end(); )
        {
            if (frame_counter_ - it->second.last_used_frame > kTextTextureCacheMaxAgeFrames)
            {
                retireTexture(std::move(it->second.texture));
                retireBindGroup(std::move(it->second.bind_group));
                it = text_texture_cache_.erase(it);
            }
            else
                ++it;
        }
    }

    void Renderer::drawCachedText(
        const DrawTextCmd&               cmd,
        const Matrix4&                   transform,
        const Rect&                      clip,
        campello_gpu::RenderPassEncoder& encoder)
    {
        if (!draw_backend_) return;

        // `cmd.span`'s font_size is in logical pixels, like every other
        // canvas coordinate. The transform carries the device pixel ratio
        // and any canvas scale on top (Canvas::scale, a Transform, a zoomed
        // preview), so the glyphs are rasterized at exactly the size they
        // appear on screen, the way shapes scale. The cache is keyed by that
        // physical size; the quad itself never scales (textQuadCorners)
        // unless the size was capped.
        const float canvas_scale = textTransformScale(transform);
        if (!(canvas_scale > 1e-4f)) return;  // collapsed to nothing (or NaN)
        const TextSpan* span = &cmd.span;
        TextSpan scaled;
        float quad_scale = 1.0f;
        if (std::fabs(canvas_scale - 1.0f) > 1e-4f)
        {
            scaled = cmd.span;
            float size = scaled.style.font_size * canvas_scale;
            // Bounded texture memory: past this, rasterize at the cap and
            // stretch the quad (soft, but the right size).
            constexpr float max_raster_font_size = 1024.0f;
            if (size > max_raster_font_size)
            {
                quad_scale = size / max_raster_font_size;
                size = max_raster_font_size;
            }
            // Spacing scales with the glyphs.
            const float ratio = cmd.span.style.font_size > 0.0f ? size / cmd.span.style.font_size : canvas_scale;
            scaled.style.font_size = size;
            scaled.style.letter_spacing *= ratio;
            scaled.style.word_spacing *= ratio;
            scaled.raster_scale = cmd.span.raster_scale * ratio;
            span = &scaled;
        }

        // Glyph textures are 8-bit. In a float target, a colour above white
        // is rasterized at colour / brightness and drawn back up; every
        // colour of the span scales together, so they keep their ratio. An
        // 8-bit target caps each channel at white (as CoreText does; other
        // rasterizers wrapped around instead). Scaling there would clip the
        // anti-aliased edges back up: bolder text.
        float brightness = 1.0f;
        {
            const auto peak = [](const Color& c) { return std::max(c.r, std::max(c.g, c.b)); };
            const TextStyle& style = span->style;
            brightness = std::max(brightness, peak(style.color));
            if (style.decoration_color) brightness = std::max(brightness, peak(*style.decoration_color));
            for (const Shadow& s : style.shadows) brightness = std::max(brightness, peak(s.color));
            if (!std::isfinite(brightness)) brightness = 1.0f;
        }
        TextSpan limited;
        if (brightness > 1.0f)
        {
            const bool unbounded = unboundedFormat(draw_backend_->offscreenPixelFormat());
            const float k = unbounded ? 1.0f / brightness : 1.0f;
            const auto limit = [k](Color& c) {
                c.r = std::min(c.r * k, 1.0f);
                c.g = std::min(c.g * k, 1.0f);
                c.b = std::min(c.b * k, 1.0f);
            };
            limited = *span;
            limit(limited.style.color);
            if (limited.style.decoration_color) limit(*limited.style.decoration_color);
            for (Shadow& s : limited.style.shadows) limit(s.color);
            span = &limited;
            if (!unbounded) brightness = 1.0f;
        }

        auto it = text_texture_cache_.find(*span);
        if (it != text_texture_cache_.end())
        {
            auto& entry = it->second;
            entry.last_used_frame = frame_counter_;
            entry.bind_group = draw_backend_->drawTextTexture(
                entry.texture, entry.bind_group, entry.width, entry.height,
                cmd.origin, transform, clip, encoder, quad_scale, brightness);
            return;
        }

        uint32_t w = 0, h = 0;
        auto texture = draw_backend_->rasterizeText(*span, 1.0f, w, h);
        if (!texture) return;

        auto bind_group = draw_backend_->drawTextTexture(
            texture, nullptr, w, h, cmd.origin, transform, clip, encoder, quad_scale, brightness);

        TextTextureCacheEntry entry;
        entry.texture         = std::move(texture);
        entry.bind_group      = std::move(bind_group);
        entry.width           = w;
        entry.height          = h;
        entry.last_used_frame = frame_counter_;
        text_texture_cache_[*span] = std::move(entry);
    }

    std::vector<const void*> Renderer::prepareOffscreen(const DrawList& commands, float viewport_width,
                                                        float viewport_height, float dpr)
    {
        std::vector<const void*> added;
        if (!draw_backend_ || !frame_encoder_) return added;
        // No pass may be open: flushDrawList() draws nothing on a target
        // while preparing_offscreen_ is set, it only runs the offscreen work.
        // Nests: a layer prepared in an outer walk prepares its children
        // with a walk of their own.
        std::shared_ptr<GPU::RenderPassEncoder> no_pass;
        std::vector<BlurJob> jobs;
        const bool was_preparing = preparing_offscreen_;
        auto* const was_log  = prepare_log_;
        auto* const was_jobs = blur_jobs_;
        preparing_offscreen_ = true;
        prepare_log_ = &added;
        blur_jobs_   = &jobs;
        flushDrawList(commands, no_pass, nullptr, viewport_width, viewport_height, dpr,
                      /*backdrop_pass=*/false);
        blur_jobs_ = nullptr;
        runBlurJobs(jobs, dpr);
        prepare_log_ = was_log;
        blur_jobs_   = was_jobs;
        preparing_offscreen_ = was_preparing;
        draw_backend_->setViewportSize(viewport_width, viewport_height);
        return added;
    }

    void Renderer::forgetPrepared(const std::vector<const void*>& keys)
    {
        for (const void* key : keys) prepared_offscreen_.erase(key);
    }

    bool Renderer::drawChildrenOffscreen(const std::shared_ptr<campello_gpu::Texture>& child_tex,
                                         const DrawList& translated, uint32_t tw, uint32_t th,
                                         float dpr, float viewport_width, float viewport_height)
    {
        // The children's own offscreen work, before their pass begins.
        const auto prepared = prepareOffscreen(translated, static_cast<float>(tw), static_cast<float>(th), dpr);

        auto child_rpe = draw_backend_->beginOffscreenPass(child_tex, *frame_encoder_);
        if (child_rpe)
        {
            // The backend viewport tracks the offscreen texture's own
            // resolution during this pass. setViewportSize(), not
            // setViewport(): the latter also cycles the uniform-buffer
            // pools' per-frame ring generation, which must only advance once
            // per real frame. Doing it here (mid-frame, possibly several
            // times) wraps the ring around while earlier draws in this same
            // not-yet-submitted command buffer still reference pooled
            // buffers by index, so a later draw's upload() can overwrite an
            // earlier draw's uniforms before the GPU ever reads them.
            draw_backend_->setViewportSize(static_cast<float>(tw), static_cast<float>(th));

            // The children draw for real, even inside a prepare walk.
            const bool  was_preparing = preparing_offscreen_;
            auto* const was_log       = prepare_log_;
            auto* const was_jobs      = blur_jobs_;
            preparing_offscreen_ = false;
            prepare_log_ = nullptr;
            blur_jobs_   = nullptr;
            // A view of child_tex itself, in case something nested needs to
            // restart against it (see flushDrawList()'s target_view contract).
            auto child_view = child_tex->createView(draw_backend_->offscreenPixelFormat(), 1);
            auto was_target = std::exchange(target_texture_, child_tex);
            flushDrawList(translated, child_rpe, child_view,
                          static_cast<float>(tw), static_cast<float>(th), dpr,
                          /*backdrop_pass=*/false);
            target_texture_ = std::move(was_target);
            if (child_rpe) child_rpe->end();
            preparing_offscreen_ = was_preparing;
            prepare_log_ = was_log;
            blur_jobs_   = was_jobs;

            draw_backend_->setViewportSize(viewport_width, viewport_height);
        }
        // `translated` may die after this: its addresses may be reused this frame.
        forgetPrepared(prepared);
        return child_rpe != nullptr;
    }

    bool Renderer::drawPrepared(const void* command_key, const Matrix4& transform, const Rect& clip,
                                std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe)
    {
        if (!command_key || !rpe) return false;
        auto it = prepared_offscreen_.find(command_key);
        if (it == prepared_offscreen_.end()) return false;
        DrawImageCmd img_cmd{
            it->second.texture,
            it->second.uv,
            it->second.dst,
            1.0f };
        draw_backend_->drawImage(img_cmd, transform, clip, *rpe);
        return true;
    }

    void Renderer::addPrepared(const void* key, PreparedOffscreen prepared)
    {
        prepared_offscreen_[key] = std::move(prepared);
        if (prepare_log_) prepare_log_->push_back(key);
    }

    void Renderer::runBlurJobAlone(const BlurJob& job)
    {
        auto shape_tex = draw_backend_->createOffscreenTexture(job.width, job.height);
        if (!shape_tex) return;
        auto rpe = draw_backend_->beginOffscreenPass(shape_tex, *frame_encoder_);
        if (!rpe) return;
        draw_backend_->setViewportSize(static_cast<float>(job.width), static_cast<float>(job.height));
        job.draw(job.shape_transform, job.shape_clip, *rpe);
        rpe->end();
        BlurOptions options;
        options.any_size = true;
        auto blurred = draw_backend_->blurTexture(shape_tex, job.sigma, job.sigma, *frame_encoder_, options);
        if (blurred) addPrepared(job.key, PreparedOffscreen{blurred, job.dst});
    }

    // Every blurred shape and box shadow of one prepare walk, in one atlas
    // (OFFSCREEN_PREPASS_PROPOSAL.md step 6). Each would otherwise be about
    // seven small render passes (its shape, two halvings, the blur), and on
    // a tile-based GPU a small pass costs about as much as its setup. Here:
    // one pass draws every shape into its own cell; each halving
    // (src/gpu/reduced_blur.hpp) runs once over the whole atlas; then, for
    // each level a shape blurs at, one horizontal and one vertical pass
    // blur every cell of that level, each with its own sigma
    // (IDrawBackend::blurRegions()). The blur's taps aren't clamped to a
    // cell, so cells sit apart, with room for what every pass spreads.
    void Renderer::runBlurJobs(std::vector<BlurJob>& jobs, float dpr)
    {
        if (jobs.empty() || !draw_backend_ || !frame_encoder_) return;
        using detail::BlurLevels;

        constexpr uint32_t kMinSide = 256;   // atlas sides round up to this, so the pool reuses them
        constexpr uint32_t kMaxSide = 4096;
        auto roundUp = [](uint32_t v, uint32_t m) { return (v + m - 1) / m * m; };

        struct Cell { size_t job; BlurLevels plan; uint32_t x = 0, y = 0; };
        std::vector<Cell> cells;
        cells.reserve(jobs.size());
        int      max_levels = 0;
        uint32_t spread     = 0;  // texels of the atlas a cell's passes reach past it
        for (size_t i = 0; i < jobs.size(); ++i)
        {
            const auto plan = detail::planBlurLevels(jobs[i].width, jobs[i].height, jobs[i].sigma, jobs[i].sigma);
            max_levels = std::max(max_levels, plan.levels);
            const uint32_t scale = 1u << plan.levels;
            const float    last  = std::max({plan.sigma_x, plan.sigma_y, 0.5f});
            const uint32_t reach = 3u * (scale - 1u)  // each halving's taps and filtering
                + (static_cast<uint32_t>(std::ceil(2.5f * last)) + 1u) * scale;
            spread = std::max(spread, reach);
            cells.push_back(Cell{i, plan});
        }
        const uint32_t align = 1u << max_levels;   // a cell halves exactly at every level
        const uint32_t gap   = roundUp(2u * spread, align);

        // Too big for an atlas: on its own, as before.
        std::vector<Cell> packable;
        for (const Cell& cell : cells)
        {
            const BlurJob& job = jobs[cell.job];
            if (job.width + 2u * gap > kMaxSide || job.height + 2u * gap > kMaxSide) runBlurJobAlone(job);
            else packable.push_back(cell);
        }
        // Tallest first, in rows.
        std::stable_sort(packable.begin(), packable.end(), [&](const Cell& a, const Cell& b) {
            return jobs[a.job].height > jobs[b.job].height;
        });

        size_t next = 0;
        while (next < packable.size())
        {
            // One atlas: as many cells as fit in kMaxSide x kMaxSide.
            uint32_t widest = 0;
            for (size_t i = next; i < packable.size(); ++i) widest = std::max(widest, jobs[packable[i].job].width);
            const uint32_t atlas_w = std::min(kMaxSide, roundUp(std::max(1024u, widest + 2u * gap), kMinSide));
            uint32_t x = gap, y = gap, row_h = 0;
            size_t   end = next;
            for (; end < packable.size(); ++end)
            {
                const BlurJob& job = jobs[packable[end].job];
                const uint32_t w = roundUp(job.width, align), h = roundUp(job.height, align);
                if (x + w + gap > atlas_w) { x = gap; y += row_h + gap; row_h = 0; }
                if (y + h + gap > kMaxSide) break;
                packable[end].x = x;
                packable[end].y = y;
                x += w + gap;
                row_h = std::max(row_h, h);
            }
            const uint32_t atlas_h = std::min(kMaxSide, roundUp(y + row_h + gap, kMinSide));
            const std::vector<Cell> atlas(packable.begin() + static_cast<std::ptrdiff_t>(next),
                                          packable.begin() + static_cast<std::ptrdiff_t>(end));
            next = end;

            auto runAlone = [&] { for (const Cell& cell : atlas) runBlurJobAlone(jobs[cell.job]); };

            // Every shape, in its cell.
            auto level0 = draw_backend_->createOffscreenTexture(atlas_w, atlas_h);
            if (!level0) { runAlone(); continue; }
            {
                auto rpe = draw_backend_->beginOffscreenPass(level0, *frame_encoder_);
                if (!rpe) { runAlone(); continue; }
                draw_backend_->setViewportSize(static_cast<float>(atlas_w), static_cast<float>(atlas_h));
                for (const Cell& cell : atlas)
                {
                    const BlurJob& job = jobs[cell.job];
                    const float cx = static_cast<float>(cell.x), cy = static_cast<float>(cell.y);
                    const Matrix4 t = Matrix4::translate({cx, cy, 0.0f}) * job.shape_transform;
                    // The cell. The backend scales a clip by its own pixel
                    // ratio, the frame's, not this walk's (a layer's may differ).
                    const float clip_dpr = backend_dpr_ > 0.0f ? backend_dpr_ : dpr;
                    const Rect clip = Rect::fromLTWH(cx / clip_dpr, cy / clip_dpr,
                                                     static_cast<float>(job.width) / clip_dpr,
                                                     static_cast<float>(job.height) / clip_dpr);
                    job.draw(t, clip, *rpe);
                }
                rpe->end();
            }

            // The halvings, each over the whole atlas.
            int levels = 0;
            for (const Cell& cell : atlas) levels = std::max(levels, cell.plan.levels);
            std::vector<std::shared_ptr<GPU::Texture>> level_tex{level0};
            bool ok = true;
            for (int l = 1; l <= levels && ok; ++l)
            {
                const auto& prev = level_tex.back();
                auto half_w = draw_backend_->createOffscreenTexture(atlas_w >> l, atlas_h >> (l - 1));
                auto half   = draw_backend_->createOffscreenTexture(atlas_w >> l, atlas_h >> l);
                const Rect uv_all = Rect::fromLTWH(0.0f, 0.0f, 1.0f, 1.0f);
                ok = half_w && half &&
                     draw_backend_->blurRegions(prev, half_w, {BlurRegion{Rect::fromLTWH(0.0f, 0.0f,
                         static_cast<float>(atlas_w >> l), static_cast<float>(atlas_h >> (l - 1))),
                         uv_all, BlurLevels::kDownSigma}}, /*horizontal=*/true, *frame_encoder_) &&
                     draw_backend_->blurRegions(half_w, half, {BlurRegion{Rect::fromLTWH(0.0f, 0.0f,
                         static_cast<float>(atlas_w >> l), static_cast<float>(atlas_h >> l)),
                         uv_all, BlurLevels::kDownSigma}}, /*horizontal=*/false, *frame_encoder_);
                level_tex.push_back(half);
            }
            if (!ok) { runAlone(); continue; }

            // The blur, once per level in use, every cell of it at once.
            for (int l = 0; l <= levels; ++l)
            {
                std::vector<BlurRegion> h_regions, v_regions;
                std::vector<const Cell*> at_level;
                std::vector<Rect>        composite_uv;
                const float lw = static_cast<float>(atlas_w >> l), lh = static_cast<float>(atlas_h >> l);
                for (const Cell& cell : atlas)
                {
                    if (cell.plan.levels != l) continue;
                    const BlurJob& job = jobs[cell.job];
                    // The cell halves exactly (it sits on a multiple of
                    // 2^levels), so at level l the shape covers its size
                    // over 2^l texels, a fraction: the passes blur the
                    // whole texels around it, the composite samples the
                    // exact area (a whole-texel one would stretch it).
                    const float scale = static_cast<float>(1u << l);
                    const float x = static_cast<float>(cell.x >> l), y = static_cast<float>(cell.y >> l);
                    const float w = static_cast<float>(job.width) / scale, h = static_cast<float>(job.height) / scale;
                    const Rect px = Rect::fromLTWH(x, y, std::ceil(w), std::ceil(h));
                    const Rect uv = Rect::fromLTWH(x / lw, y / lh, px.width / lw, px.height / lh);
                    h_regions.push_back(BlurRegion{px, uv, cell.plan.sigma_x});
                    v_regions.push_back(BlurRegion{px, uv, cell.plan.sigma_y});
                    composite_uv.push_back(Rect::fromLTWH(x / lw, y / lh, w / lw, h / lh));
                    at_level.push_back(&cell);
                }
                if (at_level.empty()) continue;
                auto across = draw_backend_->createOffscreenTexture(atlas_w >> l, atlas_h >> l);
                auto result = draw_backend_->createOffscreenTexture(atlas_w >> l, atlas_h >> l);
                if (!across || !result ||
                    !draw_backend_->blurRegions(level_tex[static_cast<size_t>(l)], across, h_regions,
                                                /*horizontal=*/true, *frame_encoder_) ||
                    !draw_backend_->blurRegions(across, result, v_regions, /*horizontal=*/false, *frame_encoder_))
                {
                    for (const Cell* cell : at_level) runBlurJobAlone(jobs[cell->job]);
                    continue;
                }
                for (size_t i = 0; i < at_level.size(); ++i)
                {
                    const BlurJob& job = jobs[at_level[i]->job];
                    addPrepared(job.key, PreparedOffscreen{result, job.dst, composite_uv[i]});
                }
            }
        }
    }

    std::shared_ptr<campello_gpu::RenderPassEncoder> Renderer::restartRenderPass(
        std::shared_ptr<campello_gpu::TextureView> target_view)
    {
        if (!frame_encoder_) return nullptr;
        ++pass_restarts_;

        GPU::ColorAttachment ca{};
        // target_view may be nullptr on Vulkan (swapchain), which is valid.
        ca.view    = target_view;
        ca.loadOp  = GPU::LoadOp::load;    // preserve what was drawn before
        ca.storeOp = GPU::StoreOp::store;

        GPU::BeginRenderPassDescriptor desc{};
        desc.colorAttachments = {ca};

        return frame_encoder_->beginRenderPass(desc);
    }

    void Renderer::compositeLayer(std::shared_ptr<campello_gpu::Texture>            layer,
                                  const SaveLayerCmd&                               cmd,
                                  const Matrix4&                                    placed,
                                  const Rect&                                       clip,
                                  std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe,
                                  std::shared_ptr<campello_gpu::TextureView>        target_view,
                                  float viewport_width, float viewport_height)
    {
        if (!rpe) return;
        if (!blendsWithDestination(cmd.paint.blend_mode))
        {
            draw_backend_->saveLayerComposite(std::move(layer), cmd, placed, clip, *rpe);
            return;
        }
        // In the shader (Apple GPUs) or the blending hardware (Vulkan's
        // advanced operations): nothing to copy, the pass goes on.
        if (draw_backend_->supportsDestinationBlends() && draw_backend_->compositesInPlace(cmd.paint.blend_mode))
        {
            draw_backend_->saveLayerBlendedComposite(std::move(layer), nullptr, 0.0f, 0.0f, cmd, placed, clip, *rpe);
            return;
        }
        SaveLayerCmd over = cmd;
        over.paint.blend_mode = BlendMode::srcOver;
        const auto target = target_texture_;
        if (!target || !frame_encoder_ || !draw_backend_->supportsDestinationBlends())
        {
            draw_backend_->saveLayerComposite(std::move(layer), over, placed, clip, *rpe);
            return;
        }

        // The pixels the composite can touch: its corners' box (whole target
        // if a corner is behind the eye), in the clip and the target.
        const float tw = static_cast<float>(target->getWidth());
        const float th = static_cast<float>(target->getHeight());
        float x0 = 0.0f, y0 = 0.0f, x1 = tw, y1 = th;
        {
            float lx = INFINITY, ly = INFINITY, hx = -INFINITY, hy = -INFINITY;
            bool behind = false;
            for (const auto& [cx, cy] : {std::pair{cmd.bounds.left(), cmd.bounds.top()},
                                          std::pair{cmd.bounds.right(), cmd.bounds.top()},
                                          std::pair{cmd.bounds.left(), cmd.bounds.bottom()},
                                          std::pair{cmd.bounds.right(), cmd.bounds.bottom()}})
            {
                const auto p = placed * systems::leal::vector_math::Vector4<float>(cx, cy, 0.0f, 1.0f);
                if (!(p.w() > 1e-6f)) { behind = true; break; }
                lx = std::min(lx, p.x() / p.w()); hx = std::max(hx, p.x() / p.w());
                ly = std::min(ly, p.y() / p.w()); hy = std::max(hy, p.y() / p.w());
            }
            if (!behind) { x0 = lx; y0 = ly; x1 = hx; y1 = hy; }
        }
        x0 = std::floor(std::max({x0, clip.left(), 0.0f}));
        y0 = std::floor(std::max({y0, clip.top(), 0.0f}));
        x1 = std::ceil(std::min({x1, clip.right(), tw}));
        y1 = std::ceil(std::min({y1, clip.bottom(), th}));
        if (!(x1 > x0) || !(y1 > y0)) return;  // nothing of it shows
        const auto w = static_cast<uint32_t>(x1 - x0);
        const auto h = static_cast<uint32_t>(y1 - y0);

        auto backdrop = draw_backend_->createBackdropTexture(w, h);
        if (!backdrop)
        {
            draw_backend_->saveLayerComposite(std::move(layer), over, placed, clip, *rpe);
            return;
        }
        rpe->end();
        frame_encoder_->copyTextureToTexture(
            target, 0, GPU::Offset3D{static_cast<int32_t>(x0), static_cast<int32_t>(y0), 0},
            backdrop, 0, GPU::Offset3D{0, 0, 0}, GPU::Extent3D{w, h, 1});
        rpe = restartRenderPass(std::move(target_view));
        if (!rpe) return;
        // A new encoder: the backend's scissor cache starts over.
        draw_backend_->setViewportSize(viewport_width, viewport_height);
        draw_backend_->saveLayerBlendedComposite(std::move(layer), std::move(backdrop), x0, y0,
                                                 cmd, placed, clip, *rpe);
    }

    void Renderer::applyDrawSurfaceUpdate(
        const DrawSurfaceUpdateBeginCmd&                   cmd,
        const DrawList&                                    child_cmds,
        std::shared_ptr<campello_gpu::RenderPassEncoder>& rpe,
        std::shared_ptr<campello_gpu::TextureView>         target_view,
        float viewport_width,
        float viewport_height,
        float dpr)
    {
        if (!draw_backend_ || !frame_encoder_ || !cmd.target) return;
        if (child_cmds.empty() && !cmd.blit_source) return;

        const uint32_t tw = cmd.target->getWidth();
        const uint32_t th = cmd.target->getHeight();
        if (tw == 0 || th == 0) return;

        rpe->end();

        // Resize path: copy the previous (differently-sized) texture's
        // content into this one's top-left corner before drawing anything
        // else, so a RenderDrawSurface resize crops/extends the canvas
        // instead of wiping it — see DrawSurfaceUpdateBeginCmd's doc
        // comment. Must happen before beginOffscreenPass() below, since a
        // copy command can't be recorded inside an active render pass.
        if (cmd.blit_source)
        {
            const uint32_t sw = cmd.blit_source->getWidth();
            const uint32_t sh = cmd.blit_source->getHeight();
            const uint32_t copy_w = std::min(sw, tw);
            const uint32_t copy_h = std::min(sh, th);
            if (copy_w > 0 && copy_h > 0)
            {
                frame_encoder_->copyTextureToTexture(
                    cmd.blit_source, 0, GPU::Offset3D{0, 0, 0},
                    cmd.target, 0, GPU::Offset3D{0, 0, 0},
                    GPU::Extent3D{copy_w, copy_h, 1});
            }
        }

        // preserve_content = !clear_first: an ongoing stroke session only
        // submits the new segments since the last update, relying on the
        // texture's existing content (all previously baked strokes, or the
        // blit just performed above) being preserved rather than cleared —
        // see DrawSurfaceUpdateBeginCmd's doc comment.
        const auto prepared = prepareOffscreen(child_cmds, static_cast<float>(tw), static_cast<float>(th), dpr);
        auto surface_rpe = draw_backend_->beginOffscreenPass(
            cmd.target, *frame_encoder_, /*preserve_content=*/!cmd.clear_first);
        if (surface_rpe)
        {
            draw_backend_->setViewportSize(static_cast<float>(tw), static_cast<float>(th));

            auto surface_view = cmd.target->createView(draw_backend_->offscreenPixelFormat(), 1);
            flushDrawList(child_cmds, surface_rpe, surface_view,
                          static_cast<float>(tw), static_cast<float>(th), dpr,
                          /*backdrop_pass=*/false);
            surface_rpe->end();

            draw_backend_->setViewportSize(viewport_width, viewport_height);
        }
        forgetPrepared(prepared);

        // No composite step — unlike ShaderMask/ClipShape, the caller
        // displays cmd.target itself via a normal DrawImageCmd emitted
        // right after this bracket. Just resume the pass this call
        // interrupted.
        rpe = restartRenderPass(target_view);
    }

    // ------------------------------------------------------------------
    // Performance overlay — unified frame chart, matching Flutter
    // DevTools' "Flutter frames chart": one pair of adjacent bars per
    // frame (UI + raster), sharing a single chart area and a single
    // budget reference line at the panel's vertical midpoint (full panel
    // height == 2x the current display's refresh-rate budget, see
    // setDisplayRefreshHz()), with over-budget frames flagged in red.
    //
    // Each bar shows the *measured duration* of one frame phase, not how
    // often a frame was requested — see the build_sampler_/raster_sampler_
    // recordDuration() calls in buildFrame()/rasterFrame() for where these
    // are bracketed.
    // ------------------------------------------------------------------

    void Renderer::paintUnifiedFrameChart(
        PaintContext&                         ctx,
        const campello_gpu::FrameTimeSampler& build_sampler,
        const campello_gpu::FrameTimeSampler& raster_sampler,
        const campello_gpu::FrameTimeSampler& present_fps_sampler,
        float                                 chart_top,
        float                                 chart_w,
        float                                 panel_h,
        float                                 label_h,
        float                                 target_ms,
        float                                 max_ms,
        float                                 bar_w,
        int                                   max_frames)
    {
        const int   ui_total    = build_sampler.count();
        const int   raster_total = raster_sampler.count();
        const float ui_avg    = (ui_total > 0) ? build_sampler.averageMs() : 0.0f;
        const float raster_avg = (raster_total > 0) ? raster_sampler.averageMs() : 0.0f;

        // present_fps_sampler's average is an inter-frame *cadence* (ms
        // between successive presents), not a phase cost — invert it to
        // get an actual displayed frames-per-second. count() == 0 right
        // after a fresh start or an idle-gap reset() (see its doc comment
        // in renderer.hpp), so there's deliberately no fps to show yet.
        const int   fps_total = present_fps_sampler.count();
        const float fps_avg   = (fps_total > 0) ? 1000.0f / present_fps_sampler.averageMs() : 0.0f;

        // Only plot the most recent max_frames samples — the samplers
        // retain more history than that (kCapacity), so this lets the
        // chart show fewer, wider bars without discarding the rest of the
        // retained history (still reflected in the averages above).
        const int ui_n      = std::min(ui_total, max_frames);
        const int raster_n  = std::min(raster_total, max_frames);
        const int ui_skip     = ui_total - ui_n;
        const int raster_skip = raster_total - raster_n;

        // UI and raster colors mirror Flutter DevTools' frame chart (a
        // light blue/cyan UI bar, a purple raster bar); over-budget bars
        // are flagged red regardless of phase, same as DevTools' jank
        // overlay, so the color split (which phase dominates) is only
        // meaningful for frames within budget.
        const Color kUiColor     = Color::fromRGBA(0.30f, 0.70f, 0.90f, 1.0f);
        const Color kRasterColor = Color::fromRGBA(0.65f, 0.40f, 0.85f, 1.0f);
        const Color kJankColor   = Color::fromRGBA(0.90f, 0.20f, 0.20f, 1.0f);

        if (DebugFlags::performanceOverlayTextEnabled)
        {
            char fps_buf[8];
            if (fps_total > 0)
                std::snprintf(fps_buf, sizeof(fps_buf), "%.0f", fps_avg);
            else
                std::snprintf(fps_buf, sizeof(fps_buf), "--");

            char buf[112];
            std::snprintf(buf, sizeof(buf), "UI: %.1f ms   RASTER: %.1f ms   FPS: %s",
                          ui_avg, raster_avg, fps_buf);
            TextStyle style{Color::white(), 11.0f, {}};
            ctx.canvas().drawText(
                TextSpan{buf, style},
                Offset{6.0f, chart_top + 4.0f});
        }

        const float chart_bottom = chart_top + label_h + panel_h;

        const int   n      = std::max(ui_n, raster_n);
        // Each frame group is three equal segments: UI bar, raster bar,
        // then a blank segment of the same width before the next group —
        // so a frame's UI+RASTER pair reads as one visually adjacent
        // block, clearly separated from the next frame's pair.
        const float seg_w  = bar_w / 3.0f;

        for (int i = 0; i < n; ++i)
        {
            const float group_x = static_cast<float>(i) * bar_w;

            if (i < ui_n)
            {
                const float ms    = build_sampler.at(ui_skip + i);
                const float frac  = std::min(ms / max_ms, 1.0f);
                const float bar_h = frac * panel_h;
                const Color color = (ms > target_ms) ? kJankColor : kUiColor;
                ctx.canvas().drawRect(
                    Rect::fromLTWH(group_x, chart_bottom - bar_h, seg_w, bar_h),
                    Paint::filled(color));
            }

            if (i < raster_n)
            {
                const float ms    = raster_sampler.at(raster_skip + i);
                const float frac  = std::min(ms / max_ms, 1.0f);
                const float bar_h = frac * panel_h;
                const Color color = (ms > target_ms) ? kJankColor : kRasterColor;
                ctx.canvas().drawRect(
                    Rect::fromLTWH(group_x + seg_w, chart_bottom - bar_h, seg_w, bar_h),
                    Paint::filled(color));
            }

            // group_x + 2*seg_w .. group_x + 3*seg_w is the blank segment —
            // intentionally left undrawn so the background shows through.
        }

        // Single budget reference line at target_ms — with max_ms == 2 ×
        // target_ms (see paintPerformanceOverlay), this sits exactly at
        // the panel's vertical midpoint, so a bar filling the full panel
        // height represents 2 × target_ms (i.e. 30fps-equivalent cost).
        {
            const float line_y = chart_bottom - (target_ms / max_ms) * panel_h;
            ctx.canvas().drawRect(
                Rect::fromLTWH(0.0f, line_y, chart_w, 1.0f),
                Paint::filled(Color::fromRGBA(0.90f, 0.90f, 0.90f, 0.70f)));
        }
    }

    void Renderer::paintPerformanceOverlay(
        PaintContext& ctx,
        float         /*viewport_width*/,
        float         viewport_height)
    {
        constexpr float kPanelH = 90.0f;
        constexpr float kLabelH = 16.0f;
        constexpr float kTotalH = kLabelH + kPanelH;
        // Budget line tracks the *actual* display refresh rate (see
        // setDisplayRefreshHz()'s doc) rather than assuming 60Hz — a
        // window dragged onto a 144Hz monitor has a real ~6.9ms budget,
        // not 16.67ms, and the overlay should say so.
        const float kTargetMs = 1000.0f / display_refresh_hz_;
        // Full panel height represents 2x the target-rate budget, so the
        // single budget line sits at the panel's vertical midpoint — a bar
        // filling the whole panel is half-the-target-rate-equivalent cost.
        const float kMaxMs = 2.0f * kTargetMs;

        // Each frame group is three 4px segments — UI bar, raster bar,
        // blank gap — so a frame's UI+RASTER pair reads as one adjacent
        // block, clearly separated from the next frame's pair (see
        // paintUnifiedFrameChart). Show fewer, wider bars than the full
        // retained sample history (campello_gpu::FrameTimeSampler::
        // kCapacity, currently 64) — the samplers still retain the full
        // history for the averages shown in the label.
        constexpr float kSegmentW        = 4.0f;
        constexpr float kBarW            = 3.0f * kSegmentW;
        constexpr int   kDisplayedFrames = 20;
        constexpr float kOverlayW        = kBarW * static_cast<float>(kDisplayedFrames);

        const float oy = viewport_height - kTotalH;

        // Not a widget — this is painted directly by the Renderer outside
        // the widget tree, so it can't be wrapped in a SafeArea widget the
        // normal way. Applying the same insets manually here is the
        // equivalent: without it the overlay's bottom edge sits flush with
        // the physical screen edge, under the iOS home-indicator (or any
        // other platform's bottom system chrome).
        ctx.canvas().save();
        ctx.canvas().translate(view_insets_.left, -view_insets_.bottom);

        ctx.canvas().drawRect(
            Rect::fromLTWH(0.0f, oy, kOverlayW, kTotalH),
            Paint::filled(Color::fromRGBA(0.10f, 0.10f, 0.10f, 0.80f)));

        paintUnifiedFrameChart(ctx, build_sampler_, raster_sampler_, present_fps_sampler_, oy,
                               kOverlayW, kPanelH, kLabelH, kTargetMs, kMaxMs, kBarW,
                               kDisplayedFrames);

        ctx.canvas().restore();
    }

} // namespace systems::leal::campello_widgets
