#include <campello_widgets/testing/widget_tester.hpp>

#include <campello_widgets/ui/box_constraints.hpp>
#include <campello_widgets/ui/draw_backend_factory.hpp>
#include <campello_widgets/ui/focus_manager.hpp>
#include <campello_widgets/ui/frame_package.hpp>
#include <campello_widgets/ui/gesture_constants.hpp>
#include <campello_widgets/ui/key.hpp>
#include <campello_widgets/ui/paint_context.hpp>
#include <campello_widgets/ui/platform_windowing.hpp>
#include <campello_widgets/ui/pointer_dispatcher.hpp>
#include <campello_widgets/ui/post_frame_callbacks.hpp>
#include <campello_widgets/ui/microtask.hpp>
#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/render_object.hpp>
#include <campello_widgets/ui/renderer.hpp>
#include <campello_widgets/ui/text_input_manager.hpp>
#include <campello_widgets/ui/thread_checker.hpp>
#include <campello_widgets/ui/ticker.hpp>
#include <campello_widgets/ui/view.hpp>
#include <campello_widgets/widgets/media_query.hpp>
#include <campello_widgets/widgets/render_object_element.hpp>
#include <campello_widgets/widgets/text.hpp>

#include <campello_gpu/buffer.hpp>
#include <campello_gpu/command_encoder.hpp>
#include <campello_gpu/device.hpp>
#include <campello_gpu/fence.hpp>
#include <campello_gpu/texture.hpp>
#include <campello_gpu/texture_view.hpp>
#include <campello_gpu/constants/buffer_usage.hpp>
#include <campello_gpu/constants/pixel_format.hpp>
#include <campello_gpu/constants/texture_type.hpp>
#include <campello_gpu/constants/texture_usage.hpp>

#include <cassert>
#include <cmath>
#include <cstdio>

namespace systems::leal::campello_widgets::testing
{
    namespace GPU = campello_gpu;

    namespace
    {
        // The fake clock behind currentMonotonicMs(). Starts far from 0, which
        // some code treats as "no time yet".
        constexpr uint64_t kClockStartMs = 1'000'000;
        uint64_t       g_now_ms  = kClockStartMs;
        WidgetTester*  g_current = nullptr;

        uint64_t fakeClock() { return g_now_ms; }
    }

    // A run loop for postTask(), drained by pump(). No native windows.
    class WidgetTester::Windowing final : public PlatformWindowing
    {
    public:
        std::unique_ptr<PlatformWindow> createWindow(const WindowOptions&) override { return nullptr; }
        void postTask(std::function<void()> task) override { if (task) tasks.push_back(std::move(task)); }
        std::vector<std::function<void()>> tasks;
    };

    WidgetTester::WidgetTester(Size size, float device_pixel_ratio)
        : size_(size)
        , dpr_(device_pixel_ratio > 0.0f ? device_pixel_ratio : 1.0f)
    {
        assert(!g_current && "one WidgetTester at a time");
        g_current = this;
        g_now_ms  = kClockStartMs;
        setMonotonicClockForTesting(&fakeClock);
        ThreadChecker::instance().bindToCurrentThread();

        view_ = std::make_unique<View>();
        view_->makePrimary();

        ticker_          = std::make_unique<TickerScheduler>();
        previous_ticker_ = TickerScheduler::active();
        TickerScheduler::setActive(ticker_.get());

        windowing_          = std::make_unique<Windowing>();
        previous_windowing_ = PlatformWindowing::instance();
        PlatformWindowing::setInstance(windowing_.get());
    }

    WidgetTester::~WidgetTester()
    {
        if (root_element_)
        {
            View::Scope scope(view_.get());
            root_element_->unmount();
            root_element_.reset();
        }
        runTasks();  // deferred teardown (window destroy, retired renderers)
        view_->setRenderer(nullptr);
        renderer_.reset();
        view_->pointerDispatcher().setRoot(nullptr);
        root_box_.reset();

        PlatformWindowing::setInstance(static_cast<PlatformWindowing*>(previous_windowing_));
        windowing_.reset();
        TickerScheduler::setActive(previous_ticker_);
        ticker_.reset();
        view_.reset();
        device_.reset();
        setMonotonicClockForTesting(nullptr);
        g_current = nullptr;
    }

    uint64_t WidgetTester::nowMs() const noexcept { return g_now_ms; }

    void WidgetTester::setSize(Size size) { size_ = size; }

    // ----------------------------------------------------------------------
    // Frames
    // ----------------------------------------------------------------------

