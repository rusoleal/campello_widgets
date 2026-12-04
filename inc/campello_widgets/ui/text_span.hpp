#pragma once

#include <string>
#include <campello_widgets/ui/text_style.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief A run of text with a uniform style.
     *
     * TextSpan is the basic unit passed to RawText and to PaintContext draw
     * operations. Multi-styled text (inline spans) will be represented as
     * a tree of TextSpan objects in a later phase.
     */
    struct TextSpan
    {
        std::string text;
        TextStyle   style;
        /**
         * @brief Set by the renderer: the style's sizes (font, spacing) are
         * already `raster_scale` times the logical ones. Fonts with optical
         * sizes (San Francisco) then keep the cut of the logical size,
         * scaled, so the text draws as wide as it was measured.
         */
        float       raster_scale = 1.0f;

        bool operator==(const TextSpan&) const noexcept = default;
    };

    /**
     * @brief Hashes a TextSpan's full visual identity (text + every
     * TextStyle field), for use as an unordered_map key — see
     * Renderer::text_texture_cache_'s doc comment.
     */
    struct TextSpanHash
    {
        size_t operator()(const TextSpan& s) const noexcept;
    };

} // namespace systems::leal::campello_widgets
