#pragma once

#include <campello_widgets/widgets/stateless_widget.hpp>
#include <campello_widgets/widgets/routes.hpp>
#include <campello_widgets/widgets/pages.hpp>
#include <campello_widgets/widgets/popup_menu.hpp>
#include <campello_widgets/ui/curves.hpp>
#include <campello_widgets/ui/future.hpp>
#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/ui/edge_insets.hpp>
#include <campello_widgets/ui/image_filter.hpp>
#include <chrono>
#include <functional>
#include <type_traits>
#include <optional>
#include <string>
#include <vector>
#include <campello_widgets/diagnostics/debug_assert.hpp>

namespace systems::leal::campello_widgets
{

    namespace detail
    {
        struct CapturedThemes;
        /// A dialog route's fade: `child`'s opacity `curve(animation)`.
        WidgetRef fadeDialogIn(std::shared_ptr<AnimationController> animation,
                               std::function<double(double)> curve, WidgetRef child);
        /// DialogRoute's page: `builder`'s, under `themes`, in a SafeArea if `safe_area`.
        WidgetRef dialogPage(const CapturedThemes& themes, const std::function<WidgetRef(BuildContext&)>& builder,
                             bool safe_area);
    }

    /**
     * @brief A container for a material design dialog.
     *
     * Dialog is a simple container with rounded corners, background color,
     * and elevation shadow. The content is provided by the child widget.
     *
     * For pre-built dialogs with title, content, and actions, use AlertDialog.
     *
     * Example:
     * @code
     * Dialog::create(
     *     Padding::create(EdgeInsets::all(24),
     *         Column::create({
     *             Text::create("Custom Dialog"),
     *             Text::create("Dialog content here"),
     *         })
     *     )
     * )
     * @endcode
     */
    class Dialog : public StatelessWidget
    {
    public:
        /** @brief The dialog's content. */
        WidgetRef child;

        /** @brief Background color. Falls back to Theme surface tokens when unset. */
        std::optional<Color> background_color;

        /** @brief Corner radius. */
        float border_radius = 8.0f;

        /** @brief Elevation shadow (0 for no shadow). */
        float elevation = 24.0f;

        /** @brief Minimum width. */
        float min_width = 280.0f;

        /** @brief Maximum width. */
        float max_width = 560.0f;

        /**
         * @brief When set, the dialog surface renders as a frosted/liquid-
         * glass panel — see `PopupMenuThemeData::backdrop_filter`'s doc for the
         * same mechanism. `background_color` (if set) becomes the glass
         * tint instead of a flat fill.
         */
        std::optional<ImageFilter> backdrop_filter;

        /**
         * @brief Between the dialog and the screen's edges (Flutter's
         * insetPadding: 40 px at the sides, 24 above and below). The dialog
         * is centred inside it.
         */
        EdgeInsets inset_padding = EdgeInsets::symmetric(24.0f, 40.0f);

        Dialog() = default;
        explicit Dialog(WidgetRef c) : child(std::move(c)) {}

        WidgetRef build(BuildContext& context) const override;

        // Factory methods
        static std::shared_ptr<Dialog> create(WidgetRef child)
        {
            return std::make_shared<Dialog>(std::move(child));
        }

        static std::shared_ptr<Dialog> create(WidgetRef child, Color bg, float radius = 8.0f)
        {
            auto d = std::make_shared<Dialog>(std::move(child));
            d->background_color = bg;
            d->border_radius = radius;
            return d;
        }
        void debugValidate() const override
        {
            CW_ASSERT_MSG(border_radius >= 0.0f, "Dialog.border_radius must be non-negative");
            CW_ASSERT_MSG(elevation >= 0.0f, "Dialog.elevation must be non-negative");
            CW_ASSERT_MSG(min_width >= 0.0f, "Dialog.min_width must be non-negative");
            CW_ASSERT_MSG(max_width >= 0.0f, "Dialog.max_width must be non-negative");
            CW_ASSERT_MSG(min_width <= max_width, "Dialog.min_width must be less than or equal to max_width");

        }

    };

    /**
     * @brief A material design alert dialog.
     *
     * AlertDialog is a pre-built dialog with optional title, content,
     * and action buttons. It follows Material Design guidelines for
     * spacing, typography, and button placement.
     *
     * Example:
     * @code
     * AlertDialog::create(
     *     "Confirm Delete",
     *     "Are you sure you want to delete this item?",
     *     {
     *         AlertDialogAction::create("Cancel", [] {}),
     *         AlertDialogAction::create("Delete", Colors::red, [] { doDelete(); }),
     *     }
     * )
     * @endcode
     */
    class AlertDialog : public StatelessWidget
    {
    public:
        /** @brief Optional title text. */
        std::string title;

