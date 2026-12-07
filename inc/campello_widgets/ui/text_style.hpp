#pragma once

#include <optional>
#include <string>
#include <vector>
#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/ui/shadow.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Horizontal alignment for text.
     */
    enum class TextAlign
    {
        left,    /**< Align text to the left edge. */
        right,   /**< Align text to the right edge. */
        center,  /**< Center text horizontally. */
        start,   /**< Align to start (left for LTR, right for RTL). */
        end,     /**< Align to end (right for LTR, left for RTL). */
        justify, /**< Stretch spaces to fill width (not yet implemented). */
    };

    /**
     * @brief Font weight for text.
     */
    enum class FontWeight
    {
        normal = 400,
        bold   = 700,
    };

    /**
     * @brief An OpenType feature setting (Flutter's `FontFeature`): a
     * four-letter tag and a value, 1 to turn it on, 0 off.
     */
    struct FontFeature
    {
        std::string tag;
        int         value = 1;

        bool operator==(const FontFeature&) const noexcept = default;

        /** @brief "tnum": every digit the same width (counters, timecodes). */
        static FontFeature tabularFigures() { return {"tnum", 1}; }
        /** @brief "pnum": digits with their own widths. */
        static FontFeature proportionalFigures() { return {"pnum", 1}; }
        /** @brief "zero": zero with a slash or dot. */
        static FontFeature slashedZero() { return {"zero", 1}; }
        static FontFeature enable(std::string tag) { return {std::move(tag), 1}; }
        static FontFeature disable(std::string tag) { return {std::move(tag), 0}; }
    };

    /** @brief Lines drawn with text (Flutter's `TextDecoration`); combine with `|`. */
    enum class TextDecoration : unsigned
    {
        none        = 0,
        underline   = 1,
        overline    = 2,
        lineThrough = 4,
    };

    constexpr TextDecoration operator|(TextDecoration a, TextDecoration b) noexcept
    {
        return static_cast<TextDecoration>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
    }

    constexpr bool hasDecoration(TextDecoration set, TextDecoration d) noexcept
    {
        return (static_cast<unsigned>(set) & static_cast<unsigned>(d)) != 0;
    }

    /** @brief Text direction; for now it only decides what `TextAlign::start`/`end` mean. */
    enum class TextDirection
    {
        ltr,
        rtl,
    };

    /**
     * @brief Visual styling properties for a run of text.
     */
    struct TextStyle
    {
        /** @brief Text fill color. */
        Color color = Color::black();

        /** @brief Font size in logical pixels. */
        float font_size = 14.0f;

        /**
         * @brief Font family name (empty = platform default).
         *
         * Font loading and fallback resolution will be implemented in
         * the text rendering phase.
         */
        std::string font_family;

        /** @brief Font weight. */
        FontWeight font_weight = FontWeight::normal;

        /** @brief Whether text is italic. */
        bool italic = false;

        /**
         * @brief Size/position a single-line span by its tight glyph-ink
         * bounds instead of the full typographic ascent+descent+leading
         * box.
         *
         * The typographic box is correct for continuous/multi-line text,
         * where consistent baseline-to-baseline spacing matters — but for
         * a short single-line UI label (button text, chip text, ...), the
         * extra ascent/leading space reserved for glyphs the label doesn't
         * actually contain (accented capitals, descenders) makes the box's
         * geometric center sit visibly below the glyph ink's true visual
         * center, so vertically centering the box (e.g. a button's
         * Padding/Center) leaves the text looking low. See
         * RenderText::performLayout()'s doc for the mechanism. No effect
         * on multi-line text (RenderText only applies this for a single
         * computed line).
         */
        bool tight_vertical_bounds = false;

        /** @brief Extra space after every glyph, in logical pixels (may be negative). */
        float letter_spacing = 0.0f;
        /** @brief Extra space after every space character, in logical pixels. */
        float word_spacing = 0.0f;
        /**
         * @brief Line height as a multiple of `font_size` (Flutter's
         * `TextStyle.height`). Unset: the font's own ascent + descent +
         * leading. Used by Paragraph; RenderText ignores it.
         */
        std::optional<float> height;
        /** @brief OpenType features, e.g. `FontFeature::tabularFigures()`. */
        std::vector<FontFeature> font_features;
        /** @brief Lines drawn with the text (Paragraph only). */
        TextDecoration decoration = TextDecoration::none;
        /** @brief Decoration colour; unset: the text's colour. */
        std::optional<Color> decoration_color;
        /** @brief Decoration thickness as a multiple of the font's default (font_size / 14). */
        float decoration_thickness = 1.0f;
        /**
         * @brief Blurred copies drawn under the text (Flutter's
         * `TextStyle.shadows`), in order. A glow: `{color, {0, 0}, radius}`.
         * Drawn by `Canvas::drawText()`, so by Paragraph, RichText and Text;
         * not under decorations yet.
         */
        std::vector<Shadow> shadows;
        /**
         * @brief macOS: draw with the system's font smoothing, which
         * thickens stems, and glyphs snapped to the pixel grid, as native
         * Mac text. false: plain antialiased coverage at exact sub-pixel
         * positions, as text draws on every other platform (iOS, Android,
         * the web), for text that must look the same everywhere. Fonts
         * registered with registerFont() always draw plain. No effect off
         * macOS.
         */
        bool platform_smoothing = true;

        bool operator==(const TextStyle&) const noexcept = default;

        // Builder-style methods for fluent API
        TextStyle& withColor(Color c) { color = c; return *this; }
        TextStyle& withFontSize(float size) { font_size = size; return *this; }
        TextStyle& withFontFamily(std::string family) { font_family = std::move(family); return *this; }
        TextStyle& bold() { font_weight = FontWeight::bold; return *this; }
        TextStyle& withItalic(bool i = true) { italic = i; return *this; }
        TextStyle& withTightVerticalBounds(bool t = true) { tight_vertical_bounds = t; return *this; }
        TextStyle& withLetterSpacing(float s) { letter_spacing = s; return *this; }
        TextStyle& withWordSpacing(float s) { word_spacing = s; return *this; }
        TextStyle& withHeight(float h) { height = h; return *this; }
        TextStyle& withFontFeature(FontFeature f) { font_features.push_back(std::move(f)); return *this; }
        TextStyle& withDecoration(TextDecoration d) { decoration = d; return *this; }
        TextStyle& withShadow(Shadow s) { shadows.push_back(s); return *this; }
        TextStyle& withPlatformSmoothing(bool s) { platform_smoothing = s; return *this; }

        /**
         * @brief Merges another style into this one, keeping non-default values.
         *
         * The child's non-default values override parent values.
         */
        TextStyle merge(const TextStyle& child) const
        {
            TextStyle result = *this;
            if (child.color != Color::black()) result.color = child.color;
            if (child.font_size != 14.0f) result.font_size = child.font_size;
            if (!child.font_family.empty()) result.font_family = child.font_family;
            if (child.font_weight != FontWeight::normal) result.font_weight = child.font_weight;
            if (child.italic) result.italic = child.italic;
            if (child.tight_vertical_bounds) result.tight_vertical_bounds = child.tight_vertical_bounds;
            if (child.letter_spacing != 0.0f) result.letter_spacing = child.letter_spacing;
            if (child.word_spacing != 0.0f) result.word_spacing = child.word_spacing;
            if (child.height) result.height = child.height;
            if (!child.font_features.empty()) result.font_features = child.font_features;
            if (child.decoration != TextDecoration::none) result.decoration = child.decoration;
            if (child.decoration_color) result.decoration_color = child.decoration_color;
            if (child.decoration_thickness != 1.0f) result.decoration_thickness = child.decoration_thickness;
            if (!child.shadows.empty()) result.shadows = child.shadows;
            if (!child.platform_smoothing) result.platform_smoothing = false;
            return result;
        }
    };

} // namespace systems::leal::campello_widgets
