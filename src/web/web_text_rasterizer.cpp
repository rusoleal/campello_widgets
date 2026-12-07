// Text on the web: the browser's Canvas2D (measureText / fillText), through
// src/web/campello_widgets_web.js. Same contract as the Linux FreeType
// rasterizer: width is the advance, height ascent + descent, bitmap BGRA8
// premultiplied.

#include "gpu/vulkan/text_rasterizer.hpp"
#include "ui/font_registry_internal.hpp"

#include <campello_widgets/ui/text_style.hpp>

#include <algorithm>
#include <cmath>
#include <string>

extern "C" {
void cw_web_text_measure(const char* text, const char* font, float* out);
void cw_web_text_rasterize(const char* text, const char* font, float r, float g, float b, float a,
                           int w, int h, float baseline, float letter_spacing, float stroke_width, uint8_t* out);
}

namespace systems::leal::campello_widgets
{

namespace {

// CSS font shorthand for a style: "[italic] <weight> <size>px <family>".
std::string cssFont(const TextStyle& style)
{
    // A registered face is its own FontFace ("cw-face-<id>", weight and style
    // normal): never ask the browser to embolden or slant it.
    if (const auto registered = detail::matchRegisteredFace(style))
        return "400 " + std::to_string(style.font_size) + "px \"cw-face-" +
               std::to_string(registered->face->id) + "\"";
    std::string font;
    if (style.italic) font += "italic ";
    font += std::to_string(static_cast<int>(style.font_weight));
    font += ' ';
    font += std::to_string(style.font_size);
    font += "px ";
    if (style.font_family.empty()) {
        font += "system-ui, -apple-system, 'Segoe UI', Roboto, sans-serif";
    } else {
        font += '"';
        font += style.font_family;
        font += "\", system-ui, sans-serif";
    }
    return font;
}

struct Metrics
{
    float advance = 0.0f;
    float ascent  = 0.0f;
    float descent = 0.0f;
};

Metrics measureSpan(const TextSpan& span, const std::string& font)
{
    float out[3] = {};
    cw_web_text_measure(span.text.c_str(), font.c_str(), out);
    return Metrics{ out[0], out[1], out[2] };
}

class WebTextRasterizer final : public ITextRasterizer
{
public:
    bool isAvailable() const noexcept override { return true; }

    Size measure(const TextSpan& span) override
    {
        // The advance without letter spacing (TextSystem adds it).
        const auto m = measureSpan(span, cssFont(span.style));
        if (const auto registered = detail::matchRegisteredFace(span.style))
        {
            const auto& f = *registered->face;
            const float size = span.style.font_size;
            return Size{ m.advance, f.ascent(size) + f.descent(size) + f.leading(size) };
        }
        return Size{ m.advance, m.ascent + m.descent };
    }

    Bitmap rasterize(const TextSpan& span) override
    {
        Bitmap bmp;
        if (span.text.empty()) return bmp;
        const TextStyle& style = span.style;
        const std::string font = cssFont(style);
        auto m = measureSpan(span, font);
        float baseline = m.ascent;
        float height   = m.ascent + m.descent;
        float stroke   = 0.0f;
        // A registered font: its own line metrics, the baseline at ascent +
        // leading from the top (TextMetrics::baseline()), as everywhere.
        if (const auto registered = detail::matchRegisteredFace(style))
        {
            const auto& f = *registered->face;
            baseline = f.leading(style.font_size) + f.ascent(style.font_size);
            height   = baseline + f.descent(style.font_size);
            if (registered->synthetic_bold) stroke = detail::syntheticBoldWidth(style.font_size);
        }
        // Letter spacing after every code point, as the text system counts it.
        float spacing = 0.0f;
        if (style.letter_spacing != 0.0f)
            for (unsigned char ch : span.text)
                if ((ch & 0xC0) != 0x80) spacing += style.letter_spacing;
        bmp.width  = static_cast<int>(std::ceil(std::max(m.advance + spacing, 0.0f)));
        bmp.height = static_cast<int>(std::ceil(height));
        if (bmp.width <= 0 || bmp.height <= 0) return Bitmap{};
        bmp.pixels.resize(static_cast<size_t>(bmp.width) * bmp.height * 4);
        const Color& c = style.color;
        cw_web_text_rasterize(span.text.c_str(), font.c_str(), c.r, c.g, c.b, c.a,
                              bmp.width, bmp.height, baseline, style.letter_spacing, stroke, bmp.pixels.data());
        return bmp;
    }
};

} // namespace

std::unique_ptr<ITextRasterizer> createPlatformTextRasterizer()
{
    return std::make_unique<WebTextRasterizer>();
}

} // namespace systems::leal::campello_widgets
