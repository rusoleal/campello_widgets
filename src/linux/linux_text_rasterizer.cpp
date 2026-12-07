#include "linux_text_rasterizer.hpp"
#include "../ui/font_registry_internal.hpp"
#include <campello_widgets/ui/draw_backend.hpp>
#include <campello_widgets/ui/rect.hpp>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_BITMAP_H
#include FT_GLYPH_H
#include FT_OUTLINE_H

#include <hb.h>
#include <hb-ft.h>

#include <fontconfig/fontconfig.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>

namespace systems::leal::campello_widgets
{

// ---------------------------------------------------------------------------
// Glyph layout helper
// ---------------------------------------------------------------------------
struct GlyphLayout
{
    uint32_t glyph_id;
    float    origin_x;
    float    origin_y;
    float    bmp_left;
    float    bmp_top;
    int      bmp_width;
    int      bmp_height;
};

static bool shapeAndLayout(
    FT_Face    face,
    hb_font_t* hb_font,
    const char* text,
    float       size,
    std::vector<GlyphLayout>& out_glyphs,
    float& out_width,
    float& out_height,
    float* out_advance = nullptr)
{
    out_glyphs.clear();
    if (!face || !hb_font || !text || text[0] == '\0') return false;

    FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(std::max(1.0f, size)));
    hb_ft_font_changed(hb_font);  // sync HarfBuzz scale after FT size change

    hb_buffer_t* buf = hb_buffer_create();
    hb_buffer_add_utf8(buf, text, -1, 0, -1);
    hb_buffer_set_direction(buf, HB_DIRECTION_LTR);
    hb_buffer_set_script(buf, HB_SCRIPT_LATIN);
    hb_buffer_set_language(buf, hb_language_from_string("en", -1));

    hb_shape(hb_font, buf, nullptr, 0);

    unsigned int         glyph_count = 0;
    hb_glyph_info_t*     infos       = hb_buffer_get_glyph_infos(buf, &glyph_count);
    hb_glyph_position_t* positions   = hb_buffer_get_glyph_positions(buf, &glyph_count);

    if (glyph_count == 0) {
        hb_buffer_destroy(buf);
        return false;
    }

    out_glyphs.reserve(glyph_count);

    float cursor_x = 0.0f;
    float cursor_y = 0.0f;
    float min_x = 1e9f, max_x = -1e9f;
    float min_y = 1e9f, max_y = -1e9f;

    (void)face->size->metrics.descender; // unused

    for (unsigned int i = 0; i < glyph_count; ++i) {
        uint32_t gid = infos[i].codepoint;
        float x_offset  = positions[i].x_offset  / 64.0f;
        float y_offset  = positions[i].y_offset  / 64.0f;
        float x_advance = positions[i].x_advance / 64.0f;

        float origin_x = cursor_x + x_offset;
        float origin_y = cursor_y + y_offset;

        // Load glyph metrics (no rendering yet — just bbox)
        if (FT_Load_Glyph(face, gid, FT_LOAD_DEFAULT) != 0) {
            cursor_x += x_advance;
            continue;
        }

        FT_GlyphSlot slot = face->glyph;
        float bl = static_cast<float>(slot->bitmap_left);
        float bt = static_cast<float>(slot->bitmap_top);
        float gw = static_cast<float>(slot->bitmap.width);
        float gh = static_cast<float>(slot->bitmap.rows);

        GlyphLayout gl{};
        gl.glyph_id   = gid;
        gl.origin_x   = origin_x;
        gl.origin_y   = origin_y;
        gl.bmp_left   = bl;
        gl.bmp_top    = bt;
        gl.bmp_width  = static_cast<int>(gw);
        gl.bmp_height = static_cast<int>(gh);
        out_glyphs.push_back(gl);

        float glyph_left   = origin_x + bl;
        float glyph_right  = glyph_left + gw;
        float glyph_top    = origin_y - bt;
        float glyph_bottom = glyph_top + gh;

        min_x = std::min(min_x, glyph_left);
        max_x = std::max(max_x, glyph_right);
        min_y = std::min(min_y, glyph_top);
        max_y = std::max(max_y, glyph_bottom);

        cursor_x += x_advance;
    }

