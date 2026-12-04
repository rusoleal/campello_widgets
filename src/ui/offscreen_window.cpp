#include <campello_widgets/ui/offscreen_window.hpp>

#include <campello_widgets/ui/draw_backend_factory.hpp>
#include <campello_widgets/ui/frame_scheduler.hpp>
#include <campello_widgets/ui/pointer_dispatcher.hpp>
#include <campello_widgets/ui/post_frame_callbacks.hpp>
#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/renderer.hpp>
#include <campello_widgets/ui/ticker.hpp>
#include <campello_widgets/ui/view.hpp>
#include <campello_widgets/widgets/window.hpp>

#include <campello_gpu/constants/texture_type.hpp>
#include <campello_gpu/constants/texture_usage.hpp>
#include <campello_gpu/device.hpp>
#include <campello_gpu/texture.hpp>
#include <campello_gpu/texture_view.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace systems::leal::campello_widgets
{
    namespace GPU = campello_gpu;

    namespace
    {
        /// The device the app's windows draw with, if there is an app.
        std::shared_ptr<GPU::Device> appDevice()
        {
            if (auto* windowing = PlatformWindowing::instance())
                if (auto device = windowing->device()) return device;
            if (View* primary = View::primary())
                if (Renderer* renderer = primary->renderer()) return renderer->sharedDevice();
            return nullptr;
        }
    }

    std::shared_ptr<WindowController> OffscreenWindow::create(
        const OffscreenWindowOptions& options, std::shared_ptr<GPU::Device> device)
    {
        if (!device) device = appDevice();
        if (!device) device = GPU::Device::createDefaultDevice(nullptr);
        if (!device) return nullptr;
        std::unique_ptr<OffscreenWindow> window(new OffscreenWindow(options, std::move(device)));
        return WindowController::adopt(std::move(window));
    }

    OffscreenWindow* OffscreenWindow::of(const WindowController& controller) noexcept
    {
        return dynamic_cast<OffscreenWindow*>(controller.platformWindow());
    }

    OffscreenWindow::OffscreenWindow(const OffscreenWindowOptions& options, std::shared_ptr<GPU::Device> device)
        : options_(options)
        , device_(std::move(device))
        , view_(std::make_unique<View>())
        , alive_(std::make_shared<bool>(true))
    {
        options_.ring_size          = std::max(1, options_.ring_size);
        options_.device_pixel_ratio = options_.device_pixel_ratio > 0.0f ? options_.device_pixel_ratio : 1.0f;

        if (options_.frames != OffscreenWindowOptions::Frames::manual)
            view_->setFrameRequestCallback([this] { scheduleFrame(); });

        if (options_.frames == OffscreenWindowOptions::Frames::every_tick)
        {
            if (auto* ticker = TickerScheduler::active())
                ticker_id_ = ticker->subscribe([this](uint64_t) {
                    // A tick runs inside some window's buildFrame(): draw on
                    // the next turn instead of re-entering the pipeline.
                    if (renderer_) renderer_->forceRefresh();
                    scheduleFrame();
                });
        }
    }

    OffscreenWindow::~OffscreenWindow()
    {
        *alive_ = false;
        if (ticker_id_ != 0)
            if (auto* ticker = TickerScheduler::active()) ticker->unsubscribe(ticker_id_);
        view_->setFrameRequestCallback(nullptr);
        view_->setRenderer(nullptr);
        renderer_.reset();
    }

    void OffscreenWindow::setRootRenderBox(std::shared_ptr<RenderBox> root)
    {
        retireRenderer();
        root_ = std::move(root);
        view_->pointerDispatcher().setRoot(root_);
        if (!root_) return;

        renderer_ = std::make_shared<Renderer>(device_, root_, options_.clear_color);
        auto backend = createDrawBackend(device_, options_.clear_color, options_.format);
        if (!backend)
        {
            std::fprintf(stderr, "[campello_widgets] OffscreenWindow: no draw backend on this platform\n");
            renderer_.reset();
            return;
        }
        renderer_->setDrawBackend(std::move(backend));
        renderer_->setDevicePixelRatio(options_.device_pixel_ratio);
        view_->setRenderer(renderer_.get());
        view_->requestFrame();
    }

    void OffscreenWindow::retireRenderer()
    {
        view_->setRenderer(nullptr);
        if (!renderer_) return;
        // Called from inside a build (the Window widget swapping its child):
        // a renderer's destructor waits for the GPU, which on the web yields
        // to the browser and lets other tasks run mid-build. Released on the
        // next UI-thread turn instead, as the web canvas does with its own.
        auto retired = std::move(renderer_);
        if (auto* windowing = PlatformWindowing::instance())
            windowing->postTask([retired]() mutable { retired.reset(); });
    }

    void OffscreenWindow::setSize(Size logical_size)
    {
        if (logical_size.width == options_.size.width && logical_size.height == options_.size.height) return;
        options_.size = logical_size;
        if (auto callback = on_metrics_changed) callback();
        view_->requestFrame();
    }

    WindowMetrics OffscreenWindow::metrics() const
    {
        WindowMetrics m;
        m.logical_size       = options_.size;
        m.device_pixel_ratio = options_.device_pixel_ratio;
        return m;
    }

    void OffscreenWindow::requestClose()
    {
        // Asynchronous, like a native close button: the handler may destroy us.
        std::weak_ptr<bool> alive = alive_;
        auto task = [this, alive] {
            if (auto a = alive.lock(); a && *a)
                if (auto callback = on_close_requested) callback();
        };
        if (auto* windowing = PlatformWindowing::instance()) windowing->postTask(std::move(task));
        else task();
    }

    void OffscreenWindow::scheduleFrame()
    {
        if (options_.frames == OffscreenWindowOptions::Frames::manual) return;
        if (frame_pending_) return;
        frame_pending_ = true;
        queueFrame();
    }

    void OffscreenWindow::queueFrame()
    {
        // Drawn at the end of the app's next frame, inside the platform's own
        // frame callback: the only place where drawing may wait for the GPU
        // on every platform (on the web, waiting yields to the browser, which
        // a task posted with setTimeout must not do while a frame may run).
        // Without an app (a headless process) nothing pumps frames: the
        // frame stays pending until renderFrame().
        std::weak_ptr<bool> alive = alive_;
        PostFrameCallbacks::schedule([this, alive] {
            if (auto a = alive.lock(); !a || !*a) return;
            if (!frame_pending_) return;      // drawn meanwhile by renderFrame()
            if (rendering_) { queueFrame(); return; }  // our own frame's callbacks
            renderFrame(options_.frames == OffscreenWindowOptions::Frames::every_tick);
        });
        if (View* primary = View::primary()) primary->requestFrame();
        else FrameScheduler::scheduleFrame();
    }

    uint32_t OffscreenWindow::physicalWidth() const noexcept
    {
        return static_cast<uint32_t>(std::lround(options_.size.width * options_.device_pixel_ratio));
    }

    uint32_t OffscreenWindow::physicalHeight() const noexcept
    {
        return static_cast<uint32_t>(std::lround(options_.size.height * options_.device_pixel_ratio));
    }

    void OffscreenWindow::ensureTargets(uint32_t width, uint32_t height)
    {
        if (width == target_width_ && height == target_height_ && !targets_.empty()) return;
        targets_.clear();
        target_width_  = width;
        target_height_ = height;
        const auto usage = static_cast<GPU::TextureUsage>(
            static_cast<int>(GPU::TextureUsage::renderTarget) |
            static_cast<int>(GPU::TextureUsage::textureBinding) |
            static_cast<int>(GPU::TextureUsage::copySrc));
        for (int i = 0; i < options_.ring_size; ++i)
        {
            Target target;
            target.texture = device_->createTexture(GPU::TextureType::tt2d, options_.format,
                                                    width, height, 1, 1, 1, usage);
            if (!target.texture) { targets_.clear(); return; }
            target.view = target.texture->createView(options_.format, 1);
            if (!target.view) { targets_.clear(); return; }
            targets_.push_back(std::move(target));
        }
    }

    bool OffscreenWindow::renderFrame(bool force)
    {
        if (!renderer_ || rendering_) return false;
        const uint32_t width  = physicalWidth();
        const uint32_t height = physicalHeight();
        if (width == 0 || height == 0) return false;
        ensureTargets(width, height);
        if (targets_.empty()) return false;

        rendering_     = true;
        frame_pending_ = false;
        // We may be drawing inside another window's frame (a post-frame
        // callback): give it back its renderer afterwards.
        Renderer* outer = detail::currentRenderer().load(std::memory_order_acquire);
        if (force) renderer_->forceRefresh();
        renderer_->setDevicePixelRatio(options_.device_pixel_ratio);
        auto package = renderer_->buildFrame(static_cast<float>(width), static_cast<float>(height));
        bool drawn = false;
        if (package)
        {
            const Target& target = targets_[static_cast<size_t>(frame_count_ % targets_.size())];
            package->target       = target.view;
            // Each ring texture holds an older frame: draw this one whole.
            package->clear_target = true;
            drawn = renderer_->rasterFrame(*package);
            if (drawn)
            {
                last_frame_ = OffscreenFrame{target.texture, frame_count_, width, height};
                has_frame_  = true;
                ++frame_count_;
            }
        }
        detail::currentRenderer().store(outer, std::memory_order_release);
        rendering_ = false;
        if (drawn)
            if (auto callback = on_frame) callback(last_frame_);
        return drawn;
    }

} // namespace systems::leal::campello_widgets