        /** @brief Optional content text or widget. */
        std::string content_text;
        WidgetRef content_widget;

        /** @brief Action buttons (typically TextButton). */
        std::vector<WidgetRef> actions;

        /** @brief Background color. Falls back to Theme surface tokens when unset. */
        std::optional<Color> background_color;

        AlertDialog() = default;

        WidgetRef build(BuildContext& context) const override;

        // Factory methods

        /**
         * @brief Creates an alert dialog with text content.
         */
        static std::shared_ptr<AlertDialog> create(
            const std::string& title,
            const std::string& content,
            std::vector<WidgetRef> actions)
        {
            auto d = std::make_shared<AlertDialog>();
            d->title = title;
            d->content_text = content;
            d->actions = std::move(actions);
            return d;
        }

        /**
         * @brief Creates an alert dialog with custom content widget.
         */
        static std::shared_ptr<AlertDialog> createWithWidget(
            const std::string& title,
            WidgetRef content,
            std::vector<WidgetRef> actions)
        {
            auto d = std::make_shared<AlertDialog>();
            d->title = title;
            d->content_widget = std::move(content);
            d->actions = std::move(actions);
            return d;
        }
    };

    /**
     * @brief A simple text button for use in dialogs.
     *
     * This is a convenience widget that creates a styled text button.
     * In a full implementation, this would be a separate TextButton widget.
     */
    class DialogAction : public StatelessWidget
    {
    public:
        std::string text;
        Color text_color = Color::fromRGB(0.051f, 0.545f, 0.553f);  // Material Blue
        std::function<void()> on_pressed;

        DialogAction() = default;
        DialogAction(std::string t, std::function<void()> on_press)
            : text(std::move(t))
            , on_pressed(std::move(on_press))
        {}
        DialogAction(std::string t, Color c, std::function<void()> on_press)
            : text(std::move(t))
            , text_color(c)
            , on_pressed(std::move(on_press))
        {}

        WidgetRef build(BuildContext& context) const override;

        // Factory
        static std::shared_ptr<DialogAction> create(
            std::string text,
            std::function<void()> on_press)
        {
            return std::make_shared<DialogAction>(std::move(text), std::move(on_press));
        }

        static std::shared_ptr<DialogAction> create(
            std::string text,
            Color color,
            std::function<void()> on_press)
        {
            return std::make_shared<DialogAction>(
                std::move(text), color, std::move(on_press));
        }
    };

    // -------------------------------------------------------------------------
    // RawDialogRoute, DialogRoute, showDialog
    // -------------------------------------------------------------------------

    /** @brief Flutter's `WidgetBuilder`. */
    using WidgetBuilder = std::function<WidgetRef(BuildContext&)>;

    /**
     * @brief Flutter's `RawDialogRoute<T>`: a popup route showing
     * `page_builder`'s page over a barrier, faded in (or by
     * `transition_builder`). Its result is what it is popped with.
     */
    template<typename T = void>
    class RawDialogRoute : public PopupRoute<T>
    {
    public:
        RoutePageBuilder          page_builder;
        RouteTransitionsBuilder   transition_builder;   ///< A linear fade when unset.
        bool                      barrier_dismissible = true;
        std::optional<Color>      barrier_color       = Color::fromRGBA(0.0f, 0.0f, 0.0f, 0.5f);
        std::string               barrier_label;
        std::chrono::milliseconds transition_duration{200};

        explicit RawDialogRoute(RoutePageBuilder page, RouteSettings settings = {})
            : PopupRoute<T>(std::move(settings)), page_builder(std::move(page)) {}

        std::chrono::milliseconds transitionDuration() const override { return transition_duration; }
        bool                 barrierDismissible() const override { return barrier_dismissible; }
        std::optional<Color> barrierColor() const override       { return barrier_color; }
        std::string          barrierLabel() const override       { return barrier_label; }

        WidgetRef buildPage(BuildContext& ctx, std::shared_ptr<AnimationController> animation,
                            std::shared_ptr<AnimationController> secondary_animation) override
        {
            CW_ASSERT_MSG(page_builder, "RawDialogRoute.page_builder must be set");
            return page_builder ? page_builder(ctx, std::move(animation), std::move(secondary_animation)) : nullptr;
        }

