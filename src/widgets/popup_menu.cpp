#include <campello_widgets/widgets/popup_menu.hpp>
#include <campello_widgets/widgets/align.hpp>
#include <campello_widgets/widgets/animated_builder.hpp>
#include <campello_widgets/widgets/backdrop_filter.hpp>
#include <campello_widgets/widgets/center.hpp>
#include <campello_widgets/widgets/colored_box.hpp>
#include <campello_widgets/widgets/column.hpp>
#include <campello_widgets/widgets/constrained_box.hpp>
#include <campello_widgets/widgets/custom_single_child_layout.hpp>
#include <campello_widgets/widgets/decorated_box.hpp>
#include <campello_widgets/widgets/default_text_style.hpp>
#include <campello_widgets/widgets/directionality.hpp>
#include <campello_widgets/widgets/divider.hpp>
#include <campello_widgets/widgets/fade_transition.hpp>
#include <campello_widgets/widgets/gesture_detector.hpp>
#include <campello_widgets/widgets/intrinsic_width.hpp>
#include <campello_widgets/widgets/media_query.hpp>
#include <campello_widgets/widgets/mouse_region.hpp>
#include <campello_widgets/widgets/opacity.hpp>
#include <campello_widgets/widgets/padding.hpp>
#include <campello_widgets/widgets/row.hpp>
#include <campello_widgets/widgets/single_child_render_object_widget.hpp>
#include <campello_widgets/widgets/single_child_scroll_view.hpp>
#include <campello_widgets/widgets/sized_box.hpp>
#include <campello_widgets/widgets/stateful_element.hpp>
#include <campello_widgets/widgets/text.hpp>
#include <campello_widgets/widgets/theme.hpp>
#include <campello_widgets/widgets/tooltip.hpp>
#include <campello_widgets/ui/box_decoration.hpp>
#include <campello_widgets/ui/box_shadow.hpp>
#include <campello_widgets/ui/design_system.hpp>
#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/render_gesture_detector.hpp>

#include <algorithm>
#include <limits>

namespace systems::leal::campello_widgets
{

    // ======================================================================
    // PopupMenuTheme
    // ======================================================================

    PopupMenuThemeData PopupMenuTheme::of(BuildContext& ctx)
    {
        const auto* theme = ctx.dependOnInheritedWidgetOfExactType<PopupMenuTheme>();
        return theme ? theme->data : PopupMenuThemeData{};
    }

    bool PopupMenuTheme::updateShouldNotify(const InheritedWidget& old_widget) const
    {
        return !(data == static_cast<const PopupMenuTheme&>(old_widget).data);
    }

    namespace detail
    {
        namespace
        {
            constexpr float kMenuMinWidth       = 2.0f * 56.0f;  // Flutter's _kMenuMinWidth
            constexpr float kMenuMaxWidth       = 5.0f * 56.0f;  // _kMenuMaxWidth
            constexpr float kMenuWidthStep      = 56.0f;          // _kMenuWidthStep
            constexpr float kMenuVerticalPadding = 8.0f;          // _kMenuVerticalPadding
            constexpr float kMenuScreenPadding  = 8.0f;           // _kMenuScreenPadding
            constexpr float kMenuItemPadding    = 12.0f;          // Material 3's horizontal item padding
            constexpr float kMenuCloseIntervalEnd = 2.0f / 3.0f;  // _kMenuCloseIntervalEnd

            /// Flutter's Interval(begin, end) curve.
            double interval(double begin, double end, double t)
            {
                if (end <= begin) return t >= end ? 1.0 : 0.0;
                return std::clamp((t - begin) / (end - begin), 0.0, 1.0);
            }

            /// The menu's resolved look: the overrides, then the PopupMenuTheme, then the tokens.
            struct MenuStyle
            {
                Color                      color;
                float                      elevation;
                float                      border_radius;
                EdgeInsets                 menu_padding;
                TextStyle                  text_style;
                std::optional<ImageFilter> backdrop_filter;
                Color                      on_surface;
            };

