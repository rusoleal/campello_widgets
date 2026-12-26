#pragma once

#include <campello_widgets/ui/box_constraints.hpp>
#include <campello_widgets/ui/offset.hpp>
#include <campello_widgets/ui/size.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Flutter's `SingleChildLayoutDelegate`: sizes and places the one
     * child of a CustomSingleChildLayout.
     *
     * The layout takes getSize() (the biggest the constraints allow, by
     * default), lays the child out with getConstraintsForChild() and puts it
     * at getPositionForChild().
     */
    class SingleChildLayoutDelegate
    {
    public:
        virtual ~SingleChildLayoutDelegate() = default;

        /** @brief The layout's own size, within `constraints`. Default: the biggest. */
        virtual Size getSize(const BoxConstraints& constraints) const
        {
            return constraints.constrain({constraints.max_width, constraints.max_height});
        }

        /** @brief The constraints for the child. Default: the layout's own. */
        virtual BoxConstraints getConstraintsForChild(const BoxConstraints& constraints) const
        {
            return constraints;
        }

        /** @brief Where the child goes, given the layout's size and the child's. */
        virtual Offset getPositionForChild(const Size& /*size*/, const Size& /*child_size*/) const
        {
            return Offset{0.0f, 0.0f};
        }

        /**
         * @brief Whether a new delegate (this) lays out differently from
         * `old_delegate`, of the same type. A delegate of another type
         * always lays out again.
         */
        virtual bool shouldRelayout(const SingleChildLayoutDelegate& old_delegate) const = 0;
    };

} // namespace systems::leal::campello_widgets