        WidgetRef buildTransitions(BuildContext& ctx, std::shared_ptr<AnimationController> animation,
                                   std::shared_ptr<AnimationController> secondary_animation,
                                   WidgetRef child) override
        {
            if (transition_builder)
                return transition_builder(ctx, std::move(animation), std::move(secondary_animation), std::move(child));
            return detail::fadeDialogIn(std::move(animation), Curves::linear, std::move(child));
        }
    };

    /** @brief showDialog()'s options (Flutter's named parameters). */
    struct ShowDialogOptions
    {
        /** @brief Whether a tap on the barrier (or Escape) dismisses the dialog. */
        bool                 barrier_dismissible = true;
        /** @brief Black at 54% by default (Flutter's Colors.black54). */
        std::optional<Color> barrier_color;
        std::string          barrier_label = "Dismiss";
        /** @brief Keep the dialog out of the media padding (a SafeArea). */
        bool                 use_safe_area = true;
        /** @brief Push on the outermost Navigator (Flutter's default), not the nearest. */
        bool                 use_root_navigator = true;
        RouteSettings        route_settings;
    };

    /**
     * @brief Flutter's `DialogRoute<T>`: a Material dialog's route. The page
     * is `builder`'s, under the themes of `ctx` (it is built under the
     * Navigator), in a SafeArea; it fades in along Curves::easeOut in 150 ms.
     */
    template<typename T = void>
    class DialogRoute : public RawDialogRoute<T>
    {
    public:
        DialogRoute(BuildContext& ctx, WidgetBuilder builder, const ShowDialogOptions& options = {})
            : RawDialogRoute<T>(makePage(detail::CapturedThemes::capture(ctx), std::move(builder), options.use_safe_area),
                                options.route_settings)
        {
            this->barrier_dismissible = options.barrier_dismissible;
            this->barrier_color       = options.barrier_color.value_or(Color::fromRGBA(0.0f, 0.0f, 0.0f, 0.54f));
            this->barrier_label       = options.barrier_label;
            this->transition_duration = std::chrono::milliseconds{150};
            this->transition_builder  = [](BuildContext&, std::shared_ptr<AnimationController> animation,
                                           std::shared_ptr<AnimationController>, WidgetRef child) {
                return detail::fadeDialogIn(std::move(animation), Curves::easeOut, std::move(child));
            };
        }

    private:
        static RoutePageBuilder makePage(detail::CapturedThemes themes, WidgetBuilder builder, bool safe_area)
        {
            return [themes = std::move(themes), builder = std::move(builder), safe_area](
                       BuildContext&, std::shared_ptr<AnimationController>, std::shared_ptr<AnimationController>) {
                return detail::dialogPage(themes, builder, safe_area);
            };
        }
    };

    /**
     * @brief Flutter's `showDialog<T>`: shows `builder`'s dialog on a
     * DialogRoute and returns a Future of its result: what it is popped
     * with (`Navigator::pop(ctx, value)` from inside it), empty when it is
     * dismissed (a tap on the barrier, Escape) or popped without one.
     *
     * @code
     * showDialog<bool>(ctx, [](BuildContext& c) {
     *     return AlertDialog::create("Delete?", "It can't be undone.", {
     *         DialogAction::create("Cancel", [&c] { Navigator::pop(c, false); }),
     *         DialogAction::create("Delete", [&c] { Navigator::pop(c, true); }),
     *     });
     * }).then([](std::optional<bool> yes) { if (yes.value_or(false)) remove(); });
     * @endcode
     *
     * Needs a Navigator above `ctx` (asserts otherwise, as Flutter does).
     */
    template<typename T = void>
    auto showDialog(BuildContext& ctx, WidgetBuilder builder, ShowDialogOptions options = {})
    {
        using Result = typename Route<T>::Result;
        NavigatorState* navigator = Navigator::of(ctx, options.use_root_navigator);
        CW_ASSERT_MSG(navigator, "showDialog needs a Navigator above the context");
        if (!navigator)
        {
            if constexpr (std::is_void_v<Result>) return Future<void>::value();
            else return Future<Result>::value(Result{});
        }
        return navigator->push(std::make_shared<DialogRoute<T>>(ctx, std::move(builder), options));
    }

} // namespace systems::leal::campello_widgets