            MenuStyle resolve(BuildContext& ctx, const PopupMenuThemeData& over)
            {
                const PopupMenuThemeData theme  = PopupMenuTheme::of(ctx);
                const DesignTokens*      tokens = Theme::tokensOf(ctx);
                const DesignTokens       fallback{};
                const DesignTokens&      t      = tokens ? *tokens : fallback;

                MenuStyle s;
                s.on_surface      = t.colors.on_surface;
                s.color           = over.color.value_or(theme.color.value_or(t.colors.surface_container));
                s.elevation       = over.elevation.value_or(theme.elevation.value_or(t.elevation.level2));
                s.border_radius   = over.border_radius.value_or(theme.border_radius.value_or(t.shape.radius_sm));
                s.menu_padding    = over.menu_padding.value_or(theme.menu_padding.value_or(
                                        EdgeInsets::symmetric(kMenuVerticalPadding, 0.0f)));
                s.backdrop_filter = over.backdrop_filter ? over.backdrop_filter : theme.backdrop_filter;
                TextStyle text;
                text.font_size = 14.0f;
                text.color     = t.colors.on_surface;
                if (theme.text_style) text = text.merge(*theme.text_style);
                if (over.text_style)  text = text.merge(*over.text_style);
                s.text_style = text;
                return s;
            }

            Color withAlpha(Color c, float alpha) { c.a *= alpha; return c; }

            // --------------------------------------------------------------
            // An item's ink: hover highlight, cursor, tap
            // --------------------------------------------------------------

            class MenuItemInk : public StatefulWidget
            {
            public:
                WidgetRef             child;
                bool                  enabled = true;
                SystemMouseCursor     cursor  = SystemMouseCursor::pointer;
                Color                 hover_color;
                std::function<void()> on_tap;

                std::unique_ptr<StateBase> createState() const override;
            };

            class MenuItemInkState : public State<MenuItemInk>
            {
            public:
                WidgetRef build(BuildContext&) override
                {
                    const auto& w = widget();
                    WidgetRef content = w.child;
                    if (hovered_ && w.enabled)
                        content = std::make_shared<ColoredBox>(w.hover_color, content);

                    auto region      = std::make_shared<MouseRegion>();
                    region->cursor   = w.enabled ? w.cursor : SystemMouseCursor::arrow;
                    region->on_enter = [this] { setState([this] { hovered_ = true; }); };
                    region->on_exit  = [this] { setState([this] { hovered_ = false; }); };
                    if (!w.enabled) { region->child = content; return region; }

                    auto tap      = std::make_shared<GestureDetector>();
                    tap->behavior = HitTestBehavior::opaque;
                    tap->on_tap   = w.on_tap;
                    tap->child    = content;
                    region->child = tap;
                    return region;
                }

            private:
                bool hovered_ = false;
            };

            std::unique_ptr<StateBase> MenuItemInk::createState() const
            {
                return std::make_unique<MenuItemInkState>();
            }

            // --------------------------------------------------------------
            // Flutter's _MenuItem: reports its size when laid out
            // --------------------------------------------------------------

            class RenderMenuItem : public RenderBox
            {
            public:
                std::function<void(Size)> on_layout;

                void performLayout() override
                {
                    if (child_) { layoutChild(*child_, constraints_); size_ = child_->size(); }
                    else size_ = constraints_.constrain(Size::zero());
                    if (on_layout) on_layout(size_);
                }
            };

            class MenuItemSize : public SingleChildRenderObjectWidget
            {
            public:
                std::function<void(Size)> on_layout;

                std::shared_ptr<RenderObject> createRenderObject() const override
                {
                    auto r = std::make_shared<RenderMenuItem>();
                    r->on_layout = on_layout;
                    return r;
                }
                void updateRenderObject(RenderObject& ro) const override
                {
                    static_cast<RenderMenuItem&>(ro).on_layout = on_layout;
                }
            };

            // --------------------------------------------------------------
            // Flutter's _PopupMenuRouteLayout
            // --------------------------------------------------------------