    void WidgetTester::pumpWidget(WidgetRef root)
    {
        MediaQueryData media;
        media.logical_size       = size_;
        media.device_pixel_ratio = dpr_;
        auto wrapped = std::make_shared<MediaQuery>(media, std::move(root));
        {
            View::Scope scope(view_.get());
            if (root_element_)
            {
                root_element_->update(wrapped);
            }
            else
            {
                root_element_ = wrapped->createElement();
                root_element_->mount(nullptr);
            }
        }
        pump();
    }

    void WidgetTester::pump(std::chrono::milliseconds elapsed)
    {
        g_now_ms += static_cast<uint64_t>(std::max<int64_t>(0, elapsed.count()));
        const uint64_t now = g_now_ms;
        View::Scope scope(view_.get());

        // What Renderer::buildFrame() does, without a GPU.
        view_->pointerDispatcher().tick(now);
        ticker_->tick(now);
        runTasks();
        Microtasks::drain();
        Element::buildScope();
        syncRoot();
        layoutAndPaint();
        PostFrameCallbacks::runPending();
        runTasks();
    }

    bool WidgetTester::pumpAndSettle(std::chrono::milliseconds step, std::chrono::milliseconds timeout)
    {
        pump();
        std::chrono::milliseconds waited{0};
        while (hasPendingWork())
        {
            if (waited >= timeout) return false;
            pump(step);
            waited += step;
        }
        return true;
    }

    bool WidgetTester::hasPendingWork() const
    {
        // Not frame requests: a focused text field asks for frames forever
        // (its cursor blinks), which would never settle.
        return ticker_->hasListeners() || !windowing_->tasks.empty() || Microtasks::hasPending() ||
               Element::hasDirtyElements() ||
               (root_box_ && root_box_->needsLayout());
    }

    void WidgetTester::runTasks()
    {
        // Tasks may post more; a bounded number of rounds keeps a task that
        // re-posts itself from hanging the test.
        for (int round = 0; round < 8 && !windowing_->tasks.empty(); ++round)
        {
            auto pending = std::move(windowing_->tasks);
            windowing_->tasks.clear();
            for (auto& task : pending) task();
        }
    }

    void WidgetTester::syncRoot()
    {
        std::shared_ptr<RenderBox> box;
        if (root_element_)
            if (auto* roe = root_element_->findDescendantRenderObjectElement())
                box = std::dynamic_pointer_cast<RenderBox>(roe->sharedRenderObject());
        if (box == root_box_) return;
        root_box_ = std::move(box);
        view_->pointerDispatcher().setRoot(root_box_);
    }

    void WidgetTester::layoutAndPaint()
    {
        painted_.clear();
        if (!root_box_) return;
        root_box_->layout(BoxConstraints::tight(size_.width, size_.height));

        // Every object repainted, so the recorded bounds are complete (a
        // repaint boundary would otherwise replay a clean subtree unvisited).
        std::function<void(RenderBox*)> markAll = [&markAll](RenderBox* node) {
            if (!node) return;
            node->markNeedsPaint();
            node->visitRenderChildren(markAll);
        };
        markAll(root_box_.get());

        detail::PaintObserver observer = [this](const RenderObject& object, const Rect& bounds) {
            painted_[&object] = bounds;
        };
        detail::setPaintObserver(&observer);
        PaintContext context(size_.width, size_.height);
        root_box_->paint(context, Offset::zero());
        detail::setPaintObserver(nullptr);
    }

    // ----------------------------------------------------------------------
    // Finding
    // ----------------------------------------------------------------------

    std::vector<Element*> WidgetTester::findAllWhere(const std::function<bool(const Element&)>& match) const
    {
        std::vector<Element*> found;
        std::function<void(Element*)> visit = [&](Element* e) {
            if (!e) return;
            if (match(*e)) found.push_back(e);
            e->visitChildren(visit);
        };
        visit(root_element_.get());
        return found;
    }

    Element* WidgetTester::findWhere(const std::function<bool(const Element&)>& match) const
    {
        Element* found = nullptr;
        std::function<void(Element*)> visit = [&](Element* e) {
            if (!e || found) return;
            if (match(*e)) { found = e; return; }
            e->visitChildren(visit);
        };
        visit(root_element_.get());
        return found;
    }

    Element* WidgetTester::findByKey(const Key& key) const
    {
        return findWhere([&key](const Element& e) {
            const auto& k = e.widget().key;
            return k && k->equals(key);
        });
    }

    Element* WidgetTester::findText(std::string_view text) const
    {
        return findWhere([text](const Element& e) {
            const auto* t = dynamic_cast<const Text*>(&e.widget());
            return t && t->span.text == text;
        });
    }

