#include <campello_widgets/widgets/routes.hpp>
#include <campello_widgets/widgets/pages.hpp>
#include <campello_widgets/widgets/builder.hpp>
#include <campello_widgets/widgets/directionality.hpp>
#include <campello_widgets/widgets/ignore_pointer.hpp>
#include <campello_widgets/widgets/modal_barrier.hpp>
#include <campello_widgets/widgets/slide_transition.hpp>
#include <campello_widgets/widgets/stack.hpp>
#include <campello_widgets/widgets/focus.hpp>
#include <campello_widgets/ui/focus_node.hpp>
#include <campello_widgets/ui/key_event.hpp>
#include <campello_widgets/ui/stack_fit.hpp>

namespace systems::leal::campello_widgets
{

namespace detail
{
    /// What ModalRoute::of finds: the route, and whether it is the top one.
    class ModalScopeStatus : public InheritedWidget
    {
    public:
        ModalRouteBase* route      = nullptr;
        bool            is_current = false;
        bool            can_pop    = false;
        bool            is_active  = false;

        bool updateShouldNotify(const InheritedWidget& old) const override
        {
            const auto& o = static_cast<const ModalScopeStatus&>(old);
            return o.route != route || o.is_current != is_current || o.can_pop != can_pop ||
                   o.is_active != is_active;
        }
    };

    /// A modal route's layer: Flutter's _ModalScope.
    class ModalScope : public StatefulWidget
    {
    public:
        ModalRouteBase* route = nullptr;
        std::unique_ptr<StateBase> createState() const override;
    };

    class ModalScopeState : public State<ModalScope>
    {
    public:
        void initState() override
        {
            listen();
            page_    = makePage();
            version_ = widget().route->pageVersion();
        }

        void didUpdateWidget(const Widget& old) override
        {
            (void)old;
            ModalRouteBase* route = widget().route;
            if (route->route().animation() != animation_ || route->secondaryAnimationOf() != secondary_)
            {
                unlisten();
                listen();
            }
            // ModalRoute::setState asked for the page again.
            if (route->pageVersion() != version_)
            {
                version_ = route->pageVersion();
                page_    = makePage();
            }
        }

        void dispose() override { unlisten(); }

        WidgetRef build(BuildContext& ctx) override
        {
            ModalRouteBase* route = widget().route;
            RouteBase&      r     = route->route();
            const bool      active = r.isActive();

            // The barrier fades in with the route, along its curve (Flutter's
            // AnimatedModalBarrier).
            Color barrier_color = Color::transparent();
            if (auto c = route->barrierColor())
            {
                const double t     = animation_ ? animation_->value() : 1.0;
                const auto   curve = route->barrierCurve();
                barrier_color      = *c;
                barrier_color.a    = c->a * static_cast<float>(curve ? curve(t) : t);
            }
            auto barrier = ModalBarrier::create(barrier_color, route->barrierDismissible(), [&r]() {
                if (r.isCurrent() && r.navigator()) r.navigator()->maybePop();
            });

            WidgetRef page = route->buildTransitions(ctx, animation_, secondary_, page_);
            if (route->scopesFocus())
            {
                // The same node on every build, so the scope keeps its focus.
                if (!focus_node_)
                {
                    focus_node_ = std::make_shared<FocusNode>();
                    focus_node_->setScope(true);
                    focus_node_->on_key = [route](const KeyEvent& event) {
                        if (event.kind != KeyEventKind::down || event.key_code != KeyCode::escape) return false;
                        RouteBase& r = route->route();
                        if (!route->barrierDismissible() || !r.isCurrent() || !r.navigator()) return false;
                        r.navigator()->maybePop();
                        return true;
                    };
                }
                auto scope        = std::make_shared<Focus>();
                scope->focus_node = focus_node_;
                scope->scope      = true;
                scope->auto_focus = true;
                scope->child      = std::move(page);
                page              = std::move(scope);
            }

            // A route on its way out takes no more pointers (Flutter's).
            std::vector<WidgetRef> layers = {
                std::make_shared<IgnorePointer>(!active, barrier),
                std::make_shared<IgnorePointer>(!active, page),
            };
            auto stack = Stack::create(StackFit::expand, std::move(layers));

            auto status        = std::make_shared<ModalScopeStatus>();
            status->route      = route;
            status->is_current = r.isCurrent();
            status->can_pop    = r.navigator() && r.navigator()->canPop();
            status->is_active  = active;
            status->child      = std::move(stack);
            return status;
        }

    private:
        WidgetRef makePage()
        {
            // A Builder, so the page is built in its own context (below the
            // route, which ModalRoute::of finds) and only when what it
            // depends on changes -- this cached instance is the same on
            // every frame of a transition.
            ModalRouteBase* route = widget().route;
            return Builder::create([route](BuildContext& ctx) {
                return route->buildPage(ctx, route->route().animation(), route->secondaryAnimationOf());
            });
        }

        void listen()
        {
            ModalRouteBase* route = widget().route;
            animation_ = route->route().animation();
            secondary_ = route->secondaryAnimationOf();
            if (animation_) animation_listener_ = animation_->addListener([this] { setState([]{}); });
            if (secondary_) secondary_listener_ = secondary_->addListener([this] { setState([]{}); });
        }

        void unlisten()
        {
            if (animation_ && animation_listener_) animation_->removeListener(animation_listener_);
            if (secondary_ && secondary_listener_) secondary_->removeListener(secondary_listener_);
            animation_listener_ = secondary_listener_ = 0;
            animation_.reset();
            secondary_.reset();
        }

        WidgetRef                            page_;
        std::shared_ptr<FocusNode>           focus_node_;
        int                                  version_ = 0;
        std::shared_ptr<AnimationController> animation_;
        std::shared_ptr<AnimationController> secondary_;
        uint64_t                             animation_listener_ = 0;
        uint64_t                             secondary_listener_ = 0;
    };

    std::unique_ptr<StateBase> ModalScope::createState() const
    {
        return std::make_unique<ModalScopeState>();
    }

    WidgetRef buildModalScope(ModalRouteBase& route)
    {
        auto scope   = std::make_shared<ModalScope>();
        scope->route = &route;
        return scope;
    }

    WidgetRef slideInFromEnd(BuildContext& ctx, std::shared_ptr<AnimationController> animation, WidgetRef child)
    {
        if (!animation) return child;
        // From the end side: the right, or the left under right-to-left.
        const float from_x = Directionality::of(ctx) == TextDirection::rtl ? -1.0f : 1.0f;
        auto slide        = std::make_shared<SlideTransition>();
        slide->controller = std::move(animation);
        slide->offset     = {{from_x, 0.0f}, {0.0f, 0.0f}};
        slide->curve      = Curves::easeInOut;
        slide->child      = std::move(child);
        return slide;
    }
} // namespace detail

ModalRouteBase* ModalRouteBase::of(BuildContext& ctx)
{
    const auto* status = ctx.dependOnInheritedWidgetOfExactType<detail::ModalScopeStatus>();
    return status ? status->route : nullptr;
}

} // namespace systems::leal::campello_widgets