            class PopupMenuRouteLayout : public SingleChildLayoutDelegate
            {
            public:
                RelativeRect                                      position;
                std::shared_ptr<std::vector<std::optional<Size>>> item_sizes;
                std::optional<int>                                selected_item_index;
                TextDirection                                     text_direction = TextDirection::ltr;
                EdgeInsets                                        padding;

                BoxConstraints getConstraintsForChild(const BoxConstraints& constraints) const override
                {
                    // The menu can be at most the size of the screen, less
                    // 8 px on each side and the media padding.
                    const EdgeInsets inset{padding.left + kMenuScreenPadding, padding.top + kMenuScreenPadding,
                                           padding.right + kMenuScreenPadding, padding.bottom + kMenuScreenPadding};
                    return BoxConstraints::loose({constraints.max_width, constraints.max_height}).deflate(inset);
                }

                Offset getPositionForChild(const Size& size, const Size& child_size) const override
                {
                    // The ideal vertical position: the top of the button, or
                    // the selected item over the middle of the button.
                    float y = position.top;
                    if (selected_item_index && item_sizes)
                    {
                        float selected_offset = kMenuVerticalPadding;
                        const int n = static_cast<int>(item_sizes->size());
                        for (int i = 0; i < *selected_item_index && i < n; ++i)
                            if ((*item_sizes)[i]) selected_offset += (*item_sizes)[i]->height;
                        if (*selected_item_index < n && (*item_sizes)[*selected_item_index])
                            selected_offset += (*item_sizes)[*selected_item_index]->height / 2.0f;
                        const float button_height = size.height - position.top - position.bottom;
                        y = y + button_height / 2.0f - selected_offset;
                    }

                    // The ideal horizontal position: grow away from the
                    // nearer edge, aligned to the button's edge on that side.
                    float x;
                    if (position.left > position.right)
                        x = size.width - position.right - child_size.width;
                    else if (position.left < position.right)
                        x = position.left;
                    else
                        x = text_direction == TextDirection::rtl ? size.width - position.right - child_size.width
                                                                 : position.left;

                    // Inside the screen, 8 px from its edges.
                    if (x < kMenuScreenPadding + padding.left)
                        x = kMenuScreenPadding + padding.left;
                    else if (x + child_size.width > size.width - kMenuScreenPadding - padding.right)
                        x = size.width - child_size.width - kMenuScreenPadding - padding.right;
                    if (y < kMenuScreenPadding + padding.top)
                        y = kMenuScreenPadding + padding.top;
                    else if (y + child_size.height > size.height - kMenuScreenPadding - padding.bottom)
                        y = size.height - child_size.height - kMenuScreenPadding - padding.bottom;
                    return Offset{x, y};
                }

                bool shouldRelayout(const SingleChildLayoutDelegate& old) const override
                {
                    const auto& o = static_cast<const PopupMenuRouteLayout&>(old);
                    return !(position == o.position) || selected_item_index != o.selected_item_index
                        || text_direction != o.text_direction || !(padding == o.padding)
                        || item_sizes != o.item_sizes;
                }
            };

            // --------------------------------------------------------------
            // Flutter's _PopupMenu
            // --------------------------------------------------------------

            class PopupMenuPanel : public StatefulWidget
            {
            public:
                PopupMenuBody body;
                std::unique_ptr<StateBase> createState() const override;
            };

            class PopupMenuPanelState : public State<PopupMenuPanel>
            {
            public:
                void initState() override { listen(); }
                void didUpdateWidget(const Widget& old) override
                {
                    if (static_cast<const PopupMenuPanel&>(old).body.animation != widget().body.animation)
                    { unlisten(); listen(); }
                }
                void dispose() override { unlisten(); }

