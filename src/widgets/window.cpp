#include <campello_widgets/widgets/window.hpp>
#include <campello_widgets/widgets/media_query.hpp>
#include <campello_widgets/widgets/overlay.hpp>
#include <campello_widgets/widgets/inherited_widget.hpp>
#include <campello_widgets/widgets/navigator.hpp>
#include <campello_widgets/widgets/pages.hpp>
#include <campello_widgets/widgets/stateless_widget.hpp>
#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/render_sized_box.hpp>
#include <campello_widgets/ui/view.hpp>

#include <algorithm>
#include <utility>

namespace systems::leal::campello_widgets
{

    namespace
    {
        /// The window's child, for its root route's page (WindowContentSlot).
        class WindowContent : public InheritedWidget
        {
        public:
            WidgetRef content;

            WindowContent(WidgetRef c, WidgetRef navigator) : content(std::move(c)) { child = std::move(navigator); }

            bool updateShouldNotify(const InheritedWidget& old) const override
            {
                return content != static_cast<const WindowContent&>(old).content;
            }
        };

        /// The root route's page: the window's child, rebuilt when it changes.
        class WindowContentSlot : public StatelessWidget
        {
        public:
            WidgetRef build(BuildContext& ctx) const override
            {
                const auto* window = ctx.dependOnInheritedWidgetOfExactType<WindowContent>();
                return window ? window->content : nullptr;
            }
        };

        /// The root Navigator (Flutter's WidgetsApp has one), its first route the window's child.
        WidgetRef makeRootNavigator()
        {
            auto page = std::make_shared<WindowContentSlot>();
            auto route = std::make_shared<PageRouteBuilder<>>(
                [page](BuildContext&, std::shared_ptr<AnimationController>, std::shared_ptr<AnimationController>) -> WidgetRef {
                    return page;
                },
                RouteSettings{"/", {}});
            auto navigator           = std::make_shared<Navigator>();
            navigator->initial_route = std::move(route);
            return navigator;
        }
    }
    // ======================================================================
    // WindowController
    // ======================================================================

    namespace
    {
        // Live controllers, for forView() and finding a window's owner.
        std::vector<WindowController*>& liveControllers()
        {
            static std::vector<WindowController*> controllers;
            return controllers;
        }

        WindowController::MainWindowClose g_main_window_close = WindowController::MainWindowClose::quit_app;
        WindowController::QuitRequestHandler g_quit_request_handler;
        bool g_asking_to_quit = false;
    }

    WindowController* WindowController::forView(const View* view) noexcept
    {
        if (!view) return nullptr;
        for (WindowController* c : liveControllers())
            if (c->view() == view) return c;
        return nullptr;
    }

    void WindowController::setMainWindowClosePolicy(MainWindowClose policy) noexcept
    {
        g_main_window_close = policy;
    }

    WindowController::MainWindowClose WindowController::mainWindowClosePolicy() noexcept
    {
        return g_main_window_close;
    }

    void WindowController::setQuitRequestHandler(QuitRequestHandler handler)
    {
        g_quit_request_handler = std::move(handler);
    }

    bool WindowController::confirmQuit()
    {
        if (!g_quit_request_handler) return true;
        if (g_asking_to_quit) return false;
        struct Asking
        {
            Asking() { g_asking_to_quit = true; }
            ~Asking() { g_asking_to_quit = false; }
        } asking;
        // A copy: the handler may replace itself.
        const QuitRequestHandler handler = g_quit_request_handler;
        return handler();
    }

    std::shared_ptr<WindowController> WindowController::create(const WindowOptions& options)
    {
        auto* windowing = PlatformWindowing::instance();
        if (!windowing) return nullptr;
        auto window = windowing->createWindow(options);
        if (!window) return nullptr;
        auto controller = adopt(std::move(window));
        controller->kind_ = options.kind;

        // Owned by its parent's controller (none for the main window).
        WindowController* owner = nullptr;
        if (options.parent)
            for (WindowController* c : liveControllers())
                if (c->platformWindow() == options.parent) owner = c;
        if (owner)
        {
            controller->owner_ = owner->shared_from_this();
            owner->owned_.push_back(controller);
        }

        // Modal: block the parent window's input while this one is open.
        if (options.modal)
        {
            View* parent_view = owner ? owner->view() : View::primary();
            if (parent_view && parent_view != controller->view())
            {
                parent_view->addInputBlocker(controller->view());
                controller->blocked_view_ = parent_view;
            }
        }

        controller->show();
        return controller;
    }

    std::shared_ptr<WindowController> WindowController::adopt(std::unique_ptr<PlatformWindow> window)
    {
        if (!window) return nullptr;
        auto controller = std::shared_ptr<WindowController>(new WindowController(std::move(window)));
        std::weak_ptr<WindowController> weak = controller;
        controller->window_->on_close_requested = [weak] {
            if (auto self = weak.lock())
            {
                if (self->on_close_requested) self->on_close_requested(*self);
                else self->destroy();
            }
        };
        controller->window_->on_metrics_changed = [weak] {
            if (auto self = weak.lock()) self->notify(Event::metrics_changed);
        };
        controller->window_->on_display_changed = [weak] {
            if (auto self = weak.lock(); self && self->on_display_changed) self->on_display_changed(*self);
        };
        return controller;
    }

