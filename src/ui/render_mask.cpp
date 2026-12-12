#include <campello_widgets/ui/render_mask.hpp>
#include <campello_widgets/ui/paint_context.hpp>

namespace systems::leal::campello_widgets
{

    void RenderMask::performLayout()
    {
        RenderBox* child = boxAt(0);
        if (child)
        {
            child->layout(constraints());
            size_ = child->size();
        }
        else
        {
            size_ = constraints().constrain(Size{0.0f, 0.0f});
        }
        if (RenderBox* mask = boxAt(1))
            mask->layout(BoxConstraints::tight(size_));
        for (auto& sc : stack_children_)
            sc.offset = Offset{};
    }

    void RenderMask::performPaint(PaintContext& ctx, const Offset& offset)
    {
        RenderBox* child = boxAt(0);
        if (!child)
            return;
        RenderBox* mask = boxAt(1);
        Canvas& canvas = ctx.canvas();
        const Rect bounds = Rect::fromLTWH(offset.x, offset.y, size_.width, size_.height);

        canvas.saveLayer(bounds, Paint{});
        child->paint(ctx, offset);
        // Both layers cover the whole box, so where the mask draws nothing
        // it still masks (dstIn keeps nothing there, dstOut everything).
        Paint through;
        through.blend_mode = inverted ? BlendMode::dstOut : BlendMode::dstIn;
        if (mode == MaskMode::luma)
            through.color_filter = ColorFilter::luminanceToAlpha();
        canvas.saveLayer(bounds, through);
        if (mask)
            mask->paint(ctx, offset);
        canvas.restore();
        canvas.restore();
    }

    bool RenderMask::hitTestChildren(HitTestResult& result, const Offset& position)
    {
        RenderBox* child = boxAt(0);
        return child && child->hitTest(result, position);
    }

} // namespace systems::leal::campello_widgets
