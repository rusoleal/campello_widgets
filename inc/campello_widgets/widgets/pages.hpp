#pragma once

#include <campello_widgets/widgets/routes.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace systems::leal::campello_widgets
{

/** @brief Flutter's `RoutePageBuilder`: builds a route's page. */
using RoutePageBuilder = std::function<WidgetRef(BuildContext&,
                                                 std::shared_ptr<AnimationController> animation,
                                                 std::shared_ptr<AnimationController> secondary_animation)>;

/** @brief Flutter's `RouteTransitionsBuilder`: wraps a page in its transitions. */
using RouteTransitionsBuilder = std::function<WidgetRef(BuildContext&,
                                                        std::shared_ptr<AnimationController> animation,
                                                        std::shared_ptr<AnimationController> secondary_animation,
                                                        WidgetRef child)>;

// ==========================================================================
// PageRoute<T>
// ==========================================================================

/**
 * @brief Flutter's `PageRoute<T>`: a modal route that replaces the whole
 * screen once it is in (opaque), with a clear barrier that a tap doesn't
 * dismiss.
 */
template<typename T = void>
class PageRoute : public ModalRoute<T>
{
public:
    using ModalRoute<T>::ModalRoute;

    /** @brief Flutter's `fullscreenDialog`: the page is a dialog that fills the screen. */
    bool fullscreenDialog = false;

    bool opaque() const override { return true; }
    bool barrierDismissible() const override { return false; }
    std::optional<Color> barrierColor() const override { return std::nullopt; }
    std::string barrierLabel() const override { return {}; }
};

// ==========================================================================
// PageRouteBuilder<T>
// ==========================================================================

/**
 * @brief Flutter's `PageRouteBuilder<T>`: a page route made of callbacks.
 *
 * `page_builder` builds the page; `transitions_builder` wraps it (the page
 * as it is, by default: no transition). The other fields are Flutter's,
 * with its defaults; set them before pushing the route.
 */
template<typename T = void>
class PageRouteBuilder : public PageRoute<T>
{
public:
    RoutePageBuilder          page_builder;
    RouteTransitionsBuilder   transitions_builder;
    std::chrono::milliseconds transition_duration{300};
    std::chrono::milliseconds reverse_transition_duration{300};
    bool                      is_opaque           = true;
    bool                      barrier_dismissible = false;
    std::optional<Color>      barrier_color;
    std::string               barrier_label;
    bool                      maintain_state      = true;

    explicit PageRouteBuilder(RoutePageBuilder page, RouteSettings settings = {})
        : PageRoute<T>(std::move(settings)), page_builder(std::move(page)) {}

    PageRouteBuilder(RoutePageBuilder page, RouteTransitionsBuilder transitions, RouteSettings settings = {})
        : PageRoute<T>(std::move(settings)), page_builder(std::move(page)), transitions_builder(std::move(transitions)) {}

    std::chrono::milliseconds transitionDuration() const override        { return transition_duration; }
    std::chrono::milliseconds reverseTransitionDuration() const override { return reverse_transition_duration; }
    bool                 opaque() const override             { return is_opaque; }
    bool                 barrierDismissible() const override { return barrier_dismissible; }
    std::optional<Color> barrierColor() const override       { return barrier_color; }
    std::string          barrierLabel() const override       { return barrier_label; }
    bool                 maintainState() const override      { return maintain_state; }

    WidgetRef buildPage(BuildContext& ctx,
                        std::shared_ptr<AnimationController> animation,
                        std::shared_ptr<AnimationController> secondary_animation) override
    {
        CW_ASSERT_MSG(page_builder, "PageRouteBuilder.page_builder must be set");
        return page_builder ? page_builder(ctx, std::move(animation), std::move(secondary_animation)) : nullptr;
    }

    WidgetRef buildTransitions(BuildContext& ctx,
                               std::shared_ptr<AnimationController> animation,
                               std::shared_ptr<AnimationController> secondary_animation,
                               WidgetRef child) override
    {
        if (!transitions_builder) return child;
        return transitions_builder(ctx, std::move(animation), std::move(secondary_animation), std::move(child));
    }
};

namespace detail
{
    /// MaterialPageRoute's transition: the page slides in from the end side.
    WidgetRef slideInFromEnd(BuildContext& ctx, std::shared_ptr<AnimationController> animation, WidgetRef child);
}

// ==========================================================================
// MaterialPageRoute<T>
// ==========================================================================

/**
 * @brief Flutter's `MaterialPageRoute<T>`: a page route from a builder.
 *
 * The page slides in from the end side (the right, or the left right to
 * left) in 300 ms and back out on pop, as this library's PageRoute always
 * did. Flutter's picks the platform's transition from the theme
 * (`PageTransitionsTheme`), which this library doesn't have yet.
 *
 * @code
 * Navigator::push(ctx, std::make_shared<MaterialPageRoute<std::string>>(
 *     [](BuildContext&) { return std::make_shared<PickerScreen>(); }))
 *     .then([](std::optional<std::string> picked) { ... });
 * @endcode
 */
template<typename T = void>
class MaterialPageRoute : public PageRoute<T>
{
public:
    std::function<WidgetRef(BuildContext&)> builder;
    bool                                    maintain_state = true;

    explicit MaterialPageRoute(std::function<WidgetRef(BuildContext&)> b,
                               RouteSettings settings = {},
                               bool maintain = true,
                               bool fullscreen_dialog = false)
        : PageRoute<T>(std::move(settings)), builder(std::move(b)), maintain_state(maintain)
    {
        this->fullscreenDialog = fullscreen_dialog;
    }

    std::chrono::milliseconds transitionDuration() const override { return std::chrono::milliseconds{300}; }
    bool maintainState() const override { return maintain_state; }

    WidgetRef buildPage(BuildContext& ctx,
                        std::shared_ptr<AnimationController>,
                        std::shared_ptr<AnimationController>) override
    {
        CW_ASSERT_MSG(builder, "MaterialPageRoute.builder must be set");
        return builder ? builder(ctx) : nullptr;
    }

    WidgetRef buildTransitions(BuildContext& ctx,
                               std::shared_ptr<AnimationController> animation,
                               std::shared_ptr<AnimationController>,
                               WidgetRef child) override
    {
        return detail::slideInFromEnd(ctx, std::move(animation), std::move(child));
    }
};

} // namespace systems::leal::campello_widgets
