#pragma once

#include <campello_widgets/widgets/inherited_widget.hpp>
#include <campello_widgets/widgets/stateful_widget.hpp>
#include <campello_widgets/widgets/stateful_element.hpp>
#include <campello_widgets/widgets/routes.hpp>
#include <campello_widgets/ui/animation_controller.hpp>
#include <campello_widgets/diagnostics/debug_assert.hpp>
#include <campello_widgets/ui/rect.hpp>
#include <campello_widgets/ui/box_constraints.hpp>
#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/ui/edge_insets.hpp>
#include <campello_widgets/ui/future.hpp>
#include <campello_widgets/ui/image_filter.hpp>
#include <campello_widgets/ui/key.hpp>
#include <campello_widgets/ui/offset.hpp>
#include <campello_widgets/ui/relative_rect.hpp>
#include <campello_widgets/ui/size.hpp>
#include <campello_widgets/ui/system_mouse_cursor.hpp>
#include <campello_widgets/ui/text_style.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/**
 * @file popup_menu.hpp
 * Flutter's popup menus (material/popup_menu.dart): showMenu(), the entries
 * (PopupMenuItem, CheckedPopupMenuItem, PopupMenuDivider), PopupMenuButton
 * and PopupMenuTheme. A menu is a route: showMenu() pushes it on the
 * Navigator above the context, so a menu needs one (a Window has a root
 * Navigator; an app that builds its own root adds one).
 *
 * @code
 * // A context menu at the pointer (global == the root Navigator's space):
 * showMenu<int>(ctx, RelativeRect::fromSize(Rect::fromLTWH(p.x, p.y, 0, 0), screen),
 *               {std::make_shared<PopupMenuItem<int>>(1, std::make_shared<Text>("Copy")),
 *                std::make_shared<PopupMenuDivider<int>>(),
 *                std::make_shared<PopupMenuItem<int>>(2, std::make_shared<Text>("Delete"))})
 *     .then([](std::optional<int> v) { if (v) run(*v); });
 * @endcode
 */

namespace systems::leal::campello_widgets
{

    class DesignSystem;

    /** @brief Flutter's `kMinInteractiveDimension`: a menu item's height. */
    inline constexpr float kMinInteractiveDimension = 48.0f;

    /** @brief How long a menu takes to open and to close (Flutter's 300 ms). */
    inline constexpr std::chrono::milliseconds kPopupMenuDuration{300};

    /** @brief Where a PopupMenuButton opens its menu (Flutter's `PopupMenuPosition`). */
    enum class PopupMenuPosition
    {
        over,   ///< Over the button: the menu's top at the button's.
        under,  ///< Under the button: the menu's top at the button's bottom.
    };

    // ======================================================================
    // PopupMenuTheme
    // ======================================================================

    /**
     * @brief Flutter's `PopupMenuThemeData`: how menus look, for showMenu()
     * and PopupMenuButton below a PopupMenuTheme. Unset values come from the
     * Theme's tokens: Material 3's surface container, elevation level 2 (3),
     * a 4 px corner (Flutter's shape, as a radius here), 8 px above and below
     * the items, 14 px on-surface labels.
     */
    struct PopupMenuThemeData
    {
        std::optional<Color>             color;
        std::optional<float>             elevation;
        std::optional<float>             border_radius;
        std::optional<EdgeInsets>        menu_padding;
        std::optional<TextStyle>         text_style;      ///< Flutter's labelTextStyle.
        std::optional<PopupMenuPosition> position;        ///< PopupMenuButton's default.
        std::optional<Color>             icon_color;
        std::optional<float>             icon_size;
        /** @brief A frosted panel (campello's liquid glass): the backdrop filtered, `color` its tint. */
        std::optional<ImageFilter>       backdrop_filter;

        bool operator==(const PopupMenuThemeData&) const = default;
    };

    /** @brief Flutter's `PopupMenuTheme`: the PopupMenuThemeData for its subtree. */
    class PopupMenuTheme : public InheritedWidget
    {
    public:
        PopupMenuThemeData data;

        PopupMenuTheme() = default;
        PopupMenuTheme(PopupMenuThemeData d, WidgetRef c) : data(std::move(d)) { child = std::move(c); }

