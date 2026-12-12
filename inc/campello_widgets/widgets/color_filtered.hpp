#pragma once

#include <campello_widgets/ui/paint.hpp>
#include <campello_widgets/ui/paint_context.hpp>
#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/widgets/single_child_render_object_widget.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief RenderObject that paints its child into a layer with a colour
     * filter (`Canvas::saveLayer()` with `Paint::color_filter`).
     */
    class RenderColorFiltered final : public RenderBox
    {
    public:
        explicit RenderColorFiltered(ColorFilter filter) : filter_(filter) {}

        void setFilter(const ColorFilter& filter) noexcept
        {
            if (filter_ != filter)
            {
                filter_ = filter;
                markNeedsPaint();
            }
        }
        const ColorFilter& filter() const noexcept { return filter_; }

        void performLayout() override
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

        void performPaint(PaintContext& ctx, const Offset& offset) override
        {
            if (!child_)
                return;
            Paint layer;
            layer.color_filter = filter_;
            ctx.canvas().saveLayer(Rect::fromLTWH(offset.x, offset.y, size_.width, size_.height), layer);
            paintChild(ctx, offset);
            ctx.canvas().restore();
        }

    private:
        ColorFilter filter_;
    };

    /**
     * @brief Changes the colours of its child (Flutter's `ColorFiltered`):
     * a matrix (`ColorFilter::matrix()`, `greyscale()`,
     * `luminanceToAlpha()`) over every pixel of it, on the GPU.
     *
     * @code
     * ColorFiltered{.filter = ColorFilter::greyscale(), .child = photo}
     * @endcode
     */
    struct ColorFiltered : SingleChildRenderObjectWidget
    {
        ColorFilter filter = ColorFilter::greyscale();

        std::shared_ptr<RenderObject> createRenderObject() const override
        {
            return std::make_shared<RenderColorFiltered>(filter);
        }

        void updateRenderObject(RenderObject& ro) const override
        {
            static_cast<RenderColorFiltered&>(ro).setFilter(filter);
        }
    };

} // namespace systems::leal::campello_widgets