    namespace
    {
        WindowController::PlatformWindowHandler& platformWindowHandler()
        {
            static WindowController::PlatformWindowHandler handler;
            return handler;
        }
    }

    void WindowController::setPlatformWindowHandler(PlatformWindowHandler handler)
    {
        platformWindowHandler() = std::move(handler);
    }

    bool WindowController::offerPlatformWindow(std::unique_ptr<PlatformWindow>& window)
    {
        auto handler = platformWindowHandler();  // a copy: it may replace itself
        if (!window || !handler) return false;
        handler(adopt(std::move(window)));
        return true;
    }

    WindowController::WindowController(std::unique_ptr<PlatformWindow> window)
        : window_(std::move(window))
    {
        liveControllers().push_back(this);
    }

    WindowController::~WindowController()
    {
        auto& live = liveControllers();
        live.erase(std::remove(live.begin(), live.end(), this), live.end());
        // No on_destroyed here: the owner is going away anyway.
        if (window_)
        {
            releaseOwnerLinks();
            notify(Event::destroying);
            window_.reset();
        }
    }

    // Unblocks the parent (modal) and closes owned windows; they go first.
    void WindowController::releaseOwnerLinks()
    {
        if (blocked_view_)
        {
            if (View::isAlive(blocked_view_) && window_) blocked_view_->removeInputBlocker(&window_->view());
            blocked_view_ = nullptr;
        }
        auto owned = std::move(owned_);
        owned_.clear();
        for (auto& weak : owned)
            if (auto child = weak.lock()) child->destroy();
    }

    View* WindowController::view() const noexcept
    {
        return window_ ? &window_->view() : nullptr;
    }

    WindowMetrics WindowController::metrics() const
    {
        return window_ ? window_->metrics() : WindowMetrics{};
    }

    void WindowController::setTitle(const std::string& title)
    {
        if (window_) window_->setTitle(title);
    }

    void WindowController::setSize(Size logical_size)
    {
        if (window_) window_->setSize(logical_size);
    }

    void WindowController::show()
    {
        if (window_) window_->show();
    }

    void WindowController::requestClose()
    {
        if (window_) window_->requestClose();
    }

    void WindowController::setFullScreen(bool full_screen, const std::string& display)
    {
        if (window_) window_->setFullScreen(full_screen, display);
    }

    bool WindowController::isFullScreen() const
    {
        return window_ && window_->isFullScreen();
    }

    void WindowController::setRefreshPaced(bool paced)
    {
        if (window_) window_->setRefreshPaced(paced);
    }

    bool WindowController::isRefreshPaced() const
    {
        return window_ && window_->isRefreshPaced();
    }

    std::string WindowController::displayId() const
    {
        return window_ ? window_->displayId() : std::string{};
    }

    void WindowController::destroy()
    {
        if (!window_ || destroy_pending_) return;
        destroy_pending_ = true;
        // Deferred (see PlatformWindowing::postTask()): we may be inside one
        // of this window's own event handlers right now.
        auto self = shared_from_this();  // alive until the task has run
        auto task = [self] { self->finishDestroy(); };
        if (auto* windowing = PlatformWindowing::instance()) windowing->postTask(std::move(task));
        else task();
    }

    void WindowController::finishDestroy()
    {
        destroy_pending_ = false;
        if (!window_) return;
        releaseOwnerLinks();
        if (auto owner = owner_.lock())
            std::erase_if(owner->owned_, [this](const auto& w) {
                auto c = w.lock();
                return !c || c.get() == this;
            });
        // Hosted subtree first (its render objects and focus nodes are
        // registered with the window's View), then the window itself.
        notify(Event::destroying);
        window_.reset();
        // Keep ourselves alive through the callback: it typically drops the
        // last reference held by the app's State.
        auto keep_alive = shared_from_this();
        if (on_destroyed) on_destroyed();
    }

    WindowController::ListenerId WindowController::addListener(std::function<void(Event)> listener)
    {
        const ListenerId id = next_listener_++;
        listeners_.emplace(id, std::move(listener));
        return id;
    }

    void WindowController::removeListener(ListenerId id)
    {
        listeners_.erase(id);
    }

    void WindowController::notify(Event event)
    {
        // Snapshot: a listener may remove itself (an element unmounting).
        auto snapshot = listeners_;
        for (auto& [id, listener] : snapshot)
            if (listeners_.count(id) && listener) listener(event);
    }

    // ======================================================================
    // Window
    // ======================================================================

    std::shared_ptr<RenderObject> Window::createRenderObject() const
    {
        // What the *parent* window sees: an empty, zero-size leaf.
        auto placeholder    = std::make_shared<RenderSizedBox>();
        placeholder->width  = 0.0f;
        placeholder->height = 0.0f;
        return placeholder;
    }