    hb_buffer_destroy(buf);

    if (out_glyphs.empty()) {
        out_width  = 0.0f;
        out_height = 0.0f;
        return false;
    }

    out_width  = max_x - min_x;   // visual bounding box (used for bitmap sizing)
    out_height = max_y - min_y;
    if (out_advance) *out_advance = cursor_x;  // total HarfBuzz advance (includes trailing spaces)

    // Adjust glyph origins so the top-left of the bbox is at (0,0)
    for (auto& gl : out_glyphs) {
        gl.origin_x -= min_x;
        gl.origin_y -= min_y;
    }

    return true;
}

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------

LinuxTextRasterizer::LinuxTextRasterizer()
{
    initialize();
}

LinuxTextRasterizer::~LinuxTextRasterizer()
{
    auto release = [](FontVariant& v) {
        if (v.hb_font) { hb_font_destroy(v.hb_font); v.hb_font = nullptr; }
        if (v.face)    { FT_Done_Face(v.face);        v.face    = nullptr; }
    };
    for (auto& v : variants_) release(v);
    for (auto& [id, v] : registered_) release(v);
    for (auto& [name, v] : families_) release(v);
    if (ft_lib_) { FT_Done_FreeType(ft_lib_); ft_lib_ = nullptr; }
}

bool LinuxTextRasterizer::initialize()
{
    if (initialized_) return variants_[0].face != nullptr;
    initialized_ = true;

    if (FT_Init_FreeType(&ft_lib_) != 0) {
        std::cerr << "[LinuxTextRasterizer] Failed to init FreeType\n";
        return false;
    }

    FcInit();

    // Load all 4 variants. Index = (bold<<1 | italic).
    const struct { bool bold; bool italic; } kVariants[4] = {
        {false, false}, {false, true}, {true, false}, {true, true}
    };
    for (int i = 0; i < 4; ++i) {
        std::string path;
        if (!findSystemFont("sans", kVariants[i].bold, kVariants[i].italic, path)) continue;
        FT_Face face = nullptr;
        if (FT_New_Face(ft_lib_, path.c_str(), 0, &face) != 0) continue;
        hb_font_t* hb = hb_ft_font_create_referenced(face);
        if (!hb) { FT_Done_Face(face); continue; }
        variants_[i].face    = face;
        variants_[i].hb_font = hb;
    }

    if (!variants_[0].face)
        std::cerr << "[LinuxTextRasterizer] No regular system font found\n";

    return variants_[0].face != nullptr;
}

bool LinuxTextRasterizer::findSystemFont(const std::string& family, bool bold, bool italic, std::string& out_path)
{
    FcPattern* pattern = FcPatternCreate();
    if (!pattern) return false;

    FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
    FcPatternAddInteger(pattern, FC_WEIGHT, bold   ? FC_WEIGHT_BOLD    : FC_WEIGHT_REGULAR);
    FcPatternAddInteger(pattern, FC_SLANT,  italic ? FC_SLANT_ITALIC   : FC_SLANT_ROMAN);
    FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);

    FcResult result;
    FcPattern* font = FcFontMatch(nullptr, pattern, &result);
    FcPatternDestroy(pattern);
    if (!font) return false;

    FcChar8* file = nullptr;
    if (FcPatternGetString(font, FC_FILE, 0, &file) == FcResultMatch && file)
        out_path = reinterpret_cast<const char*>(file);

    FcPatternDestroy(font);
    return !out_path.empty();
}

