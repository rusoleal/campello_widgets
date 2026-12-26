#pragma once

#include <campello_widgets/widgets/single_child_render_object_widget.hpp>
#include <campello_widgets/ui/render_custom_single_child_layout_box.hpp>
#include <campello_widgets/ui/single_child_layout_delegate.hpp>

#include <memory>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Flutter's `CustomSingleChildLayout`: sizes and places its child
     * by a SingleChildLayoutDelegate.
     *
     * @code
     * struct BottomRight : SingleChildLayoutDelegate {
     *     Offset getPositionForChild(const Size& s, const Size& c) const override
     *     { return {s.width - c.width, s.height - c.height}; }
     *     bool shouldRelayout(const SingleChildLayoutDelegate&) const override { return false; }
     * };
     * auto w = std::make_shared<CustomSingleChildLayout>(std::make_shared<BottomRight>(), child);
     * @endcode
     */
    class CustomSingleChildLayout : public SingleChildRenderObjectWidget
    {
    public:
        std::shared_ptr<const SingleChildLayoutDelegate> delegate;

        CustomSingleChildLayout() = default;
        explicit CustomSingleChildLayout(std::shared_ptr<const SingleChildLayoutDelegate> d, WidgetRef c = nullptr)
            : delegate(std::move(d))
        {
            child = std::move(c);
        }

        std::shared_ptr<RenderObject> createRenderObject() const override
        {
            return std::make_shared<RenderCustomSingleChildLayoutBox>(delegate);
        }

        void updateRenderObject(RenderObject& ro) const override
        {
            static_cast<RenderCustomSingleChildLayoutBox&>(ro).setDelegate(delegate);
        }
    };

} // namespace systems::leal::campello_widgets
