#pragma once

#include <optional>
#include <campello_widgets/diagnostics/debug_assert.hpp>
#include <campello_widgets/widgets/stateless_widget.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief A widget that controls where a child of a Stack is positioned.
     *
     * Supply any combination of `left`, `top`, `right`, `bottom`, `width`,
     * and `height`. Unset edges/dimensions are unconstrained. At least one
     * horizontal and one vertical constraint must be provided for the child
     * to be positioned meaningfully.
     *
     * `Positioned::build()` is transparent — it returns its child unchanged.
     */
    class Positioned : public StatelessWidget
    {
    public:
        std::optional<float> left;
        std::optional<float> top;
        std::optional<float> right;
        std::optional<float> bottom;
        std::optional<float> width;
        std::optional<float> height;
        /// Directional edges (Flutter's `PositionedDirectional`): `start` is
        /// `left` under left-to-right and `right` under right-to-left, `end`
        /// the other side. Don't mix them with `left`/`right`.
        std::optional<float> start;
        std::optional<float> end;
        WidgetRef             child;

        Positioned() = default;

        /** @brief Full constructor for mw<>() convenience. */
        explicit Positioned(std::optional<float> l,
                            std::optional<float> t,
                            std::optional<float> r,
                            std::optional<float> b,
                            std::optional<float> w,
                            std::optional<float> h,
                            WidgetRef            c)
            : left(l)
            , top(t)
            , right(r)
            , bottom(b)
            , width(w)
            , height(h)
            , child(std::move(c))
        {}

        WidgetRef build(BuildContext&) const override { return child; }

        std::shared_ptr<Element> createElement() const override;

        void debugValidate() const override
        {
            const bool has_horizontal = left.has_value() || right.has_value() || width.has_value() ||
                                        start.has_value() || end.has_value();
            const bool has_vertical   = top.has_value() || bottom.has_value() || height.has_value();
            CW_ASSERT_MSG(has_horizontal, "Positioned requires at least one horizontal constraint (left, right, start, end, or width)");
            CW_ASSERT_MSG(!(left.has_value() || right.has_value()) || !(start.has_value() || end.has_value()),
                "Positioned mixes physical (left/right) and directional (start/end) edges");
            CW_ASSERT_MSG(!start.has_value() || !end.has_value() || !width.has_value(),
                "Positioned over-constrained horizontally: cannot specify start, end, and width simultaneously");
            CW_ASSERT_MSG(has_vertical, "Positioned requires at least one vertical constraint (top, bottom, or height)");
            (void)has_horizontal;
            (void)has_vertical;
            CW_ASSERT_MSG(!left.has_value() || !right.has_value() || !width.has_value(),
                "Positioned over-constrained horizontally: cannot specify left, right, and width simultaneously");
            CW_ASSERT_MSG(!top.has_value() || !bottom.has_value() || !height.has_value(),
                "Positioned over-constrained vertically: cannot specify top, bottom, and height simultaneously");
        }

        /**
         * @brief A Positioned by start and end instead of left and right
         *        (Flutter's `PositionedDirectional`).
         */
        static std::shared_ptr<Positioned> directional(std::optional<float> start,
                                                       std::optional<float> top,
                                                       std::optional<float> end,
                                                       std::optional<float> bottom,
                                                       std::optional<float> width,
                                                       std::optional<float> height,
                                                       WidgetRef            child)
        {
            auto p    = std::make_shared<Positioned>();
            p->start  = start;
            p->top    = top;
            p->end    = end;
            p->bottom = bottom;
            p->width  = width;
            p->height = height;
            p->child  = std::move(child);
            return p;
        }

        /**
         * @brief Creates a Positioned that fills the Stack (all edges = 0).
         */
        static std::shared_ptr<Positioned> fill(const WidgetRef& child) {
            auto p = std::make_shared<Positioned>();
            p->left = 0.0f;
            p->top = 0.0f;
            p->right = 0.0f;
            p->bottom = 0.0f;
            p->child = child;
            return p;
        }
    };

} // namespace systems::leal::campello_widgets
