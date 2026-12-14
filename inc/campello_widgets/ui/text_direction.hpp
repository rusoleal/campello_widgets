#pragma once

namespace systems::leal::campello_widgets
{
    /**
     * @brief Which way text, and the layout around it, runs (Flutter's
     * `TextDirection`).
     *
     * Set for a subtree with `Directionality`. Under `rtl`, rows run from
     * the right, "start" means the right edge (`TextAlign::start`,
     * `EdgeInsets::directional`, `Alignment::topStart()`, `Positioned`'s
     * `start`), horizontal scrolling starts at the right and horizontal
     * sliders grow to the left. Physical values (`left`, `right`,
     * `Alignment::topLeft()`) never flip.
     */
    enum class TextDirection
    {
        ltr,
        rtl,
    };
} // namespace systems::leal::campello_widgets