    std::shared_ptr<Element> Window::createElement() const
    {
        return std::make_shared<WindowElement>(
            std::static_pointer_cast<const Window>(shared_from_this()));
    }

    // ======================================================================
    // WindowElement
    // ======================================================================

    WindowElement::WindowElement(std::shared_ptr<const Window> widget)
        : RenderObjectElement(widget)
        , controller_(widget->controller)
    {
    }

    const Window& WindowElement::windowWidget() const noexcept
    {
        return static_cast<const Window&>(*widget_);
    }

    View* WindowElement::childView() const noexcept
    {
        // The hosted subtree belongs to the window's View, not ours. Without
        // an open window, fall back to ours (the subtree is dropped anyway).
        if (controller_ && controller_->isOpen()) return controller_->view();
        return view();
    }

    void WindowElement::mount(Element* parent)
    {
        subscribe();
        RenderObjectElement::mount(parent);  // builds (performBuild) the first time
    }

    void WindowElement::unmount()
    {
        unmounting_ = true;
        dropChild();
        unsubscribe();
        RenderObjectElement::unmount();
    }

    void WindowElement::update(WidgetRef new_widget)
    {
        const auto& next = static_cast<const Window&>(*new_widget);
        if (next.controller != controller_)
        {
            dropChild();  // its render tree belongs to the old window
            unsubscribe();
            controller_ = next.controller;
            subscribe();
        }
        RenderObjectElement::update(std::move(new_widget));
    }

    void WindowElement::subscribe()
    {
        if (!controller_) return;
        listener_ = controller_->addListener([this](WindowController::Event event) {
            switch (event)
            {
            case WindowController::Event::metrics_changed:
                markNeedsBuild();  // new MediaQuery for the hosted subtree
                break;
            case WindowController::Event::destroying:
                dropChild();       // before the window's View goes away
                break;
            }
        });
    }

    void WindowElement::unsubscribe()
    {
        if (controller_ && listener_) controller_->removeListener(listener_);
        listener_ = 0;
    }

    void WindowElement::performBuild()
    {
        if (!controller_ || !controller_->isOpen() || !windowWidget().child)
        {
            dropChild();
            return;
        }

        // Describe *this* window to the hosted subtree; everything the window
        // doesn't define (brightness, ...) comes from the parent's MediaQuery.
        MediaQueryData data;
        if (const MediaQueryData* inherited = MediaQuery::of(*this)) data = *inherited;
        const WindowMetrics m   = controller_->metrics();
        data.logical_size       = m.logical_size;
        data.device_pixel_ratio = m.device_pixel_ratio;
        data.padding            = m.padding;
        data.view_insets        = EdgeInsets::zero();

        // Every window has its own Overlay (Phase 17 M7), so tooltips, menus
        // and dialogs opened from inside it appear in it (Overlay::insert()
        // targets the window being handled). One stable entry whose child
        // is refreshed on each build: an Overlay keeps its first entries.
        // In it, a root Navigator, as Flutter's WidgetsApp has, for the
        // routes opened from the window (showMenu()'s); its first route
        // shows the window's child.
        if (!overlay_entry_)
        {
            overlay_entry_ = std::make_shared<OverlayEntry>();
            overlay_       = std::make_shared<Overlay>(
                std::vector<std::shared_ptr<OverlayEntry>>{ overlay_entry_ });
            navigator_     = makeRootNavigator();
        }
        overlay_entry_->child = std::make_shared<WindowContent>(windowWidget().child, navigator_);
        if (auto* entry_state = overlay_entry_->entryState()) entry_state->markNeedsBuild();

        auto content = std::make_shared<MediaQuery>(data, overlay_);
        child_ = updateChild(child_, content, this);  // mounted in childView()
        syncRoot();
    }

    void WindowElement::onDescendantRenderObjectChanged()
    {
        // Don't propagate: our own (placeholder) render object didn't change.
        syncRoot();
    }

    void WindowElement::syncRoot()
    {
        if (!controller_ || !controller_->isOpen()) { root_ = nullptr; return; }
        std::shared_ptr<RenderBox> box;
        if (child_)
            if (auto* roe = child_->findDescendantRenderObjectElement())
                box = std::dynamic_pointer_cast<RenderBox>(roe->sharedRenderObject());
        if (box.get() == root_) return;
        root_ = box.get();
        controller_->platformWindow()->setRootRenderBox(std::move(box));
    }

    void WindowElement::dropChild()
    {
        if (child_)
        {
            View::Scope scope(View::isAlive(childView()) ? childView() : View::current());
            child_->unmount();
            child_.reset();
        }
        overlay_entry_.reset();  // a fresh overlay for the next window
        overlay_.reset();
        navigator_.reset();
        // Cleared before calling out: the platform may run other work
        // (re-entering here) while it releases the window's renderer.
        RenderBox* had_root = std::exchange(root_, nullptr);
        if (had_root && controller_ && controller_->isOpen())
            controller_->platformWindow()->setRootRenderBox(nullptr);
    }

} // namespace systems::leal::campello_widgets