        /** @brief The nearest PopupMenuTheme's data, or an empty one. */
        static PopupMenuThemeData of(BuildContext& ctx);

        bool updateShouldNotify(const InheritedWidget& old_widget) const override;
    };

    // ======================================================================
    // Entries
    // ======================================================================

    /**
     * @brief Flutter's `PopupMenuEntry<T>`: something in a menu of T values.
     * `height` is what it takes before it has been laid out, for placing the
     * menu over its initial value.
     */
    template<typename T>
    class PopupMenuEntry : public StatefulWidget
    {
    public:
        float height = kMinInteractiveDimension;

        /** @brief Whether this entry is the one for `value` (the menu's initial value). */
        virtual bool represents(const std::optional<T>& value) const = 0;
    };

    template<typename T>
    using PopupMenuEntryRef = std::shared_ptr<const PopupMenuEntry<T>>;

    /** @brief Flutter's `PopupMenuItemBuilder<T>`. */
    template<typename T>
    using PopupMenuItemBuilder = std::function<std::vector<PopupMenuEntryRef<T>>(BuildContext&)>;

    namespace detail
    {
        /// What a PopupMenuItem<T> is drawn from, whatever its T.
        struct PopupMenuItemSpec
        {
            WidgetRef                        child;
            bool                             enabled = true;
            float                            height  = kMinInteractiveDimension;
            std::optional<EdgeInsets>        padding;
            std::optional<TextStyle>         text_style;
            std::optional<SystemMouseCursor> mouse_cursor;
            std::function<void()>            on_tap;   ///< The item's handleTap().
        };

        /// A menu item: its label in the menu's text style, at least `height`
        /// tall, 12 px in from the sides, highlighted on hover, `on_tap` on a tap.
        WidgetRef buildPopupMenuItem(BuildContext& ctx, const PopupMenuItemSpec& spec);

        /// CheckedPopupMenuItem's child: a check, faded in by `check`, then `child`.
        WidgetRef buildCheckedPopupMenuItemChild(BuildContext& ctx,
                                                 std::shared_ptr<AnimationController> check,
                                                 WidgetRef child, bool enabled);

        /// PopupMenuDivider: a divider in the middle of `height`.
        WidgetRef buildPopupMenuDivider(float height);
    }

    /**
     * @brief Flutter's `PopupMenuItem<T>`: a row of the menu; a tap pops the
     * menu with `value` (none: the menu closes without one, as cancelled),
     * then runs `on_tap`. T needs `==`, for represents().
     */
    template<typename T>
    class PopupMenuItem : public PopupMenuEntry<T>
    {
    public:
        std::optional<T>                 value;
        WidgetRef                        child;
        std::function<void()>            on_tap;
        bool                             enabled = true;
        std::optional<EdgeInsets>        padding;      ///< 12 px at the sides by default.
        std::optional<TextStyle>         text_style;   ///< Over the menu's text style.
        std::optional<SystemMouseCursor> mouse_cursor; ///< The design system's clickable cursor by default.

        PopupMenuItem() = default;
        PopupMenuItem(std::optional<T> v, WidgetRef c, bool is_enabled = true)
            : value(std::move(v)), child(std::move(c)), enabled(is_enabled) {}

        bool represents(const std::optional<T>& v) const override { return v == value; }

        std::unique_ptr<StateBase> createState() const override;
    };

    /** @brief Flutter's `PopupMenuItemState`: CheckedPopupMenuItem's state overrides it. */
    template<typename T, typename W = PopupMenuItem<T>>
    class PopupMenuItemState : public State<W>
    {
    public:
        /** @brief The item's content: its child by default. */
        virtual WidgetRef buildChild(BuildContext&) { return this->widget().child; }

        /** @brief Pops the menu with the item's value, then runs on_tap (Flutter's order). */
        virtual void handleTap()
        {
            const auto& w   = this->widget();
            const auto  tap = w.on_tap;
            const auto  v   = w.value;
            if (auto* ctx = this->element())
            {
                if (v) Navigator::pop(*ctx, *v);
                else   Navigator::pop(*ctx);
            }
            if (tap) tap();
        }