    RenderBox* WidgetTester::renderBoxOf(const Element* element)
    {
        if (!element) return nullptr;
        auto* roe = const_cast<Element*>(element)->findDescendantRenderObjectElement();
        return roe ? dynamic_cast<RenderBox*>(roe->renderObject()) : nullptr;
    }

    std::optional<Rect> WidgetTester::rectOf(const Element* element) const
    {
        const RenderBox* box = renderBoxOf(element);
        if (!box) return std::nullopt;
        auto it = painted_.find(box);
        if (it == painted_.end()) return std::nullopt;
        return it->second;
    }

    Offset WidgetTester::centerOf(const Element* element) const
    {
        const auto rect = rectOf(element);
        if (!rect) return {-1.0f, -1.0f};
        return {rect->x + rect->width * 0.5f, rect->y + rect->height * 0.5f};
    }

    // ----------------------------------------------------------------------
    // Input
    // ----------------------------------------------------------------------

    PointerEvent WidgetTester::pointerEvent(PointerEventKind kind, Offset at) const
    {
        PointerEvent e;
        e.kind         = kind;
        e.position     = at;
        e.device_kind  = pointer_kind;
        e.pointer_id   = pointer_kind == PointerDeviceKind::mouse ? 0 : next_pointer_;
        e.pressure     = 1.0f;
        e.timestamp_ms = g_now_ms;
        return e;
    }

    void WidgetTester::sendPointerEvent(PointerEvent event)
    {
        if (event.timestamp_ms == 0) event.timestamp_ms = g_now_ms;
        View::Scope scope(view_.get());
        view_->pointerDispatcher().handlePointerEvent(event);
    }

    void WidgetTester::tap(Offset at)
    {
        sendPointerEvent(pointerEvent(PointerEventKind::down, at));
        sendPointerEvent(pointerEvent(PointerEventKind::up, at));
        ++next_pointer_;
    }

    bool WidgetTester::tap(const Element* element)
    {
        if (!rectOf(element)) return false;
        tap(centerOf(element));
        return true;
    }

    void WidgetTester::longPress(Offset at)
    {
        sendPointerEvent(pointerEvent(PointerEventKind::down, at));
        pump(std::chrono::milliseconds(kLongPressMs + 1));
        sendPointerEvent(pointerEvent(PointerEventKind::up, at));
        ++next_pointer_;
    }

    void WidgetTester::drag(Offset from, Offset delta, int steps)
    {
        steps = std::max(1, steps);
        sendPointerEvent(pointerEvent(PointerEventKind::down, from));
        for (int i = 1; i <= steps; ++i)
        {
            pump(std::chrono::milliseconds(16));
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            sendPointerEvent(pointerEvent(PointerEventKind::move,
                                          {from.x + delta.x * t, from.y + delta.y * t}));
        }
        sendPointerEvent(pointerEvent(PointerEventKind::up, {from.x + delta.x, from.y + delta.y}));
        ++next_pointer_;
    }

    bool WidgetTester::drag(const Element* element, Offset delta, int steps)
    {
        if (!rectOf(element)) return false;
        drag(centerOf(element), delta, steps);
        return true;
    }

    void WidgetTester::hover(Offset at)
    {
        PointerEvent e;
        e.kind         = PointerEventKind::move;
        e.position     = at;
        e.device_kind  = PointerDeviceKind::mouse;
        e.pressure     = 0.0f;
        e.timestamp_ms = g_now_ms;
        sendPointerEvent(e);
    }

    void WidgetTester::scroll(Offset at, Offset delta)
    {
        PointerEvent e;
        e.kind           = PointerEventKind::scroll;
        e.position       = at;
        e.device_kind    = PointerDeviceKind::mouse;
        e.pressure       = 0.0f;
        e.scroll_delta_x = delta.x;
        e.scroll_delta_y = delta.y;
        e.timestamp_ms   = g_now_ms;
        sendPointerEvent(e);
    }

    void WidgetTester::pinch(Offset at, float scale, float rotation, int steps)
    {
        steps = std::max(1, steps);
        auto send = [&](ScrollPhase phase, float s, float r) {
            PointerEvent e;
            e.kind           = PointerEventKind::pinch;
            e.position       = at;
            e.device_kind    = PointerDeviceKind::trackpad;
            e.pressure       = 0.0f;
            e.scroll_phase   = phase;
            e.pinch_scale    = s;
            e.pinch_rotation = r;
            e.timestamp_ms   = g_now_ms;
            sendPointerEvent(e);
        };
        send(ScrollPhase::began, 1.0f, 0.0f);
        const float each = std::pow(scale, 1.0f / float(steps));
        for (int i = 0; i < steps; ++i)
        {
            send(ScrollPhase::update, each, rotation / float(steps));
            pump(std::chrono::milliseconds{16});
        }
        send(ScrollPhase::ended, 1.0f, 0.0f);
    }

