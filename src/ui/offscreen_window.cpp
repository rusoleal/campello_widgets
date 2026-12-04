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

#include <campello_gpu/buffer.hpp>
#include <campello_gpu/command_encoder.hpp>
#include <campello_gpu/fence.hpp>
#include <campello_gpu/constants/buffer_usage.hpp>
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

    struct OffscreenWindow::Readback
    {
        enum class State { free, gpu, reading };
        std::shared_ptr<GPU::Buffer> buffer;
        std::shared_ptr<GPU::Fence>  fence;
        std::vector<uint8_t>         bytes;
        uint32_t width = 0, height = 0, bytes_per_row = 0;
        GPU::PixelFormat format = GPU::PixelFormat::bgra8unorm;
        uint64_t index = 0;
        State    state = State::free;
    };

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

        // Frees the slots of frames the GPU has finished.
        if (!in_flight_.empty()) pollPixels();

        rendering_     = true;
        frame_pending_ = false;
        // We may be drawing inside another window's frame (a post-frame
        // callback): give it back its renderer afterwards.
        Renderer* outer = detail::currentRenderer().load(std::memory_order_acquire);
        if (force) renderer_->forceRefresh();
        renderer_->setDevicePixelRatio(options_.device_pixel_ratio);
        auto package = renderer_->buildFrame(static_cast<float>(width), static_cast<float>(height));
        bool drawn = false;
        std::shared_ptr<Readback> readback;
        if (package)
        {
            const Target& target = targets_[static_cast<size_t>(frame_count_ % targets_.size())];
            package->target       = target.view;
            // Each ring texture holds an older frame: draw this one whole.
            package->clear_target = true;
            if (on_pixels)
            {
                readback = freeReadback(width, height);
                if (readback)
                {
                    // Recorded in the frame's own command buffer: no second
                    // submission, and the fence covers drawing and copy.
                    auto texture = target.texture;
                    auto buffer  = readback->buffer;
                    const uint64_t bytes_per_row = readback->bytes_per_row;
                    package->after_draw.push_back([texture, buffer, bytes_per_row](GPU::CommandEncoder& encoder) {
                        encoder.copyTextureToBuffer(texture, 0, 0, buffer, 0, bytes_per_row);
                    });
                    package->fence = readback->fence;
                }
                else
                {
                    ++dropped_frames_;
                }
            }
            drawn = renderer_->rasterFrame(*package);
            if (drawn)
            {
                last_frame_ = OffscreenFrame{target.texture, frame_count_, width, height};
                has_frame_  = true;
                if (readback)
                {
                    readback->index = frame_count_;
                    readback->state = Readback::State::gpu;
                    in_flight_.push_back(readback);
                }
                ++frame_count_;
            }
        }
        detail::currentRenderer().store(outer, std::memory_order_release);
        rendering_ = false;
        if (drawn)
            if (auto callback = on_frame) callback(last_frame_);
        if (!in_flight_.empty()) schedulePoll();
        return drawn;
    }

    // ------------------------------------------------------------------
    // Readback (on_pixels)
    // ------------------------------------------------------------------


    std::shared_ptr<OffscreenWindow::Readback> OffscreenWindow::freeReadback(uint32_t width, uint32_t height)
    {
        // Staging buffers for another size or format are dropped once free;
        // one still in use stays alive in its own callbacks until it is.
        std::erase_if(readbacks_, [&](const std::shared_ptr<Readback>& r) {
            return r->state == Readback::State::free &&
                   (r->width != width || r->height != height || r->format != options_.format);
        });
        for (auto& r : readbacks_)
            if (r->state == Readback::State::free) return r;
        if (static_cast<int>(readbacks_.size()) >= options_.ring_size) return nullptr;

        const uint32_t texel_bytes = GPU::getPixelFormatBlockBytes(options_.format);
        if (texel_bytes == 0) return nullptr;
        // 256: the row alignment WebGPU and Direct3D 12 require for copies.
        const uint64_t bytes_per_row = (static_cast<uint64_t>(width) * texel_bytes + 255) / 256 * 256;
        auto r = std::make_shared<Readback>();
        r->width         = width;
        r->height        = height;
        r->format        = options_.format;
        r->bytes_per_row = static_cast<uint32_t>(bytes_per_row);
        r->buffer        = device_->createBuffer(bytes_per_row * height, static_cast<GPU::BufferUsage>(
            static_cast<int>(GPU::BufferUsage::mapRead) | static_cast<int>(GPU::BufferUsage::copyDst)));
        r->fence         = device_->createFence();
        if (!r->buffer || !r->fence) return nullptr;
        r->bytes.resize(static_cast<size_t>(bytes_per_row * height));
        readbacks_.push_back(r);
        return r;
    }

    void OffscreenWindow::pollPixels(bool wait)
    {
        while (!in_flight_.empty())
        {
            auto r = in_flight_.front();
            if (!r->fence->isSignaled())
            {
                if (!wait) break;
                r->fence->wait();
            }
            in_flight_.pop_front();
            r->state = Readback::State::reading;

            std::weak_ptr<bool> alive = alive_;
            auto deliver = [this, alive, r](bool ok) {
                r->state = Readback::State::free;
                if (auto a = alive.lock(); !a || !*a || !ok) return;
                if (auto callback = on_pixels)
                {
                    OffscreenPixels pixels;
                    pixels.data          = r->bytes.data();
                    pixels.width         = r->width;
                    pixels.height        = r->height;
                    pixels.bytes_per_row = r->bytes_per_row;
                    pixels.format        = r->format;
                    pixels.index         = r->index;
                    callback(pixels);
                }
            };
            // The fence is signaled, so this does not wait for the GPU: on
            // Metal and Vulkan it copies from mapped memory and calls back
            // at once; on WebGPU the mapping resolves on the event loop.
            // `wait` maps synchronously instead (on WebGPU it yields).
            if (wait) deliver(r->buffer->download(0, r->bytes.size(), r->bytes.data()));
            else      r->buffer->downloadAsync(0, r->bytes.size(), r->bytes.data(), deliver);
        }
    }

    void OffscreenWindow::schedulePoll()
    {
        // Pixels must arrive even when no new frame is drawn: poll at the end
        // of the app's next frames while readbacks are in flight.
        if (poll_scheduled_) return;
        poll_scheduled_ = true;
        std::weak_ptr<bool> alive = alive_;
        PostFrameCallbacks::schedule([this, alive] {
            if (auto a = alive.lock(); !a || !*a) return;
            poll_scheduled_ = false;
            if (rendering_) { schedulePoll(); return; }
            pollPixels();
            if (!in_flight_.empty()) schedulePoll();
        });
        if (View* primary = View::primary()) primary->requestFrame();
        else FrameScheduler::scheduleFrame();
    }

} // namespace systems::leal::campello_widgets