LinuxTextRasterizer::FontVariant& LinuxTextRasterizer::variantFor(const TextSpan& span)
{
    const bool bold   = span.style.font_weight == FontWeight::bold;
    const bool italic = span.style.italic;
    // An installed family by name (fontconfig's best match for it).
    if (!span.style.font_family.empty())
    {
        const std::string key = span.style.font_family + (bold ? "|b" : "|") + (italic ? "i" : "");
        auto it = families_.find(key);
        if (it == families_.end())
        {
            FontVariant v;
            std::string path;
            if (findSystemFont(span.style.font_family, bold, italic, path) &&
                FT_New_Face(ft_lib_, path.c_str(), 0, &v.face) == 0)
            {
                v.hb_font = hb_ft_font_create_referenced(v.face);
                if (!v.hb_font) { FT_Done_Face(v.face); v.face = nullptr; }
            }
            it = families_.emplace(key, v).first;
        }
        if (it->second.face) return it->second;
    }
    const int  idx    = (bold ? 2 : 0) | (italic ? 1 : 0);
    // Fall back to regular if the requested variant failed to load.
    if (variants_[idx].face) return variants_[idx];
    if (variants_[0].face)   return variants_[0];
    return variants_[0];
}

// ---------------------------------------------------------------------------
// measure
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Registered fonts
// ---------------------------------------------------------------------------

namespace
{
    // Unhinted, as CoreText draws: advances stay the font's, not rounded.
    constexpr FT_Int32 kRegisteredLoad = FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP;

    struct Shaped { uint32_t glyph; float x; float y; };

    // Shapes `text`; letter spacing after every cluster. Returns the advance.
    float shapeRegistered(FT_Face face, hb_font_t* hb, const TextSpan& span, std::vector<Shaped>& out)
    {
        out.clear();
        FT_Set_Char_Size(face, 0, static_cast<FT_F26Dot6>(std::lround(std::max(1.0f, span.style.font_size) * 64.0f)), 72, 72);
        hb_ft_font_changed(hb);
        hb_ft_font_set_load_flags(hb, kRegisteredLoad);
        hb_buffer_t* buf = hb_buffer_create();
        hb_buffer_add_utf8(buf, span.text.c_str(), -1, 0, -1);
        hb_buffer_guess_segment_properties(buf);
        hb_shape(hb, buf, nullptr, 0);
        unsigned int count = 0;
        const hb_glyph_info_t*     infos     = hb_buffer_get_glyph_infos(buf, &count);
        const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(buf, &count);
        float x = 0.0f;
        for (unsigned int i = 0; i < count; ++i)
        {
            out.push_back({infos[i].codepoint, x + positions[i].x_offset / 64.0f, -positions[i].y_offset / 64.0f});
            x += positions[i].x_advance / 64.0f;
            const bool last_of_cluster = i + 1 == count || infos[i + 1].cluster != infos[i].cluster;
            if (last_of_cluster)
            {
                // Per code point, as the text system counts it.
                const unsigned int end = i + 1 < count ? infos[i + 1].cluster : static_cast<unsigned int>(span.text.size());
                for (unsigned int b = infos[i].cluster; b < end && b < span.text.size(); ++b)
                    if ((static_cast<unsigned char>(span.text[b]) & 0xC0) != 0x80) x += span.style.letter_spacing;
            }
        }
        hb_buffer_destroy(buf);
        return x;
    }
}

LinuxTextRasterizer::FontVariant* LinuxTextRasterizer::registeredVariant(
    std::uint64_t id, const std::vector<std::uint8_t>& data, std::uint32_t index)
{
    auto it = registered_.find(id);
    if (it == registered_.end())
    {
        FontVariant v;
        // The registry keeps the bytes for the life of the process.
        if (ft_lib_ && FT_New_Memory_Face(ft_lib_, data.data(), static_cast<FT_Long>(data.size()),
                                          static_cast<FT_Long>(index), &v.face) == 0)
        {
            v.hb_font = hb_ft_font_create_referenced(v.face);
            if (!v.hb_font) { FT_Done_Face(v.face); v.face = nullptr; }
        }
        it = registered_.emplace(id, v).first;
    }
    return it->second.face ? &it->second : nullptr;
}

