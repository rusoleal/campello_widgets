#pragma once

namespace systems::leal::campello_widgets
{
    /**
     * @brief Whether the main screen shows Display P3's range (a wide-colour
     * screen: most iPads, iPhones and Macs since about 2016-2017).
     *
     * iOS: the screen's display gamut trait; macOS: the main screen can
     * represent the P3 gamut. Other platforms: false (their windows are
     * sRGB). Ask on the UI thread.
     *
     * With `DisplayOptions::wide_color` on, windows made on such a screen
     * draw into a 16-bit float, extended-range sRGB surface, so colours
     * outside sRGB (below 0, above 1) reach the screen. See DisplayOptions.
     */
    bool screenShowsDisplayP3() noexcept;
} // namespace systems::leal::campello_widgets
