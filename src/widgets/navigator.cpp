#include <campello_widgets/widgets/navigator.hpp>
#include <campello_widgets/widgets/offstage.hpp>
#include <campello_widgets/widgets/stateless_widget.hpp>
#include <campello_widgets/widgets/stack.hpp>
#include <campello_widgets/widgets/stateful_element.hpp>
#include <campello_widgets/widgets/inherited_element.hpp>
#include <campello_widgets/ui/microtask.hpp>
#include <campello_widgets/ui/stack_fit.hpp>
#include <campello_widgets/ui/key.hpp>

#include <campello_widgets/widgets/single_child_render_object_widget.hpp>
#include <campello_widgets/ui/render_box.hpp>

#include <algorithm>

namespace systems::leal::campello_widgets
{

namespace
{
    /// Takes its constraints' size and records where it was painted on screen.
    class RenderNavigatorBounds : public RenderBox
    {
    public:
        std::shared_ptr<std::optional<Rect>> out;

        void performLayout() override
        {
            if (child_) { layoutChild(*child_, constraints_); size_ = child_->size(); }
            else size_ = constraints_.constrain({constraints_.max_width, constraints_.max_height});
        }

        void performPaint(PaintContext& context, const Offset& offset) override
        {
            if (out) *out = computeGlobalRect(context, offset);
            paintChild(context, offset);
        }
    };

    class NavigatorBounds : public SingleChildRenderObjectWidget
    {
    public:
        std::shared_ptr<std::optional<Rect>> out;

