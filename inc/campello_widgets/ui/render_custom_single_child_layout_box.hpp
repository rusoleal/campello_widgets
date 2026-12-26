#pragma once

#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/single_child_layout_delegate.hpp>

#include <memory>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Flutter's `RenderCustomSingleChildLayoutBox`: lays out its child
     * by a SingleChildLayoutDelegate.
     */
    class RenderCustomSingleChildLayoutBox : public RenderBox
    {
    public:
        explicit RenderCustomSingleChildLayoutBox(std::shared_ptr<const SingleChildLayoutDelegate> delegate);

        const std::shared_ptr<const SingleChildLayoutDelegate>& delegate() const noexcept { return delegate_; }

        /** @brief Lays out again unless `delegate` is of the same type and shouldRelayout() says no. */
        void setDelegate(std::shared_ptr<const SingleChildLayoutDelegate> delegate);

        void performLayout() override;

    private:
        std::shared_ptr<const SingleChildLayoutDelegate> delegate_;
    };

} // namespace systems::leal::campello_widgets