                WidgetRef build(BuildContext& ctx) override
                {
                    const PopupMenuBody& b = widget().body;
                    const MenuStyle s = resolve(ctx, b.style);

                    // The route's animation, curved as Flutter's: linear in,
                    // Interval(0, 2/3) out.
                    double t = b.animation ? b.animation->value() : 1.0;
                    if (b.animation && b.animation->status() == AnimationStatus::reverse)
                        t = interval(0.0, kMenuCloseIntervalEnd, t);

                    // 1 for the width and 0.5 for the last item's fade.
                    const size_t n    = b.items.size();
                    const double unit = 1.0 / (static_cast<double>(n) + 1.5);

                    std::vector<WidgetRef> children;
                    children.reserve(n);
                    for (size_t i = 0; i < n; ++i)
                    {
                        const double start = (static_cast<double>(i) + 1.0) * unit;
                        const double end   = std::clamp(start + 1.5 * unit, 0.0, 1.0);
                        WidgetRef item = b.items[i];
                        if (i < b.highlighted.size() && b.highlighted[i])
                            item = std::make_shared<ColoredBox>(withAlpha(s.on_surface, 0.12f), item);
                        auto sized       = std::make_shared<MenuItemSize>();
                        auto sizes       = b.item_sizes;
                        sized->on_layout = [sizes, i](Size size) { if (sizes && i < sizes->size()) (*sizes)[i] = size; };
                        sized->child     = std::make_shared<Opacity>(static_cast<float>(interval(start, end, t)), item);
                        children.push_back(std::move(sized));
                    }

                    auto list = std::make_shared<Column>(std::move(children));
                    list->main_axis_size       = MainAxisSize::min;
                    list->cross_axis_alignment = CrossAxisAlignment::stretch;

                    const BoxConstraints limits = b.constraints.value_or(
                        BoxConstraints{kMenuMinWidth, kMenuMaxWidth, 0.0f, std::numeric_limits<float>::infinity()});
                    // Flutter's: the items scroll when the menu is taller
                    // than the space the route gives it (the window, less
                    // its padding), its padding scrolling with them.
                    auto scroll = std::make_shared<SingleChildScrollView>(
                        std::make_shared<Padding>(s.menu_padding, std::make_shared<DefaultTextStyle>(s.text_style, list)));
                    WidgetRef content = std::make_shared<ConstrainedBox>(
                        limits, std::make_shared<IntrinsicWidth>(kMenuWidthStep, scroll));

                    // The panel grows from its top end corner.
                    auto grow           = std::make_shared<Align>(Alignment::topEnd(), content);
                    grow->width_factor  = static_cast<float>(interval(0.0, unit, t));
                    grow->height_factor = static_cast<float>(interval(0.0, unit * static_cast<double>(n), t));

                    BoxDecoration deco;
                    deco.border_radius = s.border_radius;
                    if (!s.backdrop_filter) deco.color = s.color;
                    if (s.elevation > 0.0f)
                        deco.box_shadow = {BoxShadow{Color::fromRGBA(0.0f, 0.0f, 0.0f, 0.15f),
                                                     Offset{0.0f, s.elevation * 0.5f}, s.elevation * 2.0f}};
                    WidgetRef panel_child = grow;
                    if (s.backdrop_filter)
                    {
                        auto glass    = std::make_shared<BackdropFilter>();
                        glass->filter = *s.backdrop_filter;
                        glass->child  = grow;
                        panel_child   = glass;
                    }
                    auto panel        = std::make_shared<DecoratedBox>();
                    panel->decoration = deco;
                    panel->child      = panel_child;

                    return std::make_shared<Opacity>(static_cast<float>(interval(0.0, 1.0 / 3.0, t)), panel);
                }

            private:
                uint64_t listener_ = 0;
                std::shared_ptr<AnimationController> listening_;

                void listen()
                {
                    listening_ = widget().body.animation;
                    if (listening_) listener_ = listening_->addListener([this] { setState([] {}); });
                }
                void unlisten()
                {
                    if (listening_ && listener_) listening_->removeListener(listener_);
                    listening_.reset();
                    listener_ = 0;
                }
            };

            std::unique_ptr<StateBase> PopupMenuPanel::createState() const
            {
                return std::make_unique<PopupMenuPanelState>();
            }
        } // namespace

        // ------------------------------------------------------------------
        // Items
        // ------------------------------------------------------------------

