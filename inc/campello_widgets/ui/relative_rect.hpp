#pragma once

#include <campello_widgets/ui/rect.hpp>
#include <campello_widgets/ui/size.hpp>
#include <campello_widgets/ui/offset.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Flutter's `RelativeRect`: a rectangle given by its distances
     * from the edges of a container: `left` from the container's left edge,
     * `top` from its top, `right` from its right edge and `bottom` from its
     * bottom. showMenu() places a menu by one.
     *
     * @code
     * // A 10x10 point at (100, 50) of an 800x600 window:
     * auto r = RelativeRect::fromRect(Rect::fromLTWH(100, 50, 10, 10),
     *                                 Rect::fromLTWH(0, 0, 800, 600));
     * // r.left == 100, r.top == 50, r.right == 690, r.bottom == 540
     * @endcode
     */
    struct RelativeRect
    {
        float left   = 0.0f;
        float top    = 0.0f;
        float right  = 0.0f;
        float bottom = 0.0f;

        static constexpr RelativeRect fromLTRB(float l, float t, float r, float b) noexcept
        {
            return {l, t, r, b};
        }

        /** @brief `rect`'s distances from the edges of `container`. */
        static RelativeRect fromRect(const Rect& rect, const Rect& container) noexcept
        {
            return {rect.left() - container.left(), rect.top() - container.top(),
                    container.right() - rect.right(), container.bottom() - rect.bottom()};
        }

        /** @brief `rect`'s distances from the edges of a `container` sized box at the origin. */
        static RelativeRect fromSize(const Rect& rect, const Size& container) noexcept
        {
            return {rect.left(), rect.top(),
                    container.width - rect.right(), container.height - rect.bottom()};
        }

        /** @brief The rectangle these distances give inside `container`. */
        Rect toRect(const Rect& container) const noexcept
        {
            return Rect::fromLTRB(container.left() + left, container.top() + top,
                                  container.right() - right, container.bottom() - bottom);
        }

        /** @brief The size of the rectangle inside a `container` sized box. */
        Size toSize(const Size& container) const noexcept
        {
            return {container.width - left - right, container.height - top - bottom};
        }

        /** @brief Moved by `offset`. */
        RelativeRect shift(const Offset& offset) const noexcept
        {
            return {left + offset.x, top + offset.y, right - offset.x, bottom - offset.y};
        }

        /** @brief Grown by `delta` on every side. */
        RelativeRect inflate(float delta) const noexcept
        {
            return {left - delta, top - delta, right - delta, bottom - delta};
        }

        /** @brief Shrunk by `delta` on every side. */
        RelativeRect deflate(float delta) const noexcept { return inflate(-delta); }

        bool hasInsets() const noexcept { return left > 0.0f || top > 0.0f || right > 0.0f || bottom > 0.0f; }

        bool operator==(const RelativeRect&) const noexcept = default;
    };

} // namespace systems::leal::campello_widgets
