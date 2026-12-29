#include "ui/blend_colors.hpp"
#include <algorithm>
#include <cmath>

namespace systems::leal::campello_widgets
{
    namespace
    {
        // W3C Compositing and Blending Level 1, section 10:
        // https://www.w3.org/TR/compositing-1/#blending
        struct Rgb { float r, g, b; };

        float multiplyOf(float s, float d) { return s * d; }
        float screenOf(float s, float d) { return s + d - s * d; }
        float hardLightOf(float s, float d)
        {
            return s <= 0.5f ? multiplyOf(d, 2.0f * s) : screenOf(d, 2.0f * s - 1.0f);
        }
        float colorDodgeOf(float s, float d)
        {
            if (d <= 0.0f) return 0.0f;
            if (s >= 1.0f) return 1.0f;
            return std::min(1.0f, d / (1.0f - s));
        }
        float colorBurnOf(float s, float d)
        {
            if (d >= 1.0f) return 1.0f;
            if (s <= 0.0f) return 0.0f;
            return 1.0f - std::min(1.0f, (1.0f - d) / s);
        }
        float softLightOf(float s, float d)
        {
            if (s <= 0.5f) return d - (1.0f - 2.0f * s) * d * (1.0f - d);
            const float dd = d <= 0.25f ? ((16.0f * d - 12.0f) * d + 4.0f) * d : std::sqrt(d);
            return d + (2.0f * s - 1.0f) * (dd - d);
        }

        float lum(Rgb c) { return 0.3f * c.r + 0.59f * c.g + 0.11f * c.b; }
        Rgb clipColor(Rgb c)
        {
            const float l = lum(c);
            const float n = std::min({c.r, c.g, c.b});
            const float x = std::max({c.r, c.g, c.b});
            if (n < 0.0f)
                c = {l + (c.r - l) * l / (l - n), l + (c.g - l) * l / (l - n), l + (c.b - l) * l / (l - n)};
            if (x > 1.0f)
                c = {l + (c.r - l) * (1.0f - l) / (x - l), l + (c.g - l) * (1.0f - l) / (x - l),
                     l + (c.b - l) * (1.0f - l) / (x - l)};
            return c;
        }
        Rgb setLum(Rgb c, float l)
        {
            const float d = l - lum(c);
            return clipColor({c.r + d, c.g + d, c.b + d});
        }
        float sat(Rgb c) { return std::max({c.r, c.g, c.b}) - std::min({c.r, c.g, c.b}); }
        Rgb setSat(Rgb c, float s)
        {
            const float n = std::min({c.r, c.g, c.b});
            const float x = std::max({c.r, c.g, c.b});
            if (x <= n) return {0.0f, 0.0f, 0.0f};
            return {(c.r - n) * s / (x - n), (c.g - n) * s / (x - n), (c.b - n) * s / (x - n)};
        }

        /// B(Cs, Cd), unpremultiplied colours.
        Rgb blendOf(BlendMode mode, Rgb s, Rgb d)
        {
            const auto each = [&](float (*f)(float, float)) { return Rgb{f(s.r, d.r), f(s.g, d.g), f(s.b, d.b)}; };
            switch (mode)
            {
            case BlendMode::overlay:
                return Rgb{hardLightOf(d.r, s.r), hardLightOf(d.g, s.g), hardLightOf(d.b, s.b)};
            case BlendMode::darken: return {std::min(s.r, d.r), std::min(s.g, d.g), std::min(s.b, d.b)};
            case BlendMode::lighten: return {std::max(s.r, d.r), std::max(s.g, d.g), std::max(s.b, d.b)};
            case BlendMode::colorDodge: return each(colorDodgeOf);
            case BlendMode::colorBurn: return each(colorBurnOf);
            case BlendMode::hardLight: return each(hardLightOf);
            case BlendMode::softLight: return each(softLightOf);
            case BlendMode::difference: return {std::fabs(s.r - d.r), std::fabs(s.g - d.g), std::fabs(s.b - d.b)};
            case BlendMode::exclusion:
                return {s.r + d.r - 2.0f * s.r * d.r, s.g + d.g - 2.0f * s.g * d.g, s.b + d.b - 2.0f * s.b * d.b};
            case BlendMode::multiply: return each(multiplyOf);
            case BlendMode::hue: return setLum(setSat(s, sat(d)), lum(d));
            case BlendMode::saturation: return setLum(setSat(d, sat(s)), lum(d));
            case BlendMode::color: return setLum(s, lum(d));
            case BlendMode::luminosity: return setLum(d, lum(s));
            default: return s;
            }
        }
    }