        WidgetRef buildPopupMenuItem(BuildContext& ctx, const PopupMenuItemSpec& spec)
        {
            const MenuStyle s = resolve(ctx, {});
            TextStyle text = s.text_style;
            if (spec.text_style) text = text.merge(*spec.text_style);
            // Disabled: Material 3's 38% on-surface.
            if (!spec.enabled) text.color = withAlpha(text.color, 0.38f);

            // Shrink-wrapped both ways (the column offers the rest of its
            // height, where Flutter's offers none): at least `height` tall
            // by the ConstrainedBox, the label centred in it.
            auto align           = std::make_shared<Align>(Alignment::centerStart(), spec.child);
            align->width_factor  = 1.0f;
            align->height_factor = 1.0f;
            WidgetRef content = std::make_shared<ConstrainedBox>(
                BoxConstraints{0.0f, std::numeric_limits<float>::infinity(), spec.height, std::numeric_limits<float>::infinity()},
                std::make_shared<Padding>(spec.padding.value_or(EdgeInsets::symmetric(0.0f, kMenuItemPadding)),
                    std::make_shared<DefaultTextStyle>(text, align)));

            const DesignSystem* ds = Theme::of(ctx);
            auto ink         = std::make_shared<MenuItemInk>();
            ink->child       = std::move(content);
            ink->enabled     = spec.enabled;
            ink->cursor      = spec.mouse_cursor.value_or(
                (!ds || ds->prefersPointerCursorOnHover()) ? SystemMouseCursor::pointer : SystemMouseCursor::arrow);
            ink->hover_color = withAlpha(s.on_surface, 0.08f);   // Material 3's hover state layer
            ink->on_tap      = spec.on_tap;
            return ink;
        }

        WidgetRef buildCheckedPopupMenuItemChild(BuildContext& ctx, std::shared_ptr<AnimationController> check,
                                                 WidgetRef child, bool enabled)
        {
            const MenuStyle s = resolve(ctx, {});
            TextStyle mark;
            mark.font_size = 18.0f;
            mark.color     = enabled ? s.on_surface : withAlpha(s.on_surface, 0.38f);
            // The leading 24 px check (Flutter's Icons.done), then 16 px, then the label.
            auto icon = std::make_shared<SizedBox>(24.0f, 24.0f,
                std::make_shared<Center>(std::make_shared<Text>("\u2713", mark)));
            auto fade = std::make_shared<FadeTransition>(std::move(check), icon);
            auto row  = std::make_shared<Row>(std::vector<WidgetRef>{fade, SizedBox::from_width(16.0f), child});
            row->main_axis_size = MainAxisSize::min;
            return row;
        }

        WidgetRef buildPopupMenuDivider(float height)
        {
            // Flutter's Divider(height: height): the design system's line, `height` tall.
            return SizedBox::from_height(height, std::make_shared<Divider>());
        }

        // ------------------------------------------------------------------
        // The menu and its layout
        // ------------------------------------------------------------------

        WidgetRef buildPopupMenu(const PopupMenuBody& body)
        {
            auto panel  = std::make_shared<PopupMenuPanel>();
            panel->body = body;
            return panel;
        }

        WidgetRef buildPopupMenuRouteLayout(BuildContext& ctx, const RelativeRect& position,
                                            std::shared_ptr<std::vector<std::optional<Size>>> item_sizes,
                                            std::optional<int> selected_item_index, WidgetRef menu)
        {
            MediaQueryData media;
            if (const MediaQueryData* m = MediaQuery::of(ctx)) media = *m;

            auto layout                 = std::make_shared<PopupMenuRouteLayout>();
            layout->position            = position;
            layout->item_sizes          = std::move(item_sizes);
            layout->selected_item_index = selected_item_index;
            layout->text_direction      = Directionality::of(ctx);
            layout->padding             = media.padding;

            // The menu keeps clear of the media padding itself: none below.
            MediaQueryData inner = media;
            inner.padding        = EdgeInsets::zero();
            return std::make_shared<MediaQuery>(inner,
                std::make_shared<CustomSingleChildLayout>(std::move(layout), std::move(menu)));
        }

