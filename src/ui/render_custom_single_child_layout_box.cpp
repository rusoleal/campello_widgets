#include <campello_widgets/ui/render_custom_single_child_layout_box.hpp>
#include <campello_widgets/diagnostics/debug_assert.hpp>

#include <typeinfo>

namespace systems::leal::campello_widgets
{

    RenderCustomSingleChildLayoutBox::RenderCustomSingleChildLayoutBox(
        std::shared_ptr<const SingleChildLayoutDelegate> delegate)
        : delegate_(std::move(delegate))
    {
        CW_ASSERT_MSG(delegate_, "RenderCustomSingleChildLayoutBox needs a delegate");
    }

    void RenderCustomSingleChildLayoutBox::setDelegate(std::shared_ptr<const SingleChildLayoutDelegate> delegate)
    {
        CW_ASSERT_MSG(delegate, "RenderCustomSingleChildLayoutBox needs a delegate");
        if (delegate == delegate_) return;
        const bool relayout = !delegate_ || typeid(*delegate) != typeid(*delegate_)
                              || delegate->shouldRelayout(*delegate_);
        delegate_ = std::move(delegate);
        if (relayout) markNeedsLayout();
    }

    void RenderCustomSingleChildLayoutBox::performLayout()
    {
        size_ = constraints_.constrain(delegate_->getSize(constraints_));
        if (!child_) return;
        const Size child_size = layoutChild(*child_, delegate_->getConstraintsForChild(BoxConstraints::tight(size_)));
        positionChild(*child_, delegate_->getPositionForChild(size_, child_size));
    }

} // namespace systems::leal::campello_widgets