    Color blendColors(const Color& src, const Color& dst, BlendMode mode)
    {
        if (blendsWithDestination(mode))
        {
            // co = cs (1 - ad) + cd (1 - as) + as ad B(Cs, Cd), premultiplied out.
            const float sa = src.a, da = dst.a;
            const Rgb b = blendOf(mode, {src.r, src.g, src.b}, {dst.r, dst.g, dst.b});
            const float both = sa * da;
            const float r = src.r * sa * (1.0f - da) + dst.r * da * (1.0f - sa) + both * b.r;
            const float g = src.g * sa * (1.0f - da) + dst.g * da * (1.0f - sa) + both * b.g;
            const float bl = src.b * sa * (1.0f - da) + dst.b * da * (1.0f - sa) + both * b.b;
            const float a = sa + da - both;
            return (a > 1e-5f)
                ? Color::fromRGBA(r / a, g / a, bl / a, a)
                : Color::fromRGBA(0.0f, 0.0f, 0.0f, 0.0f);
        }

        const float sr = src.r * src.a, sg = src.g * src.a, sb = src.b * src.a, sa = src.a;
        const float dr = dst.r * dst.a, dg = dst.g * dst.a, db = dst.b * dst.a, da = dst.a;

        if (mode == BlendMode::modulate)
        {
            const float a = sa * da;
            return (a > 1e-5f)
                ? Color::fromRGBA(sr * dr / a, sg * dg / a, sb * db / a, a)
                : Color::fromRGBA(0.0f, 0.0f, 0.0f, 0.0f);
        }

        if (mode == BlendMode::screen)
        {
            const float r = sr + dr - sr * dr, g = sg + dg - sg * dg, b = sb + db - sb * db;
            const float a = sa + da - sa * da;
            return (a > 1e-5f)
                ? Color::fromRGBA(r / a, g / a, b / a, a)
                : Color::fromRGBA(0.0f, 0.0f, 0.0f, 0.0f);
        }

        float fa = 1.0f, fb = 0.0f;
        switch (mode)
        {
            case BlendMode::clear:   fa = 0.0f;      fb = 0.0f;      break;
            case BlendMode::src:     fa = 1.0f;      fb = 0.0f;      break;
            case BlendMode::dst:     fa = 0.0f;      fb = 1.0f;      break;
            case BlendMode::srcOver: fa = 1.0f;      fb = 1.0f - sa; break;
            case BlendMode::dstOver: fa = 1.0f - da; fb = 1.0f;      break;
            case BlendMode::srcIn:   fa = da;        fb = 0.0f;      break;
            case BlendMode::dstIn:   fa = 0.0f;      fb = sa;        break;
            case BlendMode::srcOut:  fa = 1.0f - da; fb = 0.0f;      break;
            case BlendMode::dstOut:  fa = 0.0f;      fb = 1.0f - sa; break;
            case BlendMode::srcATop: fa = da;        fb = 1.0f - sa; break;
            case BlendMode::dstATop: fa = 1.0f - da; fb = sa;        break;
            case BlendMode::xorMode: fa = 1.0f - da; fb = 1.0f - sa; break;
            case BlendMode::plus:    fa = 1.0f;      fb = 1.0f;      break;
            default: break; // handled above
        }

        float r = sr * fa + dr * fb;
        float g = sg * fa + dg * fb;
        float b = sb * fa + db * fb;
        float a = sa * fa + da * fb;
        if (mode == BlendMode::plus)
        {
            r = std::min(r, 1.0f); g = std::min(g, 1.0f);
            b = std::min(b, 1.0f); a = std::min(a, 1.0f);
        }

        return (a > 1e-5f)
            ? Color::fromRGBA(r / a, g / a, b / a, a)
            : Color::fromRGBA(0.0f, 0.0f, 0.0f, 0.0f);
    }
}