        WidgetRef build(BuildContext& ctx) override
        {
            const auto& w = this->widget();
            detail::PopupMenuItemSpec spec;
            spec.child        = buildChild(ctx);
            spec.enabled      = w.enabled;
            spec.height       = w.height;
            spec.padding      = w.padding;
            spec.text_style   = w.text_style;
            spec.mouse_cursor = w.mouse_cursor;
            spec.on_tap       = [this] { handleTap(); };
            return detail::buildPopupMenuItem(ctx, spec);
        }
    };

    template<typename T>
    std::unique_ptr<StateBase> PopupMenuItem<T>::createState() const
    {
        return std::make_unique<PopupMenuItemState<T>>();
    }

    /**
     * @brief Flutter's `CheckedPopupMenuItem<T>`: an item with a check mark
     * before it when `checked`. The check fades in or out (150 ms) as it is
     * tapped.
     */
    template<typename T>
    class CheckedPopupMenuItem : public PopupMenuItem<T>
    {
    public:
        bool checked = false;

        CheckedPopupMenuItem() = default;
        CheckedPopupMenuItem(std::optional<T> v, bool is_checked, WidgetRef c, bool is_enabled = true)
            : PopupMenuItem<T>(std::move(v), std::move(c), is_enabled), checked(is_checked) {}

        std::unique_ptr<StateBase> createState() const override;
    };

    template<typename T>
    class CheckedPopupMenuItemState : public PopupMenuItemState<T, CheckedPopupMenuItem<T>>
    {
    public:
        void initState() override
        {
            check_ = std::make_shared<AnimationController>(150.0);
            check_->setValue(this->widget().checked ? 1.0 : 0.0);
        }

        void didUpdateWidget(const Widget& old) override
        {
            if (static_cast<const CheckedPopupMenuItem<T>&>(old).checked != this->widget().checked)
                check_->setValue(this->widget().checked ? 1.0 : 0.0);
        }

        void dispose() override { check_->stop(); }

        WidgetRef buildChild(BuildContext& ctx) override
        {
            const auto& w = this->widget();
            return detail::buildCheckedPopupMenuItemChild(ctx, check_, w.child, w.enabled);
        }

        void handleTap() override
        {
            if (this->widget().checked) check_->reverse();
            else                        check_->forward();
            PopupMenuItemState<T, CheckedPopupMenuItem<T>>::handleTap();
        }

    private:
        std::shared_ptr<AnimationController> check_;
    };

    template<typename T>
    std::unique_ptr<StateBase> CheckedPopupMenuItem<T>::createState() const
    {
        return std::make_unique<CheckedPopupMenuItemState<T>>();
    }

    /**
     * @brief Flutter's `PopupMenuDivider`: a line between items, 16 px tall.
     * Flutter's is a `PopupMenuEntry<Never>`, in a menu of any type; here it
     * takes the menu's T.
     */
    template<typename T>
    class PopupMenuDivider : public PopupMenuEntry<T>
    {
    public:
        PopupMenuDivider() { this->height = 16.0f; }
        explicit PopupMenuDivider(float h) { this->height = h; }

        bool represents(const std::optional<T>&) const override { return false; }

        std::unique_ptr<StateBase> createState() const override
        {
            struct DividerState : State<PopupMenuDivider<T>>
            {
                WidgetRef build(BuildContext&) override
                {
                    return detail::buildPopupMenuDivider(this->widget().height);
                }
            };
            return std::make_unique<DividerState>();
        }
    };

    // ======================================================================
    // showMenu
    // ======================================================================

    /** @brief showMenu()'s options (Flutter's named parameters). */
    template<typename T>
    struct ShowMenuOptions
    {
        /** @brief The item that represents it is highlighted, and the menu opens over it. */
        std::optional<T>              initial_value;
        std::optional<Color>          color;
        std::optional<float>          elevation;
        std::optional<float>          border_radius;
        std::optional<EdgeInsets>     menu_padding;
        std::optional<ImageFilter>    backdrop_filter;
        /** @brief The menu's width limits: 112 to 280 px by default. */
        std::optional<BoxConstraints> constraints;
        std::string                   semantic_label;
        /** @brief Push on the outermost Navigator rather than the nearest. */
        bool                          use_root_navigator = false;
        RouteSettings                 route_settings;
    };