        // ------------------------------------------------------------------
        // Themes
        // ------------------------------------------------------------------

        CapturedThemes CapturedThemes::capture(BuildContext& ctx)
        {
            CapturedThemes c;
            if (const auto* theme = ctx.dependOnInheritedWidgetOfExactType<Theme>())
            {
                c.design_system     = theme->design_system;
                c.has_design_system = true;
            }
            if (const auto* menu = ctx.dependOnInheritedWidgetOfExactType<PopupMenuTheme>())
                c.popup_menu_theme = menu->data;
            return c;
        }

        WidgetRef CapturedThemes::wrap(WidgetRef child) const
        {
            if (popup_menu_theme) child = std::make_shared<PopupMenuTheme>(*popup_menu_theme, std::move(child));
            if (has_design_system) child = std::make_shared<Theme>(design_system, std::move(child));
            return child;
        }

        // ------------------------------------------------------------------
        // PopupMenuButton
        // ------------------------------------------------------------------

        PopupMenuButtonGeometry popupMenuButtonGeometry(const GlobalKey& button, NavigatorState& navigator,
                                                        BuildContext& ctx)
        {
            PopupMenuButtonGeometry g;
            auto* elem = button.currentElement();
            if (!elem) return g;
            auto* roe = elem->findDescendantRenderObjectElement();
            if (!roe) return g;
            auto box = std::dynamic_pointer_cast<RenderGestureDetector>(roe->sharedRenderObject());
            if (!box) return g;
            g.button = Rect::fromOffsetAndSize(box->globalOffset(), box->size());
            if (auto rect = navigator.paintedRect())
                g.navigator = *rect;
            else
            {
                // Not painted yet: the window.
                const MediaQueryData* m = MediaQuery::of(ctx);
                g.navigator = Rect::fromLTWH(0.0f, 0.0f, m ? m->logical_size.width : 0.0f,
                                             m ? m->logical_size.height : 0.0f);
            }
            g.found = true;
            return g;
        }

        WidgetRef buildPopupMenuButton(BuildContext& ctx, const PopupMenuButtonSpec& spec)
        {
            const PopupMenuThemeData theme  = PopupMenuTheme::of(ctx);
            const DesignTokens*      tokens = Theme::tokensOf(ctx);
            const DesignSystem*      ds     = Theme::of(ctx);

            WidgetRef trigger = spec.child;
            if (!trigger)
            {
                // An icon button with Flutter's adaptive "more" icon.
                WidgetRef icon = spec.icon;
                if (!icon)
                {
                    TextStyle glyph;
                    glyph.font_size = spec.icon_size.value_or(theme.icon_size.value_or(20.0f));
                    glyph.color     = spec.icon_color.value_or(theme.icon_color.value_or(
                        tokens ? tokens->colors.on_surface_variant : Color::fromRGBA(0.0f, 0.0f, 0.0f, 0.54f)));
#if defined(__APPLE__)
                    icon = std::make_shared<Text>("\u22EF", glyph);   // Icons.more_horiz
#else
                    icon = std::make_shared<Text>("\u22EE", glyph);   // Icons.more_vert
#endif
                }
                trigger = std::make_shared<Padding>(spec.padding, icon);
            }

            auto gesture      = std::make_shared<GestureDetector>();
            gesture->key      = spec.key;
            gesture->behavior = HitTestBehavior::opaque;
            if (spec.enabled) gesture->on_tap = spec.on_pressed;
            gesture->child    = trigger;

            auto region    = std::make_shared<MouseRegion>();
            region->cursor = spec.enabled && (!ds || ds->prefersPointerCursorOnHover())
                                 ? SystemMouseCursor::pointer : SystemMouseCursor::arrow;
            region->child  = gesture;

            const std::string tip = spec.tooltip.value_or("Show menu");
            if (tip.empty()) return region;
            return std::make_shared<Tooltip>(tip, region);
        }

    } // namespace detail

} // namespace systems::leal::campello_widgets