        std::shared_ptr<RenderObject> createRenderObject() const override
        {
            auto r = std::make_shared<RenderNavigatorBounds>();
            r->out = out;
            return r;
        }
        void updateRenderObject(RenderObject& ro) const override
        {
            static_cast<RenderNavigatorBounds&>(ro).out = out;
        }
    };
}

// --------------------------------------------------------------------------
// RouteBase
// --------------------------------------------------------------------------

bool RouteBase::isCurrent() const { return navigator_ && navigator_->isCurrent(this); }
bool RouteBase::isFirst() const   { return navigator_ && navigator_->isFirst(this); }
bool RouteBase::isActive() const  { return navigator_ && navigator_->isActive(this); }

void RouteBase::changedInternalState()
{
    if (navigator_) navigator_->routesChanged();
}

// --------------------------------------------------------------------------
// Navigator
// --------------------------------------------------------------------------

std::unique_ptr<StateBase> Navigator::createState() const
{
    return std::make_unique<NavigatorState>();
}

NavigatorState* Navigator::of(BuildContext& ctx, bool root_navigator)
{
    const auto* scope = ctx.dependOnInheritedWidgetOfExactType<NavigatorScope>();
    NavigatorState* nav = scope ? scope->state : nullptr;
    if (root_navigator)
        while (nav && nav->parentNavigator()) nav = nav->parentNavigator();
    return nav;
}

void Navigator::pop(BuildContext& ctx)
{
    NavigatorState* nav = of(ctx);
    CW_ASSERT_MSG(nav, "Navigator::pop with no Navigator above this context");
    if (nav) nav->pop();
}

Future<bool> Navigator::maybePop(BuildContext& ctx)
{
    NavigatorState* nav = of(ctx);
    return nav ? nav->maybePop() : Future<bool>::value(false);
}

bool Navigator::canPop(BuildContext& ctx)
{
    NavigatorState* nav = of(ctx);
    return nav && nav->canPop();
}

void Navigator::popUntil(BuildContext& ctx, std::function<bool(RouteBase&)> predicate)
{
    NavigatorState* nav = of(ctx);
    CW_ASSERT_MSG(nav, "Navigator::popUntil with no Navigator above this context");
    if (nav) nav->popUntil(std::move(predicate));
}

// --------------------------------------------------------------------------
// NavigatorState — lifecycle
// --------------------------------------------------------------------------

void NavigatorState::initState()
{
    for (auto& obs : widget().observers)
    {
        if (obs) obs->navigator_ = this;
    }

    if (auto r = widget().initial_route)
    {
        r->navigator_ = this;
        r->install();
        stack_.push_back(RouteEntry{r});
        listenTo(stack_.back());
        r->didAdd();
        updateNeighbours();
        // As Flutter's: the initial route is reported as pushed on nothing.
        for (auto& obs : widget().observers)
        {
            if (!obs) continue;
            obs->didPush(r.get(), nullptr);
            obs->didChangeTop(r.get(), nullptr);
        }
    }
}

void NavigatorState::dispose()
{
    *alive_ = false;
    for (auto& obs : widget().observers)
    {
        if (obs) obs->navigator_ = nullptr;
    }

    auto entries = std::move(stack_);
    stack_.clear();
    for (auto& entry : entries)
    {
        forget(entry);
        entry.route->dispose();
        entry.route->navigator_ = nullptr;
    }
}

void NavigatorState::listenTo(RouteEntry& entry)
{
    auto anim = entry.route->animation();
    if (!anim) return;
    entry.status_listener = anim->addStatusListener([this](AnimationStatus) { scheduleCleanup(); });
}

void NavigatorState::forget(RouteEntry& entry)
{
    if (!entry.status_listener) return;
    if (auto anim = entry.route->animation()) anim->removeStatusListener(entry.status_listener);
    entry.status_listener = 0;
}

void NavigatorState::scheduleCleanup()
{
    if (cleanup_scheduled_) return;
    cleanup_scheduled_ = true;
    scheduleMicrotask([this, alive = alive_]() {
        if (!*alive) return;
        cleanup_scheduled_ = false;
        removeFinished();
        // A route that finished coming in now covers the ones below it.
        setState([]{});
    });
}

bool NavigatorState::removeFinished()
{
    std::vector<RouteEntry> gone;
    for (auto it = stack_.begin(); it != stack_.end();)
    {
        bool finished = false;
        if (it->lifecycle == Lifecycle::popping)
        {
            finished = it->route->isExitFinished();
        }
        else if (it->lifecycle == Lifecycle::replaced)
        {
            // Leaves once the route that replaced it is fully in (or gone).
            const auto in = std::find_if(stack_.begin(), stack_.end(),
                [&](const RouteEntry& e) { return e.route.get() == it->replaced_by; });
            if (in == stack_.end()) finished = true;
            else
            {
                auto anim = in->route->animation();
                finished = !anim || anim->status() == AnimationStatus::completed ||
                           in->lifecycle != Lifecycle::present;
            }
        }
        if (finished)
        {
            gone.push_back(std::move(*it));
            it = stack_.erase(it);
        }
        else ++it;
    }
    if (gone.empty()) return false;
    for (auto& entry : gone)
    {
        forget(entry);
        entry.route->dispose();
        entry.route->navigator_ = nullptr;
    }
    updateNeighbours();
    return true;
}

void NavigatorState::updateNeighbours()
{
    // As Flutter's: a route on its way out still counts as next to its
    // neighbours until it is gone, so the one below can animate back with it.
    for (std::size_t i = 0; i < stack_.size(); ++i)
    {
        RouteBase* next = i + 1 < stack_.size() ? stack_[i + 1].route.get() : nullptr;
        RouteBase* prev = i > 0 ? stack_[i - 1].route.get() : nullptr;
        stack_[i].route->didChangeNext(next);
        stack_[i].route->didChangePrevious(prev);
    }
}

// --------------------------------------------------------------------------
// NavigatorState — queries
// --------------------------------------------------------------------------

int NavigatorState::currentIndex() const
{
    for (int i = static_cast<int>(stack_.size()) - 1; i >= 0; --i)
    {
        if (stack_[i].lifecycle == Lifecycle::present) return i;
    }
    return -1;
}

RouteBase* NavigatorState::currentRoute() const
{
    const int i = currentIndex();
    return i >= 0 ? stack_[i].route.get() : nullptr;
}

bool NavigatorState::canPop() const
{
    return std::count_if(stack_.begin(), stack_.end(),
               [](const RouteEntry& e) { return e.lifecycle == Lifecycle::present; }) > 1;
}

bool NavigatorState::isFirst(const RouteBase* route) const
{
    for (const auto& e : stack_)
    {
        if (e.lifecycle == Lifecycle::present) return e.route.get() == route;
    }
    return false;
}

bool NavigatorState::isActive(const RouteBase* route) const
{
    return std::any_of(stack_.begin(), stack_.end(), [&](const RouteEntry& e) {
        return e.route.get() == route && e.lifecycle == Lifecycle::present;
    });
}

// --------------------------------------------------------------------------
// NavigatorState — navigation controls
// --------------------------------------------------------------------------

void NavigatorState::pushRoute(std::shared_ptr<RouteBase> route)
{
    CW_ASSERT_MSG(!route->navigator_, "a route can be in one navigator, once");
    RouteBase* previous_top = currentRoute();

    route->navigator_ = this;
    route->install();
    stack_.push_back(RouteEntry{route});
    listenTo(stack_.back());
    route->didPush();
    updateNeighbours();
    setState([]{});

    for (auto& obs : widget().observers)
    {
        if (!obs) continue;
        obs->didPush(route.get(), previous_top);
        obs->didChangeTop(route.get(), previous_top);
    }
}

void NavigatorState::popRoute(const std::any& result)
{
    if (!canPop()) return;
    const int i = currentIndex();
    RouteBase* popped = stack_[i].route.get();
    if (!popped->didPop(result)) return;  // the route kept itself

    stack_[i].lifecycle = Lifecycle::popping;
    RouteBase* new_top = currentRoute();
    if (new_top) new_top->didPopNext(popped);
    setState([]{});

    // At once, as the exit transition starts (see NavigatorObserver::didPop).
    for (auto& obs : widget().observers)
    {
        if (!obs) continue;
        obs->didPop(popped, new_top);
        obs->didChangeTop(new_top, popped);
    }
    // A route without an exit transition leaves now.
    if (popped->isExitFinished()) scheduleCleanup();
}

Future<bool> NavigatorState::maybePop()
{
    // As Flutter's: the first route doesn't pop (the app, not the navigator,
    // decides what leaving it means).
    if (!canPop()) return Future<bool>::value(false);
    pop();
    return Future<bool>::value(true);
}

void NavigatorState::popUntil(std::function<bool(RouteBase&)> predicate)
{
    while (RouteBase* top = currentRoute())
    {
        if (!predicate || predicate(*top) || !canPop()) break;
        pop();
    }
}

void NavigatorState::replaceTop(std::shared_ptr<RouteBase> route, const std::any& old_result)
{
    CW_ASSERT_MSG(!route->navigator_, "a route can be in one navigator, once");
    const int i = currentIndex();
    RouteBase* old_top = i >= 0 ? stack_[i].route.get() : nullptr;

    route->navigator_ = this;
    route->install();
    stack_.push_back(RouteEntry{route});
    listenTo(stack_.back());
    route->didPush();

    if (old_top)
    {
        // As Flutter's: the old route completes now and leaves once the new
        // one is in, so it stays visible below it while it comes in.
        old_top->didComplete(old_result);
        stack_[i].lifecycle   = Lifecycle::replaced;
        stack_[i].replaced_by = route.get();
    }
    updateNeighbours();
    setState([]{});

    for (auto& obs : widget().observers)
    {
        if (!obs) continue;
        obs->didReplace(route.get(), old_top);
        obs->didChangeTop(route.get(), old_top);
    }
}

// --------------------------------------------------------------------------
// NavigatorState — element lookup
// --------------------------------------------------------------------------

Element* NavigatorState::elementForRoute(RouteBase* route) const
{
    if (!route) return nullptr;
    Element* scope_elem  = element() ? element()->firstChildElement() : nullptr;   // NavigatorScope
    Element* bounds_elem = scope_elem ? scope_elem->firstChildElement() : nullptr; // NavigatorBounds
    Element* stack_elem  = bounds_elem ? bounds_elem->firstChildElement() : nullptr; // the Stack
    if (!stack_elem) return nullptr;

    ObjectKey target(route);
    Element* found = nullptr;
    stack_elem->visitChildren([&](Element* layer)
    {
        if (found) return;
        const auto& w = layer->widget();
        if (w.key && target.equals(*w.key)) found = layer;
    });
    return found;
}

// --------------------------------------------------------------------------
// NavigatorState — build
// --------------------------------------------------------------------------

namespace
{
    /// A route's layer, holding the route: it lives as long as its layer is in
    /// the tree. A route that finished leaving is dropped from the stack at
    /// once, but its scope stays until the navigator builds again, and a
    /// rebuild marked before (its exit animation's, or an inherited value
    /// changing) may come first: that one read the route freed.
    class RouteLayer : public StatelessWidget
    {
    public:
        std::shared_ptr<RouteBase> route;
        WidgetRef                  child;
        WidgetRef build(BuildContext&) const override { return child; }
    };
} // namespace

WidgetRef NavigatorState::build(BuildContext& ctx)
{
    // The navigator this one is in: the scope this one provides is below.
    parent_ = Navigator::of(ctx);
    // From the top down: once a route that is opaque has fully come in, the
    // routes below it are covered -- kept built offstage if they maintain
    // their state, dropped if not (as Flutter's overlay does).
    std::vector<WidgetRef> layers;
    layers.reserve(stack_.size());
    bool covered = false;
    for (int i = static_cast<int>(stack_.size()) - 1; i >= 0; --i)
    {
        RouteBase& route = *stack_[i].route;
        if (covered && !route.maintainState()) continue;

        // Always an Offstage, shown or not, so covering a route keeps its
        // element (and its state).
        auto held    = std::make_shared<RouteLayer>();
        held->route  = stack_[i].route;
        held->child  = route.buildLayer();
        auto layer   = std::make_shared<Offstage>(covered, held);
        layer->key   = std::make_shared<ObjectKey>(&route);
        layers.push_back(std::move(layer));

        auto anim = route.animation();
        const bool fully_in = !anim || anim->status() == AnimationStatus::completed;
        if (route.opaque() && fully_in) covered = true;
    }
    std::reverse(layers.begin(), layers.end());

    auto bounds   = std::make_shared<NavigatorBounds>();
    bounds->out   = painted_rect_;
    bounds->child = Stack::create(StackFit::expand, std::move(layers));

    auto scope   = std::make_shared<NavigatorScope>();
    scope->state = this;
    scope->child = std::move(bounds);
    return scope;
}

} // namespace systems::leal::campello_widgets
