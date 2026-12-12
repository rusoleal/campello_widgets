#pragma once

#include <campello_widgets/ui/render_stack.hpp>

namespace systems::leal::campello_widgets
{

    /** @brief What a Mask's mask lets through. */
    enum class MaskMode
    {
        alpha,  ///< As much as the mask is opaque (a shape, text, a stroke).
        luma,   ///< As much as the mask is bright (an image or a gradient as a soft matte).
    };

    /**
     * @brief RenderObject that paints child 0 only where child 1 (the mask)
     * is (`MaskMode`), or only where it isn't (`inverted`): child 0 in a
     * layer, the mask in a layer inside it composited with `dstIn` /
     * `dstOut` (and `ColorFilter::luminanceToAlpha()` for luma). Sized by
     * child 0; the mask is laid out to the same size. Only child 0 is hit.
     *
     * @ref Mask is the Widget counterpart (LAYER_BLENDING_PROPOSAL.md).
     */
    class RenderMask final : public RenderStack
    {
    public:
        MaskMode mode     = MaskMode::alpha;
        bool     inverted = false;

        void performLayout() override;
        void performPaint(PaintContext& context, const Offset& offset) override;
        bool hitTestChildren(HitTestResult& result, const Offset& position) override;
    };

} // namespace systems::leal::campello_widgets