Size LinuxTextRasterizer::measureRegistered(const TextSpan& span)
{
    const auto match = detail::matchRegisteredFace(span.style);
    const auto& f = *match->face;
    const float size = span.style.font_size;
    const float height = f.ascent(size) + f.descent(size) + f.leading(size);
    FontVariant* v = registeredVariant(f.id, *f.data, f.index);
    if (!v || span.text.empty()) return Size{0.0f, height};
    // The advance without letter spacing (TextSystem adds it).
    TextSpan plain = span;
    plain.style.letter_spacing = 0.0f;
    std::vector<Shaped> glyphs;
    return Size{shapeRegistered(v->face, v->hb_font, plain, glyphs), height};
}

LinuxTextRasterizer::Bitmap LinuxTextRasterizer::rasterizeRegistered(const TextSpan& span)
{
    Bitmap bmp;
    const auto match = detail::matchRegisteredFace(span.style);
    const auto& f = *match->face;
    FontVariant* v = registeredVariant(f.id, *f.data, f.index);
    if (!v || span.text.empty()) return bmp;
    std::vector<Shaped> glyphs;
    const float advance = shapeRegistered(v->face, v->hb_font, span, glyphs);
    const float size = span.style.font_size;
    // The line's box: the baseline at ascent + leading from the top
    // (TextMetrics::baseline()), as on every platform.
    const float baseline = f.leading(size) + f.ascent(size);
    const int w = static_cast<int>(std::ceil(std::max(advance, 0.0f)));
    const int h = static_cast<int>(std::ceil(baseline + f.descent(size)));
    if (w <= 0 || h <= 0) return bmp;
    bmp.width = w;
    bmp.height = h;
    bmp.pixels.assign(static_cast<size_t>(w) * h * 4, 0);
    const Color& c = span.style.color;
    const FT_Pos embolden = match->synthetic_bold
        ? static_cast<FT_Pos>(std::lround(detail::syntheticBoldWidth(size) * 64.0f)) : 0;
    for (const auto& g : glyphs)
    {
        if (FT_Load_Glyph(v->face, g.glyph, kRegisteredLoad) != 0) continue;
        FT_GlyphSlot slot = v->face->glyph;
        if (embolden && slot->format == FT_GLYPH_FORMAT_OUTLINE) FT_Outline_Embolden(&slot->outline, embolden);
        // Sub-pixel x: shift the outline before rendering it.
        const float gx = std::floor(g.x), fx = g.x - gx;
        if (slot->format == FT_GLYPH_FORMAT_OUTLINE && fx != 0.0f)
            FT_Outline_Translate(&slot->outline, static_cast<FT_Pos>(std::lround(fx * 64.0f)), 0);
        if (FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL) != 0) continue;
        const FT_Bitmap& gb = slot->bitmap;
        if (gb.pixel_mode != FT_PIXEL_MODE_GRAY) continue;
        const int dst_x = static_cast<int>(gx) + slot->bitmap_left;
        const int dst_y = static_cast<int>(std::lround(baseline + g.y)) - slot->bitmap_top;
        for (unsigned int row = 0; row < gb.rows; ++row)
        {
            const int py = dst_y + static_cast<int>(row);
            if (py < 0 || py >= h) continue;
            for (unsigned int col = 0; col < gb.width; ++col)
            {
                const int px = dst_x + static_cast<int>(col);
                if (px < 0 || px >= w) continue;
                const uint8_t a = gb.buffer[row * gb.pitch + col];
                uint8_t* p = bmp.pixels.data() + (static_cast<size_t>(py) * w + px) * 4;
                if (a <= p[3]) continue;  // overlapping glyphs: the strongest coverage
                p[0] = static_cast<uint8_t>(c.b * a);
                p[1] = static_cast<uint8_t>(c.g * a);
                p[2] = static_cast<uint8_t>(c.r * a);
                p[3] = a;
            }
        }
    }
    return bmp;
}

