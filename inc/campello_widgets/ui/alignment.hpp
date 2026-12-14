#pragma once

#include <campello_widgets/ui/text_direction.hpp>

#include <campello_widgets/ui/size.hpp>
#include <campello_widgets/ui/offset.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief A point within a rectangle, expressed as fractions of the
     * rectangle's width and height.
     *
     * x and y are in the range [-1, 1]:
     *   -1 = left / top edge
     *    0 = center
     *   +1 = right / bottom edge
     */
    struct Alignment
    {
        float x = 0.0f;
        float y = 0.0f;
        /**
         * @brief When true, x runs from the start (-1) to the end (+1)
         *        (Flutter's `AlignmentDirectional`): it flips under
         *        right-to-left. Made by `topStart()` and the other
         *        start/end constants; resolved by the render objects that
         *        align (`Align`, `Container`, `Stack`, ...). inscribe() reads
         *        it as left to right: resolve() it first.
         */
        bool  is_directional = false;

        /** @brief The physical alignment for `direction`. */
        constexpr Alignment resolve(TextDirection direction) const noexcept
        {
            if (!is_directional) return *this;
            return {direction == TextDirection::rtl ? -x : x, y};
        }

        /**
         * @brief Computes the top-left offset to place a child of `child_size`
         * inside a parent of `parent_size` at this alignment.
         */
        Offset inscribe(Size child_size, Size parent_size) const noexcept
        {
            return {
                (parent_size.width  - child_size.width)  * (1.0f + x) * 0.5f,
                (parent_size.height - child_size.height) * (1.0f + y) * 0.5f,
            };
        }

        bool operator==(const Alignment&) const noexcept = default;

        // ------------------------------------------------------------------
        // Named constants
        // ------------------------------------------------------------------

        static constexpr Alignment topLeft()      { return {-1.0f, -1.0f}; }
        static constexpr Alignment topCenter()    { return { 0.0f, -1.0f}; }
        static constexpr Alignment topRight()     { return { 1.0f, -1.0f}; }
        static constexpr Alignment centerLeft()   { return {-1.0f,  0.0f}; }
        static constexpr Alignment center()       { return { 0.0f,  0.0f}; }
        static constexpr Alignment centerRight()  { return { 1.0f,  0.0f}; }
        static constexpr Alignment bottomLeft()   { return {-1.0f,  1.0f}; }
        static constexpr Alignment bottomCenter() { return { 0.0f,  1.0f}; }
        static constexpr Alignment bottomRight()  { return { 1.0f,  1.0f}; }

        // Directional: start is the left under left-to-right, the right
        // under right-to-left.
        static constexpr Alignment topStart()     { return {-1.0f, -1.0f, true}; }
        static constexpr Alignment topEnd()       { return { 1.0f, -1.0f, true}; }
        static constexpr Alignment centerStart()  { return {-1.0f,  0.0f, true}; }
        static constexpr Alignment centerEnd()    { return { 1.0f,  0.0f, true}; }
        static constexpr Alignment bottomStart()  { return {-1.0f,  1.0f, true}; }
        static constexpr Alignment bottomEnd()    { return { 1.0f,  1.0f, true}; }
    };

} // namespace systems::leal::campello_widgets