    void WidgetTester::sendKeyEvent(const KeyEvent& event)
    {
        View::Scope scope(view_.get());
        view_->focusManager().handleKeyEvent(event);
    }

    void WidgetTester::sendKey(KeyCode key, uint32_t modifiers, uint32_t character)
    {
        KeyEvent e;
        e.key_code  = key;
        e.modifiers = modifiers;
        e.character = character;
        e.kind      = KeyEventKind::down;
        sendKeyEvent(e);
        e.kind = KeyEventKind::up;
        sendKeyEvent(e);
    }

    bool WidgetTester::enterText(std::string_view utf8)
    {
        View::Scope scope(view_.get());
        return view_->textInputManager().insertText(utf8);
    }

    // ----------------------------------------------------------------------
    // Pixels
    // ----------------------------------------------------------------------

    void WidgetTester::setDevice(std::shared_ptr<GPU::Device> device)
    {
        view_->setRenderer(nullptr);
        renderer_.reset();
        renderer_root_ = nullptr;
        device_        = std::move(device);
    }

    std::optional<TestImage> WidgetTester::renderToImage(Color background)
    {
        if (!root_box_) return std::nullopt;
        if (!device_) device_ = GPU::Device::createDefaultDevice(nullptr);
        if (!device_) return std::nullopt;

        constexpr auto kFormat = GPU::PixelFormat::bgra8unorm;
        const bool same_background = renderer_background_.r == background.r && renderer_background_.g == background.g &&
                                     renderer_background_.b == background.b && renderer_background_.a == background.a;
        if (!renderer_ || renderer_root_ != root_box_.get() || !same_background)
        {
            view_->setRenderer(nullptr);
            renderer_ = std::make_shared<Renderer>(device_, root_box_, background);
            auto backend = createDrawBackend(device_, background, kFormat);
            if (!backend) { renderer_.reset(); return std::nullopt; }
            renderer_->setDrawBackend(std::move(backend));
            renderer_->setDevicePixelRatio(dpr_);
            view_->setRenderer(renderer_.get());
            renderer_root_       = root_box_.get();
            renderer_background_ = background;
        }

        const auto width  = static_cast<uint32_t>(std::lround(size_.width * dpr_));
        const auto height = static_cast<uint32_t>(std::lround(size_.height * dpr_));
        if (width == 0 || height == 0) return std::nullopt;

        auto texture = device_->createTexture(GPU::TextureType::tt2d, kFormat, width, height, 1, 1, 1,
            static_cast<GPU::TextureUsage>(static_cast<int>(GPU::TextureUsage::renderTarget) |
                                           static_cast<int>(GPU::TextureUsage::copySrc)));
        if (!texture) return std::nullopt;
        auto target = texture->createView(kFormat, 1);
        const uint64_t bytes_per_row = (static_cast<uint64_t>(width) * 4 + 255) / 256 * 256;
        auto buffer = device_->createBuffer(bytes_per_row * height, static_cast<GPU::BufferUsage>(
            static_cast<int>(GPU::BufferUsage::mapRead) | static_cast<int>(GPU::BufferUsage::copyDst)));
        auto fence = device_->createFence();
        if (!target || !buffer || !fence) return std::nullopt;

        renderer_->forceRefresh();
        auto package = renderer_->buildFrame(static_cast<float>(width), static_cast<float>(height));
        if (!package) return std::nullopt;
        package->target       = target;
        package->clear_target = true;
        package->fence        = fence;
        package->after_draw.push_back([texture, buffer, bytes_per_row](GPU::CommandEncoder& encoder) {
            encoder.copyTextureToBuffer(texture, 0, 0, buffer, 0, bytes_per_row);
        });
        if (!renderer_->rasterFrame(*package)) return std::nullopt;
        fence->wait();

        std::vector<uint8_t> bytes(static_cast<size_t>(bytes_per_row * height));
        if (!buffer->download(0, bytes.size(), bytes.data())) return std::nullopt;

        TestImage image;
        image.width  = width;
        image.height = height;
        image.rgba.resize(static_cast<size_t>(width) * height * 4);
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x)
            {
                const uint8_t* s = bytes.data() + y * bytes_per_row + x * 4;
                uint8_t*       d = image.rgba.data() + (static_cast<size_t>(y) * width + x) * 4;
                d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3];
            }
        return image;
    }

} // namespace systems::leal::campello_widgets::testing
