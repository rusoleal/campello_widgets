#pragma once

// Registered fonts on Windows through DirectWrite: the font's own glyphs at
// exact, unhinted, sub-pixel positions, as CoreText, Android (sub-pixel
// text), FreeType and the browser draw them. GDI, which draws every other
// font here, puts each glyph on a whole pixel, so a line of registered text
// drifted from the other platforms by up to a pixel a glyph.

#include "ui/font_registry_internal.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace systems::leal::campello_widgets::detail
{
    /// The advance width of `text` (UTF-16) in `face` at `size` pixels, with
    /// `letter_spacing` after every character (0 for layout's own width).
    /// Negative if DirectWrite can't use the face.
    float dwriteTextWidth(const FontFace& face, const std::wstring& text, float size, float letter_spacing);

    /// Draws `text`'s coverage into `mask` (one byte a pixel, `width` x
    /// `height`, top-down), the pen at `x` and the baseline at `baseline`
    /// (pixels from the top; both may be fractional), compositing glyphs
    /// "over" what is there. False if DirectWrite can't use the face.
    bool dwriteDrawText(const FontFace& face, const std::wstring& text, float size, float letter_spacing,
                        float x, float baseline, std::vector<std::uint8_t>& mask, std::uint32_t width,
                        std::uint32_t height);
}
