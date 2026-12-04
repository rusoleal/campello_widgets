#pragma once

#include <campello_widgets/ui/image_filter.hpp>
#include <campello_widgets/ui/render_image_filtered.hpp>
#include <campello_widgets/widgets/single_child_render_object_widget.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Filters its child (Flutter's `ImageFiltered`): the child is
     * painted into a layer the size of this widget, and the filter runs
     * over it.
     *
     * @code
     * auto scanlines = program->fragmentShader();
     * scanlines->setFloat("intensity", 0.5f);
     * ImageFiltered{
     *     .filter = ImageFilter::shader(scanlines),
     *     .child  = screen,
     * }
     * @endcode
     *
     * The child is drawn unfiltered where the backend has no fragment
     * programs yet (logged once). Unlike BackdropFilter, it filters the
     * child, not what is behind it.
     */
    struct ImageFiltered : SingleChildRenderObjectWidget
    {
        ImageFilter filter = ImageFilter::blur(4.0f);
        /// false: the child paints as if there were no filter.
        bool enabled = true;

        std::shared_ptr<RenderObject> createRenderObject() const override
        {
            return std::make_shared<RenderImageFiltered>(filter, enabled);
        }

        void updateRenderObject(RenderObject& ro) const override
        {
            auto& r = static_cast<RenderImageFiltered&>(ro);
            r.setFilter(filter);
            r.setEnabled(enabled);
        }
    };

} // namespace systems::leal::campello_widgets