    namespace detail
    {
        /// What a menu is drawn with, whatever its T.
        struct PopupMenuBody
        {
            std::vector<WidgetRef>                        items;
            std::vector<bool>                             highlighted;  ///< Represents the initial value.
            std::shared_ptr<AnimationController>          animation;
            std::shared_ptr<std::vector<std::optional<Size>>> item_sizes;
            PopupMenuThemeData                            style;        ///< Over the PopupMenuTheme.
            std::optional<BoxConstraints>                 constraints;
            std::string                                   semantic_label;
        };

        /// Flutter's `_PopupMenu`: the panel, its items fading in one after
        /// another as it grows (and all fading out as it closes).
        WidgetRef buildPopupMenu(const PopupMenuBody& body);

        /// Flutter's `_PopupMenuRouteLayout`, with the media padding taken off:
        /// `menu` placed at `position`, over the selected item if any, inside
        /// the screen.
        WidgetRef buildPopupMenuRouteLayout(BuildContext& ctx, const RelativeRect& position,
                                            std::shared_ptr<std::vector<std::optional<Size>>> item_sizes,
                                            std::optional<int> selected_item_index, WidgetRef menu);

        /// Flutter's `InheritedTheme.capture`: the themes at showMenu()'s
        /// context, for the menu built under the Navigator.
        struct CapturedThemes
        {
            std::shared_ptr<const DesignSystem> design_system;
            bool                                has_design_system = false;
            std::optional<PopupMenuThemeData>   popup_menu_theme;

            static CapturedThemes capture(BuildContext& ctx);
            WidgetRef wrap(WidgetRef child) const;
        };

        /// Flutter's `_PopupMenuRoute<T>`.
        template<typename T>
        class PopupMenuRoute : public PopupRoute<T>
        {
        public:
            PopupMenuRoute(RelativeRect position, std::vector<PopupMenuEntryRef<T>> items,
                           ShowMenuOptions<T> options, CapturedThemes themes)
                : PopupRoute<T>(options.route_settings)
                , position_(position)
                , items_(std::move(items))
                , item_sizes_(std::make_shared<std::vector<std::optional<Size>>>(items_.size()))
                , options_(std::move(options))
                , themes_(std::move(themes))
            {}

            std::chrono::milliseconds transitionDuration() const override { return kPopupMenuDuration; }

            bool                 barrierDismissible() const override { return true; }
            std::optional<Color> barrierColor() const override { return std::nullopt; }
            std::string          barrierLabel() const override { return "Dismiss menu"; }

            WidgetRef buildPage(BuildContext& ctx, std::shared_ptr<AnimationController> animation,
                                std::shared_ptr<AnimationController>) override
            {
                std::optional<int> selected;
                PopupMenuBody body;
                body.items.reserve(items_.size());
                for (size_t i = 0; i < items_.size(); ++i)
                {
                    const bool initial = options_.initial_value.has_value() && items_[i]->represents(options_.initial_value);
                    if (initial && !selected) selected = static_cast<int>(i);
                    body.items.push_back(items_[i]);
                    body.highlighted.push_back(initial);
                }
                body.animation              = std::move(animation);
                body.item_sizes             = item_sizes_;
                body.style.color            = options_.color;
                body.style.elevation        = options_.elevation;
                body.style.border_radius    = options_.border_radius;
                body.style.menu_padding     = options_.menu_padding;
                body.style.backdrop_filter  = options_.backdrop_filter;
                body.constraints            = options_.constraints;
                body.semantic_label         = options_.semantic_label;
                return buildPopupMenuRouteLayout(ctx, position_, item_sizes_, selected,
                                                 themes_.wrap(buildPopupMenu(body)));
            }

        private:
            RelativeRect                                      position_;
            std::vector<PopupMenuEntryRef<T>>                 items_;
            std::shared_ptr<std::vector<std::optional<Size>>> item_sizes_;
            ShowMenuOptions<T>                                options_;
            CapturedThemes                                    themes_;
        };
    }

