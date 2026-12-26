#pragma once

#include <campello_widgets/widgets/stateful_widget.hpp>
#include <campello_widgets/widgets/inherited_widget.hpp>
#include <campello_widgets/ui/animation_controller.hpp>
#include <campello_widgets/ui/future.hpp>
#include <campello_widgets/ui/rect.hpp>

#include <any>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>
#include <campello_widgets/diagnostics/debug_assert.hpp>

namespace systems::leal::campello_widgets
{

class BuildContext;
class NavigatorState;

// ==========================================================================
// RouteSettings
// ==========================================================================

/** @brief Flutter's `RouteSettings`: a route's name and arguments. */
struct RouteSettings
{
    std::string name;
    std::any    arguments;
};

// ==========================================================================
// RouteBase  — Flutter's Route<dynamic>
// ==========================================================================

/**
 * @brief Any route, whatever its result type: what Flutter writes
 * `Route<dynamic>`, as the Navigator, NavigatorObserver and Hero see routes.
 *
 * Make routes from Route<T> or, usually, one of its subclasses
 * (PageRouteBuilder, MaterialPageRoute, PopupRoute, ModalRoute). The
 * lifecycle hooks are Flutter's, called by the NavigatorState that holds the
 * route; override them to take part, calling the base version.
 */
class RouteBase
{
public:
    explicit RouteBase(RouteSettings settings = {}) : settings_(std::move(settings)) {}
    virtual ~RouteBase() = default;

    RouteBase(const RouteBase&)            = delete;
    RouteBase& operator=(const RouteBase&) = delete;

    const RouteSettings& settings() const noexcept { return settings_; }

    /** @brief The navigator the route is in, or nullptr before it is pushed. */
    NavigatorState* navigator() const noexcept { return navigator_; }

    /** @brief Whether this is the navigator's top route (one being popped is not). */
    bool isCurrent() const;
    /** @brief Whether this is the navigator's bottom route. */
    bool isFirst() const;
    /** @brief Whether the route is in a navigator and not on its way out. */
    bool isActive() const;

    /**
     * @brief Whether the route hides everything below it once it is fully
     * shown (Flutter's `opaque`): routes below are then not painted (kept
     * built offstage if they maintainState()).
     */
    virtual bool opaque() const { return true; }

    /**
     * @brief Whether the route stays built while a route above covers it
     * (Flutter's `ModalRoute.maintainState`), keeping its state.
     */
    virtual bool maintainState() const { return true; }

    /**
     * @brief The animation that shows and hides the route (Flutter's
     * `TransitionRoute.animation`); nullptr for a route without one.
     */
    virtual std::shared_ptr<AnimationController> animation() const { return nullptr; }

    /**
     * @brief The widget the navigator shows for this route: Flutter's
     * `OverlayRoute.createOverlayEntries`, for this Navigator's stack of
     * layers. Built under the Navigator, so Navigator::of() finds it.
     */
    virtual WidgetRef buildLayer() = 0;

    // ------------------------------------------------------------------
    // Lifecycle (Flutter's), called by the NavigatorState
    // ------------------------------------------------------------------

    /** @brief The route is added to a navigator (before didPush or didAdd). */
    virtual void install() {}
    /** @brief The route was pushed: animate in. */
    virtual void didPush() {}
    /** @brief The route was added without a transition (the initial route). */
    virtual void didAdd() {}
    /**
     * @brief A pop was asked for, with `result` (empty for none). Returns
     * whether the route pops; the default completes it with `result`.
     */
    virtual bool didPop(const std::any& result) { didComplete(result); return true; }
    /** @brief The route's result is `result` (empty for none): Route<T> completes popped(). */
    virtual void didComplete(const std::any& result) { (void)result; }
    /** @brief The route right above this one was popped. */
    virtual void didPopNext(RouteBase* next_route) { (void)next_route; }
    /** @brief The route right above this one is now `next_route` (nullptr for none). */
    virtual void didChangeNext(RouteBase* next_route) { (void)next_route; }
    /** @brief The route right below this one is now `previous_route` (nullptr for none). */
    virtual void didChangePrevious(RouteBase* previous_route) { (void)previous_route; }
    /** @brief The route left the navigator for good. */
    virtual void dispose() {}

