#pragma once

#include <campello_widgets/widgets/navigator.hpp>
#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/ui/curves.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace systems::leal::campello_widgets
{

// ==========================================================================
// TransitionRoute<T>
// ==========================================================================

/**
 * @brief Flutter's `TransitionRoute<T>`: a route that animates in and out.
 *
 * It owns its AnimationController (animation()), made by
 * createAnimationController() when it is installed: forward on push, reverse
 * on pop, at 1 when added as the initial route. secondaryAnimation() is the
 * animation of the route right above it (nullptr for none), for a page to
 * move aside as another comes in on top.
 */
template<typename T = void>
class TransitionRoute : public Route<T>
{
public:
    using typename Route<T>::Result;
    using Route<T>::Route;

    /** @brief How long the route takes to come in. */
    virtual std::chrono::milliseconds transitionDuration() const = 0;
    /** @brief How long it takes to leave; transitionDuration() by default. */
    virtual std::chrono::milliseconds reverseTransitionDuration() const { return transitionDuration(); }

    std::shared_ptr<AnimationController> animation() const override { return controller_; }

    /** @brief The animation of the route right above this one, or nullptr. */
    std::shared_ptr<AnimationController> secondaryAnimation() const { return secondary_; }

    /**
     * @brief Completes when the route has finished leaving (its exit
     * transition is over), with the result popped() gave.
     */
    Future<Result> completed() const { return completed_.future(); }

    /** @brief Makes the route's controller, with its durations. */
    virtual std::shared_ptr<AnimationController> createAnimationController()
    {
        auto c = std::make_shared<AnimationController>(static_cast<double>(transitionDuration().count()));
        c->setReverseDuration(static_cast<double>(reverseTransitionDuration().count()));
        return c;
    }

    void install() override
    {
        Route<T>::install();
        if (!controller_) controller_ = createAnimationController();
    }

    void didPush() override
    {
        Route<T>::didPush();
        controller_->forward();
    }

    void didAdd() override
    {
        Route<T>::didAdd();
        controller_->setValue(1.0);
    }

    bool didPop(const std::any& result) override
    {
        if (!Route<T>::didPop(result)) return false;
        controller_->reverse();
        return true;
    }

    void didChangeNext(RouteBase* next_route) override
    {
        Route<T>::didChangeNext(next_route);
        secondary_ = next_route ? next_route->animation() : nullptr;
    }

    bool isExitFinished() const override
    {
        return !controller_ || controller_->status() == AnimationStatus::dismissed;
    }

    void dispose() override
    {
        if (!completed_.isCompleted()) completed_.complete(this->popped());
        Route<T>::dispose();
    }

private:
    std::shared_ptr<AnimationController> controller_;
    std::shared_ptr<AnimationController> secondary_;
    Completer<Result>                    completed_;
};

// ==========================================================================
// ModalRouteBase  — Flutter's ModalRoute<dynamic>
// ==========================================================================

/**
 * @brief What every ModalRoute<T> is, whatever its T: the page, its
 * transitions and its barrier. ModalRoute<T> implements route().
 */
class ModalRouteBase
{
public:
    virtual ~ModalRouteBase() = default;

    /** @brief The route itself. */
    virtual RouteBase& route() = 0;

    /** @brief Whether tapping the barrier pops the route. */
    virtual bool barrierDismissible() const = 0;
    /** @brief The barrier's colour, faded in with the route; none for a clear barrier. */
    virtual std::optional<Color> barrierColor() const = 0;
    /** @brief The barrier's accessibility label (Flutter's `barrierLabel`). */
    virtual std::string barrierLabel() const = 0;
    /** @brief How the barrier's colour fades in: Curves::ease, as Flutter's. */
    virtual std::function<double(double)> barrierCurve() const { return Curves::ease; }

    /**
     * @brief Whether the route takes the keyboard focus while it is up: its
     * page is a focus scope that takes focus when the route comes in (a
     * field inside with autofocus takes it from there), gives it back when
     * the route has gone, and pops the route on Escape when
     * barrierDismissible() (Flutter's DismissIntent). Popup routes (menus,
     * dialogs) do; Flutter's every ModalRoute does, which page routes here
     * don't yet.
     */
    virtual bool scopesFocus() const { return false; }

    /**
     * @brief The route's content (Flutter's `buildPage`). Built once, under
     * the Navigator and the route (ModalRoute<T>::of finds it), and again
     * only when what it depends on changes or setState() is called; not on
     * every frame of a transition.
     */
    virtual WidgetRef buildPage(BuildContext& ctx,
                                std::shared_ptr<AnimationController> animation,
                                std::shared_ptr<AnimationController> secondary_animation) = 0;

    /**
     * @brief Wraps the page in the route's transitions (Flutter's
     * `buildTransitions`), on every frame of them. The page by default.
     */
    virtual WidgetRef buildTransitions(BuildContext& ctx,
                                       std::shared_ptr<AnimationController> animation,
                                       std::shared_ptr<AnimationController> secondary_animation,
                                       WidgetRef child)
    {
        (void)ctx; (void)animation; (void)secondary_animation;
        return child;
    }

    /** @brief The secondary animation (TransitionRoute<T>::secondaryAnimation()). */
    virtual std::shared_ptr<AnimationController> secondaryAnimationOf() const = 0;

    /**
     * @brief Flutter's `ModalRoute.setState`: runs `fn`, then builds the page
     * again.
     */
    void setState(const std::function<void()>& fn)
    {
        if (fn) fn();
        ++page_version_;
        route().changedInternalState();
    }

    /** @brief How many times setState() has asked for the page again. */
    int pageVersion() const noexcept { return page_version_; }

    /**
     * @brief The modal route `ctx` is in, whatever its result type, or
     * nullptr. The context depends on it, so it rebuilds when the route
     * becomes or stops being the top one.
     */
    static ModalRouteBase* of(BuildContext& ctx);

private:
    int page_version_ = 0;
};

namespace detail
{
    /// The widget a ModalRoute's layer is: its barrier, then its page in its transitions.
    WidgetRef buildModalScope(ModalRouteBase& route);
}

// ==========================================================================
// ModalRoute<T>
// ==========================================================================

/**
 * @brief Flutter's `ModalRoute<T>`: a route that covers the ones below with
 * a barrier, which takes every pointer (and pops the route on a tap if
 * barrierDismissible()), and shows its page in its transitions.
 */
template<typename T = void>
class ModalRoute : public TransitionRoute<T>, public ModalRouteBase
{
public:
    using TransitionRoute<T>::TransitionRoute;

    RouteBase& route() override { return *this; }

    std::shared_ptr<AnimationController> secondaryAnimationOf() const override
    {
        return this->secondaryAnimation();
    }

    WidgetRef buildLayer() override { return detail::buildModalScope(*this); }

    /** @brief Flutter's `ModalRoute.of<T>`: the ModalRoute<T> `ctx` is in, or nullptr. */
    static ModalRoute<T>* of(BuildContext& ctx)
    {
        return dynamic_cast<ModalRoute<T>*>(ModalRouteBase::of(ctx));
    }
};

// ==========================================================================
// PopupRoute<T>
// ==========================================================================

/**
 * @brief Flutter's `PopupRoute<T>`: a modal route shown over the current one,
 * which stays visible below it (menus, dialogs).
 */
template<typename T = void>
class PopupRoute : public ModalRoute<T>
{
public:
    using ModalRoute<T>::ModalRoute;

    bool opaque() const override { return false; }
    bool maintainState() const override { return true; }
    bool scopesFocus() const override { return true; }
};

} // namespace systems::leal::campello_widgets