    /**
     * @brief Flutter's `showMenu<T>`: opens a menu of `items` at `position`
     * (relative to the Navigator, which for the root one is the window) and
     * returns a Future of the chosen value: empty when the menu is dismissed
     * or an item without a value is chosen.
     *
     * The menu's top is at `position.top`, or the initial value's item is
     * over the middle of `position`. Its left edge is at `position.left`
     * when there is more room to the right (its right edge at
     * `position.right` otherwise; by the text direction when equal). It
     * stays 8 px inside the screen and is 112 to 280 px wide, in 56 px steps.
     *
     * Needs a Navigator above `ctx` (asserts otherwise, as Flutter does).
     */
    template<typename T>
    Future<std::optional<T>> showMenu(BuildContext& ctx, const RelativeRect& position,
                                      std::vector<PopupMenuEntryRef<T>> items,
                                      ShowMenuOptions<T> options = {})
    {
        CW_ASSERT_MSG(!items.empty(), "showMenu with no items");
        NavigatorState* navigator = Navigator::of(ctx, options.use_root_navigator);
        CW_ASSERT_MSG(navigator, "showMenu needs a Navigator above the context");
        if (!navigator) return Future<std::optional<T>>::value(std::nullopt);
        auto themes = detail::CapturedThemes::capture(ctx);
        return navigator->push(std::make_shared<detail::PopupMenuRoute<T>>(
            position, std::move(items), std::move(options), std::move(themes)));
    }

    // ======================================================================
    // PopupMenuButton
    // ======================================================================

    namespace detail
    {
        /// What PopupMenuButton needs to know of where it is.
        struct PopupMenuButtonGeometry
        {
            bool   found = false;
            Rect   button;     ///< On screen.
            Rect   navigator;  ///< On screen.
        };

        /// The button (by its key) and the Navigator, on screen as of the last paint.
        PopupMenuButtonGeometry popupMenuButtonGeometry(const GlobalKey& button, NavigatorState& navigator,
                                                        BuildContext& ctx);

        struct PopupMenuButtonSpec
        {
            std::shared_ptr<GlobalKey>       key;
            WidgetRef                        child;
            WidgetRef                        icon;
            std::optional<float>             icon_size;
            std::optional<Color>             icon_color;
            EdgeInsets                       padding;
            std::optional<std::string>       tooltip;
            bool                             enabled = true;
            std::function<void()>            on_pressed;
        };

        /// The button: `child`, or an icon button (the "more" icon by
        /// default), with the "Show menu" tooltip.
        WidgetRef buildPopupMenuButton(BuildContext& ctx, const PopupMenuButtonSpec& spec);
    }

    /**
     * @brief Flutter's `PopupMenuButton<T>`: a button that opens a menu of
     * the entries `item_builder` gives. Choosing one calls `on_selected`
     * with its value; dismissing the menu calls `on_canceled`.
     *
     * @code
     * auto b = std::make_shared<PopupMenuButton<std::string>>();
     * b->item_builder = [](BuildContext&) {
     *     return std::vector<PopupMenuEntryRef<std::string>>{
     *         std::make_shared<PopupMenuItem<std::string>>("edit", std::make_shared<Text>("Edit")),
     *         std::make_shared<PopupMenuItem<std::string>>("delete", std::make_shared<Text>("Delete")),
     *     };
     * };
     * b->on_selected = [](const std::string& v) { run(v); };
     * @endcode
     */
    template<typename T>
    class PopupMenuButton : public StatefulWidget
    {
    public:
        PopupMenuItemBuilder<T>          item_builder;
        std::optional<T>                 initial_value;
        std::function<void()>            on_opened;
        std::function<void(const T&)>    on_selected;
        std::function<void()>            on_canceled;
        /** @brief "Show menu" by default; empty for none. */
        std::optional<std::string>       tooltip;
        /** @brief The trigger; an icon button with `icon` (the "more" icon) when unset. */
        WidgetRef                        child;
        WidgetRef                        icon;
        std::optional<float>             icon_size;
        std::optional<Color>             icon_color;
        /** @brief Around the icon button's icon. */
        EdgeInsets                       padding = EdgeInsets::all(8.0f);
        /** @brief Added to where the menu opens. */
        Offset                           offset{0.0f, 0.0f};
        bool                             enabled = true;
        /** @brief Over the button (Flutter's default) or under it; the PopupMenuTheme's, then over. */
        std::optional<PopupMenuPosition> position;
        bool                             use_root_navigator = false;
        // The menu's look (unset: the PopupMenuTheme's, then the tokens').
        std::optional<Color>             color;
        std::optional<float>             elevation;
        std::optional<float>             border_radius;
        std::optional<EdgeInsets>        menu_padding;
        std::optional<ImageFilter>       backdrop_filter;
        std::optional<BoxConstraints>    constraints;

