#pragma once

#include <campello_widgets/ui/render_mask.hpp>
#include <campello_widgets/widgets/stack.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Shows `child` only through `mask` (LAYER_BLENDING_PROPOSAL.md):
     * where the mask is opaque (`MaskMode::alpha`) or bright
     * (`MaskMode::luma`), or with `inverted`, only where it isn't.
     *
     * @code
     * // Text that shows only inside a bar that slides across.
     * Mask(bar, label)
     * // A picture with a round hole.
     * Mask(circle, picture, MaskMode::alpha, true)
     * @endcode
     *
     * Sized by `child`; `mask` is laid out to the same size (place shapes in
     * it with a Stack and Positioned, or a CustomPaint). Animate the mask to
     * animate the reveal. Two layers, made before the frame's pass.
     */
    class Mask : public Stack
    {
    public:
        MaskMode mode     = MaskMode::alpha;
        bool     inverted = false;

        Mask() = default;
        Mask(WidgetRef mask, WidgetRef child, MaskMode m = MaskMode::alpha, bool invert = false)
            : Stack(std::vector<WidgetRef>{std::move(child), std::move(mask)}), mode(m), inverted(invert)
        {
        }

        std::shared_ptr<RenderObject> createRenderObject() const override;
        void updateRenderObject(RenderObject& ro) const override;
    };

} // namespace systems::leal::campello_widgets