    /**
     * @brief Whether a route on its way out has finished leaving (its
     * animation is over), so the navigator can remove it.
     */
    virtual bool isExitFinished() const { return true; }

    /** @brief Flutter's `changedInternalState`: rebuild the route's layer. */
    void changedInternalState();

private:
    friend class NavigatorState;
    RouteSettings   settings_;
    NavigatorState* navigator_ = nullptr;
};

// ==========================================================================
// Route<T>
// ==========================================================================

/**
 * @brief Flutter's `Route<T>`: a route whose result, when it is popped, is a
 * T. `T = void` for a route without one.
 *
 * NavigatorState::push() returns popped(): a Future of `std::optional<T>`
 * (Dart's `T?`: empty when popped without a result), or Future<void>.
 */
template<typename T = void>
class Route : public RouteBase
{
public:
    using value_type = T;
    /// What popped() gives: std::optional<T>, or void for Route<void>.
    using Result = std::conditional_t<std::is_void_v<T>, void, std::optional<T>>;

    using RouteBase::RouteBase;

    /** @brief Completes when the route is popped, with its result. */
    Future<Result> popped() const { return popped_.future(); }

    void didComplete(const std::any& result) override
    {
        if (popped_.isCompleted()) return;
        if constexpr (std::is_void_v<T>)
        {
            (void)result;
            popped_.complete();
        }
        else
        {
            if (!result.has_value()) { popped_.complete(std::nullopt); return; }
            if (const T* v = std::any_cast<T>(&result)) { popped_.complete(*v); return; }
            CW_ASSERT_MSG(false, "Route<T> popped with a result that is not a T");
            popped_.complete(std::nullopt);
        }
    }

private:
    Completer<Result> popped_;
};

// ==========================================================================
// NavigatorObserver  — notified of push/pop/replace events
// ==========================================================================

/**
 * @brief Flutter's `NavigatorObserver`: register on Navigator::observers to
 * hear routes come and go. Every method is a no-op by default. A route's
 * animation, as in Flutter, is the route's own (RouteBase::animation()).
 */
class NavigatorObserver
{
public:
    virtual ~NavigatorObserver() = default;

    /** @brief `route` was pushed on `previous_route`. */
    virtual void didPush(RouteBase* route, RouteBase* previous_route) { (void)route; (void)previous_route; }

    /**
     * @brief `route` was popped, uncovering `previous_route`: at once, as its
     * exit transition starts (a Hero flight runs alongside it).
     */
    virtual void didPop(RouteBase* route, RouteBase* previous_route) { (void)route; (void)previous_route; }

    /** @brief `old_route` was replaced by `new_route`. */
    virtual void didReplace(RouteBase* new_route, RouteBase* old_route) { (void)new_route; (void)old_route; }

    /** @brief The top route changed to `top_route` from `previous_top_route`. */
    virtual void didChangeTop(RouteBase* top_route, RouteBase* previous_top_route) { (void)top_route; (void)previous_top_route; }

    /** @brief The NavigatorState this observer is currently registered with, or nullptr. */
    NavigatorState* navigator() const noexcept { return navigator_; }

private:
    friend class NavigatorState;
    NavigatorState* navigator_ = nullptr;
};

// ==========================================================================
// NavigatorScope  — InheritedWidget that exposes NavigatorState*
// ==========================================================================

/** @brief Lets descendants find their NavigatorState (`Navigator::of`). */
class NavigatorScope : public InheritedWidget
{
public:
    NavigatorState* state = nullptr;

