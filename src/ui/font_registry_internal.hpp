// Private: the registered fonts (font_registry.cpp), for each platform's text
// code. Faces are kept for the life of the process; each platform makes its
// native font object from `data` the first time a face is used, and keys its
// caches by `id`.
#pragma once

#include <campello_widgets/ui/font_registry.hpp>
#include <campello_widgets/ui/text_style.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace systems::leal::campello_widgets::detail
{
    struct FontFace
    {
        std::uint64_t                                  id = 0;      ///< unique, from 1
        std::shared_ptr<const std::vector<std::uint8_t>> data;      ///< the whole file
        std::uint32_t                                  index = 0;   ///< the face in a collection
        std::string                                    family;
        std::string native_family;  ///< the file's own family (name 1): GDI knows it by this
        int                                            weight = 400;
        bool                                           italic = false;
        // hhea, in font units.
        int units_per_em = 1000;
        int ascender     = 800;
        int descender    = -200;  ///< negative: below the baseline
        int line_gap     = 0;

        float ascent(float size) const noexcept { return ascender * size / units_per_em; }
        float descent(float size) const noexcept { return -descender * size / units_per_em; }
        float leading(float size) const noexcept { return line_gap * size / units_per_em; }
    };

    /** @brief The registered face for a style, and what to synthesize. */
    struct FaceMatch
    {
        std::shared_ptr<const FontFace> face;
        bool synthetic_bold = false;  ///< bold asked, and the family has no bold face
    };

    /// The registered face that draws `style`, if its family is registered
    /// (names compare without case). Italic faces first when italic is asked,
    /// then the nearest weight.
    std::optional<FaceMatch> matchRegisteredFace(const TextStyle& style);

    /// How much wider a synthetic bold's outline is, in total (font_size / 24):
    /// a stroke of this width around the fill, or each side grown by half.
    inline float syntheticBoldWidth(float font_size) noexcept { return font_size / 24.0f; }

    /// Parses a font file's faces (exposed for tests); empty and `error` set
    /// when it isn't a font.
    std::vector<FontFace> parseFontFaces(const std::vector<std::uint8_t>& data, std::string& error);
}
