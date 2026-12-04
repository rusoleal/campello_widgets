#pragma once

#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/ui/offset.hpp>

namespace systems::leal::campello_widgets
{
    /**
     * @brief A blurred copy drawn under something, as Flutter's `Shadow`
     * (used by `TextStyle::shadows`).
     *
     * A glow is a shadow with no offset in the colour of the text; several
     * shadows stack (Flutter draws them in order, all under the text).
     */
    struct Shadow
    {
        Color  color       = Color{0.0f, 0.0f, 0.0f, 1.0f};
        Offset offset      = {0.0f, 0.0f};
        /** @brief Blur radius in logical pixels; 0 is a sharp copy. */
        float  blur_radius = 0.0f;

        /** @brief The Gaussian sigma for `blur_radius` (Flutter's `Shadow.convertRadiusToSigma`). */
        float blurSigma() const noexcept { return blur_radius > 0.0f ? blur_radius * 0.57735f + 0.5f : 0.0f; }

        bool operator==(const Shadow&) const noexcept = default;
    };
}