        std::unique_ptr<StateBase> createState() const override;
    };

    /** @brief Flutter's `PopupMenuButtonState<T>`. */
    template<typename T>
    class PopupMenuButtonState : public State<PopupMenuButton<T>>
    {
    public:
        void initState() override { key_ = std::make_shared<GlobalKey>(); }
        void dispose() override { *alive_ = false; }

        /** @brief Opens the menu, as a tap on the button does. */
        void showButtonMenu()
        {
            auto* ctx = this->element();
            if (!ctx) return;
            const auto& w = this->widget();
            NavigatorState* navigator = Navigator::of(*ctx, w.use_root_navigator);
            CW_ASSERT_MSG(navigator, "PopupMenuButton needs a Navigator above it");
            if (!navigator) return;

            const auto where = detail::popupMenuButtonGeometry(*key_, *navigator, *ctx);
            if (!where.found) return;
            const PopupMenuThemeData theme = PopupMenuTheme::of(*ctx);
            Offset offset = w.offset;
            if (w.position.value_or(theme.position.value_or(PopupMenuPosition::over)) == PopupMenuPosition::under)
            {
                offset = Offset{0.0f, where.button.height} + w.offset;
                // Under the icon, not under the icon button's padding.
                if (!w.child) offset = offset - Offset{0.0f, (w.padding.top + w.padding.bottom) / 2.0f};
            }
            const Rect button = Rect::fromLTWH(where.button.x + offset.x - where.navigator.x,
                                               where.button.y + offset.y - where.navigator.y,
                                               where.button.width, where.button.height);
            const RelativeRect position = RelativeRect::fromSize(button, where.navigator.size());

            auto items = w.item_builder ? w.item_builder(*ctx) : std::vector<PopupMenuEntryRef<T>>{};
            if (items.empty()) return;   // only with something to show
            if (w.on_opened) w.on_opened();

            ShowMenuOptions<T> options;
            options.initial_value      = w.initial_value;
            options.color              = w.color;
            options.elevation          = w.elevation;
            options.border_radius      = w.border_radius;
            options.menu_padding       = w.menu_padding;
            options.backdrop_filter    = w.backdrop_filter;
            options.constraints        = w.constraints;
            options.use_root_navigator = w.use_root_navigator;
            auto alive = alive_;
            showMenu<T>(*ctx, position, std::move(items), std::move(options))
                .then([this, alive](std::optional<T> value) {
                    if (!*alive) return;
                    const auto& now = this->widget();
                    if (!value) { if (now.on_canceled) now.on_canceled(); return; }
                    if (now.on_selected) now.on_selected(*value);
                });
        }

        WidgetRef build(BuildContext& ctx) override
        {
            const auto& w = this->widget();
            detail::PopupMenuButtonSpec spec;
            spec.key        = key_;
            spec.child      = w.child;
            spec.icon       = w.icon;
            spec.icon_size  = w.icon_size;
            spec.icon_color = w.icon_color;
            spec.padding    = w.padding;
            spec.tooltip    = w.tooltip;
            spec.enabled    = w.enabled;
            spec.on_pressed = [this] { showButtonMenu(); };
            return detail::buildPopupMenuButton(ctx, spec);
        }

    private:
        std::shared_ptr<GlobalKey> key_;
        std::shared_ptr<bool>      alive_ = std::make_shared<bool>(true);
    };

    template<typename T>
    std::unique_ptr<StateBase> PopupMenuButton<T>::createState() const
    {
        return std::make_unique<PopupMenuButtonState<T>>();
    }

} // namespace systems::leal::campello_widgets
