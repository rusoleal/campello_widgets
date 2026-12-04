#pragma once

#include <campello_widgets/ui/image_filter.hpp>
#include <campello_widgets/ui/render_box.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief RenderObject that paints its child into a layer and filters it
     * (`Canvas::saveLayer()` with `Paint::image_filter`).
     *
     * @ref ImageFiltered is the Widget counterpart.
     */
    class RenderImageFiltered final : public RenderBox
    {
    public:
        explicit RenderImageFiltered(ImageFilter filter, bool enabled = true)
            : filter_(std::move(filter)), enabled_(enabled) {}

        /**
         * @brief Repaints when the filter changes, and always for a shader
         * filter: its uniforms may have changed in the same instance.
         */
        void setFilter(const ImageFilter& filter) noexcept
        {
            const bool live = filter.kind == ImageFilterKind::shader ||
                              filter.kind == ImageFilterKind::compose;
            if (live || filter_ != filter)
            {
                filter_ = filter;
                markNeedsPaint();
            }
        }

        void setEnabled(bool enabled) noexcept
        {
            if (enabled_ != enabled)
            {
                enabled_ = enabled;
                markNeedsPaint();
            }
        }

        const ImageFilter& filter() const noexcept { return filter_; }
        bool enabled() const noexcept { return enabled_; }

        void performLayout() override;
        void performPaint(PaintContext& ctx, const Offset& offset) override;

    private:
        ImageFilter filter_;
        bool        enabled_;
    };

} // namespace systems::leal::campello_widgets
