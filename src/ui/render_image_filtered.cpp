#include <campello_widgets/ui/render_image_filtered.hpp>
#include <campello_widgets/ui/paint_context.hpp>

namespace systems::leal::campello_widgets
{

    void RenderImageFiltered::performLayout()
    {
        if (child_)
        {
            child_->layout(constraints());
            size_ = child_->size();
        }
        else
        {
            size_ = constraints().constrain(Size{0.0f, 0.0f});
        }
    }

    void RenderImageFiltered::performPaint(PaintContext& ctx, const Offset& offset)
    {
        if (!child_)
            return;
        if (!enabled_)
        {
            paintChild(ctx, offset);
            return;
        }
        Paint layer;
        layer.image_filter = filter_;
        ctx.canvas().saveLayer(Rect::fromLTWH(offset.x, offset.y, size_.width, size_.height), layer);
        paintChild(ctx, offset);
        ctx.canvas().restore();
    }

} // namespace systems::leal::campello_widgets