    bool updateShouldNotify(const InheritedWidget& old) const override
    {
        return static_cast<const NavigatorScope&>(old).state != state;
    }
};

// ==========================================================================
// Navigator
// ==========================================================================

/**
 * @brief Flutter's `Navigator`: a stack of routes.
 *
 * @code
 * auto nav = std::make_shared<Navigator>();
 * nav->initial_route = std::make_shared<MaterialPageRoute<>>([](BuildContext&) {
 *     return std::make_shared<HomeScreen>();
 * });
 * // ... later, from below it:
 * Navigator::push(ctx, std::make_shared<MaterialPageRoute<int>>(builder))
 *     .then([](std::optional<int> picked) { ... });
 * Navigator::pop(ctx, 42);
 * @endcode
 */
class Navigator : public StatefulWidget
{
public:
    /** @brief The first route, shown without a transition. */
    std::shared_ptr<RouteBase> initial_route;

    /** @brief Notified of push/pop/replace events -- see NavigatorObserver. */
    std::vector<std::shared_ptr<NavigatorObserver>> observers;

    std::unique_ptr<StateBase> createState() const override;

    /**
     * @brief Flutter's `Navigator.of(context, rootNavigator:)`: the nearest
     * NavigatorState above `ctx`, or the outermost one with
     * `root_navigator`; nullptr if there is none.
     */
    static NavigatorState* of(BuildContext& ctx, bool root_navigator = false);

    /** @brief Flutter's `Navigator.push(context, route)`. */
    template<typename R>
    static auto push(BuildContext& ctx, std::shared_ptr<R> route);

    /** @brief Flutter's `Navigator.pop(context)`: pops without a result. */
    static void pop(BuildContext& ctx);

    /** @brief Flutter's `Navigator.pop(context, result)`. */
    template<typename V>
    static void pop(BuildContext& ctx, V result);

    /** @brief Flutter's `Navigator.maybePop(context)`. */
    static Future<bool> maybePop(BuildContext& ctx);

    /** @brief Flutter's `Navigator.canPop(context)`; false with no navigator. */
    static bool canPop(BuildContext& ctx);

    /** @brief Flutter's `Navigator.popUntil(context, predicate)`. */
    static void popUntil(BuildContext& ctx, std::function<bool(RouteBase&)> predicate);
};

// ==========================================================================
// NavigatorState
// ==========================================================================

/** @brief The Navigator's state: Flutter's `NavigatorState`. */
class NavigatorState : public State<Navigator>
{
public:
    ~NavigatorState() override { *alive_ = false; }

    void initState() override;
    void dispose()   override;

    // ------------------------------------------------------------------
    // Navigation controls
    // ------------------------------------------------------------------

    /**
     * @brief Pushes `route` (any Route<T>) and returns its popped() future:
     * std::optional<T> (empty if popped without a result), or void.
     */
    template<typename R>
    auto push(std::shared_ptr<R> route)
    {
        static_assert(std::is_base_of_v<RouteBase, R>, "push() takes a route");
        CW_ASSERT_MSG(route, "push() with no route");
        auto result = route->popped();
        pushRoute(route);
        return result;
    }

    /** @brief Pops the top route without a result. A no-op on the last route. */
    void pop() { popRoute(std::any{}); }

    /**
     * @brief Pops the top route with `result`, which must be the route's T
     * (a `std::string` route takes `std::string("x")`, not `"x"`).
     */
    template<typename V>
    void pop(V result) { popRoute(std::any(std::move(result))); }

    /**
     * @brief Flutter's `maybePop`: pops if there is a route to pop to, and
     * says (in a future) whether it did.
     */
    Future<bool> maybePop();

    /** @brief Pops until `predicate` holds for the top route. */
    void popUntil(std::function<bool(RouteBase&)> predicate);

    /**
     * @brief Pushes `route` in place of the top route, which completes
     * with no result and leaves once `route` has come in.
     */
    template<typename R>
    auto pushReplacement(std::shared_ptr<R> route)
    {
        static_assert(std::is_base_of_v<RouteBase, R>, "pushReplacement() takes a route");
        auto result = route->popped();
        replaceTop(route, std::any{});
        return result;
    }

