#pragma once

#include <campello_widgets/widgets/stateful_widget.hpp>
#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/ui/edge_insets.hpp>
#include <campello_widgets/ui/image_filter.hpp>

#include <string>
#include <campello_widgets/diagnostics/debug_assert.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Shows a text label when the user long-presses the child widget,
     * or rests a pointer on it.
     *
     * The tooltip appears as a floating dark rounded box above (or below) the
     * child and auto-dismisses after `display_duration_ms` milliseconds.
     *
     * @code
     * auto t = std::make_shared<Tooltip>();
     * t->message = "Save file";
     * t->child   = std::make_shared<Button>(...);
     * @endcode
     */
    class Tooltip : public StatefulWidget
    {
    public:
        WidgetRef   child;
        std::string message;

        /// How long to keep the tooltip visible after a long press shows it.
        double display_duration_ms = 2000.0;

        /// Desktop: also show it while the pointer rests on the child, after
        /// `wait_duration_ms`, under (or over) it and centred on it; it
        /// stays until the pointer leaves.
        bool   show_on_hover    = true;
        /// Show it on a long press too. Turn it off for a child that has a
        /// long press of its own (dragging, a menu): the tooltip's long
        /// press would compete with it.
        bool   show_on_long_press = true;
        double wait_duration_ms = 500.0;

        std::optional<Color> background_color;
        std::optional<Color> text_color;
        float      border_radius = 8.0f;
        EdgeInsets padding          = EdgeInsets::symmetric(8.0f, 4.0f);
        float      font_size        = 12.0f;

        /**
         * @brief When set, the tooltip bubble renders as a frosted/liquid-
         * glass panel — see `PopupMenuThemeData::backdrop_filter`'s doc for
         * the same mechanism.
         */
        std::optional<ImageFilter> backdrop_filter;

        Tooltip() = default;
        explicit Tooltip(std::string msg, WidgetRef c)
            : child(std::move(c)), message(std::move(msg))
        {}
        explicit Tooltip(
            std::string msg,
            WidgetRef c,
            double duration_ms)
            : child(std::move(c))
            , message(std::move(msg))
            , display_duration_ms(duration_ms)
        {
            CW_ASSERT_MSG(duration_ms >= 0.0, "Tooltip.display_duration_ms must be non-negative");
}

        std::unique_ptr<StateBase> createState() const override;
        void debugValidate() const override
        {
            CW_ASSERT_MSG(display_duration_ms >= 0.0, "Tooltip.display_duration_ms must be non-negative");
            CW_ASSERT_MSG(border_radius >= 0.0f, "Tooltip.border_radius must be non-negative");
            CW_ASSERT_MSG(font_size >= 0.0f, "Tooltip.font_size must be non-negative");

        }

    };

} // namespace systems::leal::campello_widgets