Size LinuxTextRasterizer::measure(const TextSpan& span)
{
    std::lock_guard<std::mutex> lock(ft_mutex_);
    if (detail::matchRegisteredFace(span.style)) return measureRegistered(span);
    if (!isAvailable() || span.text.empty()) {
        const float char_width  = span.style.font_size * 0.6f;
        const float line_height = span.style.font_size * 1.2f;
        return Size{ char_width * static_cast<float>(span.text.size()), line_height };
    }

    auto& v = variantFor(span);
    std::vector<GlyphLayout> glyphs;
    float width, height, advance = 0.0f;
    if (!shapeAndLayout(v.face, v.hb_font, span.text.c_str(),
                        span.style.font_size, glyphs, width, height, &advance)) {
        const float char_width  = span.style.font_size * 0.6f;
        const float line_height = span.style.font_size * 1.2f;
        return Size{ char_width * static_cast<float>(span.text.size()), line_height };
    }

    // Use the total HarfBuzz advance as the layout width so that trailing
    // spaces in one span correctly separate it from the next span.
    return Size{ advance, height };
}

// ---------------------------------------------------------------------------
// rasterize
// ---------------------------------------------------------------------------

LinuxTextRasterizer::Bitmap LinuxTextRasterizer::rasterize(const TextSpan& span)
{
    std::lock_guard<std::mutex> lock(ft_mutex_);
    if (detail::matchRegisteredFace(span.style)) return rasterizeRegistered(span);
    Bitmap bmp;
    if (!isAvailable() || span.text.empty()) return bmp;

    auto& v = variantFor(span);
    std::vector<GlyphLayout> glyphs;
    float width_f, height_f;
    if (!shapeAndLayout(v.face, v.hb_font, span.text.c_str(),
                        span.style.font_size, glyphs, width_f, height_f)) {
        return bmp;
    }

    int w = static_cast<int>(std::ceil(width_f));
    int h = static_cast<int>(std::ceil(height_f));
    if (w <= 0 || h <= 0) return bmp;

    // Allocate BGRA8 buffer, cleared to transparent black
    bmp.width  = w;
    bmp.height = h;
    bmp.pixels.resize(static_cast<size_t>(w) * h * 4, 0);

    const Color& c = span.style.color;

    for (const auto& gl : glyphs) {
        if (gl.bmp_width <= 0 || gl.bmp_height <= 0) continue;

        if (FT_Load_Glyph(v.face, gl.glyph_id, FT_LOAD_RENDER) != 0) continue;

        FT_GlyphSlot slot = v.face->glyph;
        FT_Bitmap* ftbmp = &slot->bitmap;

        if (ftbmp->pixel_mode != FT_PIXEL_MODE_GRAY) continue;

        int dst_x = static_cast<int>(gl.origin_x + gl.bmp_left);
        int dst_y = static_cast<int>(gl.origin_y - gl.bmp_top);

        // Clamp to bitmap bounds
        int src_w = ftbmp->width;
        int src_h = ftbmp->rows;
        int src_pitch = ftbmp->pitch;

        for (int row = 0; row < src_h; ++row) {
            int py = dst_y + row;
            if (py < 0 || py >= h) continue;

            const uint8_t* src_row = ftbmp->buffer + row * src_pitch;
            uint8_t* dst_row = bmp.pixels.data() + (py * w + dst_x) * 4;

            for (int col = 0; col < src_w; ++col) {
                int px = dst_x + col;
                if (px < 0 || px >= w) continue;

                uint8_t alpha = src_row[col];
                if (alpha == 0) continue;

                uint8_t* p = dst_row + col * 4;
                // Premultiplied alpha BGRA
                p[0] = static_cast<uint8_t>(c.b * alpha);
                p[1] = static_cast<uint8_t>(c.g * alpha);
                p[2] = static_cast<uint8_t>(c.r * alpha);
                p[3] = alpha;
            }
        }
    }

    return bmp;
}

std::unique_ptr<ITextRasterizer> createPlatformTextRasterizer()
{
    return std::make_unique<LinuxTextRasterizer>();
}

} // namespace systems::leal::campello_widgets