    /** @brief pushReplacement() that completes the old route with `old_result`. */
    template<typename R, typename V>
    auto pushReplacement(std::shared_ptr<R> route, V old_result)
    {
        static_assert(std::is_base_of_v<RouteBase, R>, "pushReplacement() takes a route");
        auto result = route->popped();
        replaceTop(route, std::any(std::move(old_result)));
        return result;
    }

    /** @brief Whether there is a route to pop to (more than one active route). */
    bool canPop() const;

    /** @brief The top route (not one being popped), or nullptr. */
    RouteBase* currentRoute() const;

    /** @brief Whether `route` is the top route. */
    bool isCurrent(const RouteBase* route) const { return route && currentRoute() == route; }
    /** @brief Whether `route` is the bottom active route. */
    bool isFirst(const RouteBase* route) const;
    /** @brief Whether `route` is in this navigator and not on its way out. */
    bool isActive(const RouteBase* route) const;

    /**
     * @brief The top-level built Element of `route`'s layer, or nullptr if
     * the route isn't built (not in the stack, or covered and not
     * maintaining its state).
     */
    Element* elementForRoute(RouteBase* route) const;

    WidgetRef build(BuildContext& ctx) override;

    /** @brief Rebuilds the navigator's layers (RouteBase::changedInternalState). */
    void routesChanged() { setState([]{}); }

    /** @brief The Navigator this one is inside, or nullptr for a root one. */
    NavigatorState* parentNavigator() const noexcept { return parent_; }

    /**
     * @brief Where the navigator is on screen, as of its last paint (none
     * before it): what positions relative to it, as showMenu()'s, are
     * relative to (Flutter takes them from its overlay's RenderBox).
     */
    std::optional<Rect> paintedRect() const { return *painted_rect_; }

private:
    enum class Lifecycle { present, popping, replaced };

    struct RouteEntry
    {
        std::shared_ptr<RouteBase> route;
        Lifecycle                  lifecycle = Lifecycle::present;
        uint64_t                   status_listener = 0;
        RouteBase*                 replaced_by = nullptr; ///< leaves once this one is in
    };

    std::vector<RouteEntry> stack_;
    /// Cleared on dispose, so a pending cleanup knows the navigator is gone.
    std::shared_ptr<bool>   alive_ = std::make_shared<bool>(true);
    bool                    cleanup_scheduled_ = false;
    NavigatorState*         parent_ = nullptr;
    std::shared_ptr<std::optional<Rect>> painted_rect_ = std::make_shared<std::optional<Rect>>();

    /// After a route's animation changes status: drop the routes that have
    /// left and rebuild, as a microtask -- never inside the controller's own
    /// status callback, which removing its route would destroy.
    void scheduleCleanup();
    void pushRoute(std::shared_ptr<RouteBase> route);
    void popRoute(const std::any& result);
    void replaceTop(std::shared_ptr<RouteBase> route, const std::any& old_result);
    void listenTo(RouteEntry& entry);
    void forget(RouteEntry& entry);
    /// Removes the routes that have finished leaving; true if any went.
    bool removeFinished();
    /// Tells each active route which active routes are next to it.
    void updateNeighbours();
    int  currentIndex() const;
};

// --------------------------------------------------------------------------
// Navigator static helpers
// --------------------------------------------------------------------------

template<typename R>
auto Navigator::push(BuildContext& ctx, std::shared_ptr<R> route)
{
    NavigatorState* nav = of(ctx);
    CW_ASSERT_MSG(nav, "Navigator::push with no Navigator above this context");
    return nav->push(std::move(route));
}

template<typename V>
void Navigator::pop(BuildContext& ctx, V result)
{
    NavigatorState* nav = of(ctx);
    CW_ASSERT_MSG(nav, "Navigator::pop with no Navigator above this context");
    if (nav) nav->pop(std::move(result));
}

} // namespace systems::leal::campello_widgets
