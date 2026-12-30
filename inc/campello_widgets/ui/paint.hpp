#pragma once

#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/ui/image_filter.hpp>
#include <campello_widgets/ui/shader.hpp>
#include <array>
#include <optional>

namespace systems::leal::campello_widgets
{

    /** @brief Whether a shape is filled or stroked. */
    enum class PaintStyle
    {
        fill,   ///< Fill the interior of the shape.
        stroke, ///< Draw the outline of the shape.
    };

    /**
     * @brief How the two open ends of a stroked line/path are drawn.
     * Mirrors Flutter's `StrokeCap`. Only meaningful for `PaintStyle::stroke`
     * and only at ends that aren't shared with another segment (a closed
     * path/rect has none).
     */
    enum class StrokeCap
    {
        butt,   ///< Ends exactly at the segment's endpoint (default).
        round,  ///< A semicircle of radius `stroke_width / 2` past the endpoint.
        square, ///< A square extension of `stroke_width / 2` past the endpoint.
    };

    /**
     * @brief How two stroked segments meet at a shared vertex. Mirrors
     * Flutter's `StrokeJoin`. Only meaningful for `PaintStyle::stroke` and
     * only where a path/rect outline has an interior vertex (a `drawLine()`
     * has none).
     */
    enum class StrokeJoin
    {
        miter, ///< Segments' outer edges extended to meet at a point (default),
               ///< falling back to `bevel` past `stroke_miter_limit`.
        round, ///< A filled circle of radius `stroke_width / 2` at the vertex.
        bevel, ///< A flat triangle directly connecting the two outer corners.
    };

    /**
     * @brief Blend modes for compositing colors: Flutter's BlendMode, in
     * its order (the values are Flutter's).
     *
     * From `overlay` on, the modes blend each colour with the one under it
     * (W3C Compositing and Blending Level 1): no fixed-function blend state
     * can, so they read what's under them. For now they apply to layers
     * (`Canvas::saveLayer`'s paint, ADVANCED_BLEND_MODES_PROPOSAL.md);
     * elsewhere they draw as `srcOver`.
     */
    enum class BlendMode
    {
        clear,       /// Drop both source and destination
        src,         /// Keep source, drop destination
        dst,         /// Keep destination, drop source
        srcOver,     /// Source over destination (default)
        dstOver,     /// Destination over source
        srcIn,       /// Source where destination is
        dstIn,       /// Destination where source is
        srcOut,      /// Source where destination is not
        dstOut,      /// Destination where source is not
        srcATop,     /// Source on top of destination
        dstATop,     /// Destination on top of source
        xorMode,     /// XOR of source and destination
        plus,        /// Sum of source and destination
        modulate,    /// Product of source and destination, alpha too: where the source is clear, so is the result (not `multiply`)
        screen,      /// Source plus destination minus their product: lightens, never past white
        overlay,     /// Multiplies or screens, by the destination: `hardLight` with the two swapped
        darken,      /// The darker of the two, per channel
        lighten,     /// The lighter of the two, per channel
        colorDodge,  /// Brightens the destination to reflect the source
        colorBurn,   /// Darkens the destination to reflect the source
        hardLight,   /// Multiplies or screens, by the source
        softLight,   /// Darkens or lightens, by the source: a softer `hardLight`
        difference,  /// The lighter minus the darker, per channel
        exclusion,   /// As `difference`, lower in contrast
        multiply,    /// Product of the colours; where either is clear, the other shows as it is
        hue,         /// The source's hue, the destination's saturation and luminosity
        saturation,  /// The source's saturation, the destination's hue and luminosity
        color,       /// The source's hue and saturation, the destination's luminosity
        luminosity,  /// The source's luminosity, the destination's hue and saturation
    };

    /// Whether `mode` blends colours with what's under them (`overlay` to
    /// `luminosity`), so it needs to read the destination.
    constexpr bool blendsWithDestination(BlendMode mode) noexcept
    {
        return static_cast<int>(mode) >= static_cast<int>(BlendMode::overlay);
    }

    /** @brief What a ColorFilter does. */
    enum class ColorFilterKind
    {
        mode,    ///< Blends `color` against what is drawn, with `blend_mode`.
        matrix,  ///< Multiplies each colour by the 4x5 `values`.
    };

    /**
     * @brief Changes the colours of what is drawn. Mirrors Flutter's
     * `ColorFilter`: `mode(color, blendMode)`, `matrix(values)` and
     * `luminanceToAlpha()` (LAYER_BLENDING_PROPOSAL.md).
     *
     * - `mode` blends a fixed colour against a shape's own colour (see
     *   `Paint::color_filter`). On a layer it has no effect.
     * - `matrix` maps each pixel's straight (not premultiplied) colour:
     *   `r' = values[0]*r + values[1]*g + values[2]*b + values[3]*a + values[4]`,
     *   then g', b' and a' from the next rows, clamped to 0..1. **Offsets
     *   are in 0..1**, not Flutter's 0..255: invert is `{-1,0,0,0,1, ...}`.
     *   On a layer (`saveLayer()`, `ColorFiltered`) every pixel of it is
     *   mapped, on the GPU, after its image filter. On a shape it maps the
     *   shape's solid colour once, on the CPU (gradients and images are
     *   left alone); drawing in a layer maps everything.
     */
    struct ColorFilter
    {
        Color           color;
        BlendMode       blend_mode = BlendMode::srcIn;
        ColorFilterKind kind       = ColorFilterKind::mode;
        /// matrix: four rows of five, row-major (identity by default).
        std::array<float, 20> values{1, 0, 0, 0, 0,
                                     0, 1, 0, 0, 0,
                                     0, 0, 1, 0, 0,
                                     0, 0, 0, 1, 0};

        static ColorFilter mode(Color c, BlendMode m) noexcept { return ColorFilter{c, m}; }

        static ColorFilter matrix(const std::array<float, 20>& v) noexcept
        {
            ColorFilter f;
            f.kind   = ColorFilterKind::matrix;
            f.values = v;
            return f;
        }

        /// Alpha from brightness (Rec. 709 luminance), colour black: a
        /// layer's light becomes its coverage. What luma masks are made of.
        static ColorFilter luminanceToAlpha() noexcept
        {
            return matrix({0, 0, 0, 0, 0,
                           0, 0, 0, 0, 0,
                           0, 0, 0, 0, 0,
                           0.2126f, 0.7152f, 0.0722f, 0, 0});
        }

        /// No colour: luminance into r, g and b, alpha kept.
        static ColorFilter greyscale() noexcept
        {
            return matrix({0.2126f, 0.7152f, 0.0722f, 0, 0,
                           0.2126f, 0.7152f, 0.0722f, 0, 0,
                           0.2126f, 0.7152f, 0.0722f, 0, 0,
                           0, 0, 0, 1, 0});
        }

        /// `c` mapped by this filter as a matrix (mode filters: unchanged).
        Color applyMatrix(const Color& c) const noexcept
        {
            if (kind != ColorFilterKind::matrix) return c;
            const float in[4] = {c.r, c.g, c.b, c.a};
            float out[4];
            for (int row = 0; row < 4; ++row)
            {
                const float* m = values.data() + row * 5;
                const float v = m[0] * in[0] + m[1] * in[1] + m[2] * in[2] + m[3] * in[3] + m[4];
                out[row] = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
            }
            return Color::fromRGBA(out[0], out[1], out[2], out[3]);
        }

        bool operator==(const ColorFilter&) const noexcept = default;
    };

    /// The name ColorFilter had when it could only blend a colour.
    using ColorFilterMode = ColorFilter;

    /**
     * @brief Sampling/mipmapping quality for texture-based draws.
     *
     * Mirrors Flutter's `FilterQuality`. `none` selects nearest-neighbor
     * sampling (crisp, blocky when scaled); `low`/`medium`/`high` all
     * currently select bilinear sampling -- this engine has no mipmapping
     * or anisotropic filtering yet, so those three are indistinguishable
     * today. The enum keeps the full Flutter surface for API familiarity
     * and so a future mipmap/anisotropic implementation has where to land.
     */
    enum class FilterQuality
    {
        none,   ///< Nearest-neighbor.
        low,    ///< Bilinear (same as medium/high today).
        medium, ///< Bilinear (same as low/high today).
        high,   ///< Bilinear (same as low/medium today).
    };

    /**
     * @brief Describes how a shape should be drawn.
     *
     * Passed to PaintContext drawing operations to control color,
     * fill/stroke style, and stroke width.
     */
    struct Paint
    {
        /** @brief The color to use for fill or stroke. */
        Color color = Color::black();

        /** @brief Whether to fill or stroke the shape. */
        PaintStyle style = PaintStyle::fill;

        /** @brief Stroke width in logical pixels (only used when style == stroke). */
        float stroke_width = 1.0f;

        /** @brief Blend mode for compositing (default: srcOver). */
        BlendMode blend_mode = BlendMode::srcOver;

        /**
         * @brief Whether to invert `color` before drawing (e.g. red -> cyan).
         *
         * Applied once, on the CPU, when the draw command is recorded
         * (`Canvas::drawRect()` etc.) -- correct and free for these solid-
         * color shape fills/strokes, since inverting a single flat color is
         * identical whether done before or after rasterization. Does not
         * apply to `Canvas::drawImage()`/`drawTintedImage()` (per-pixel
         * texture content can't be inverted this way) or to `saveLayer()`'s
         * Paint (the layer's contents aren't a single color) -- those would
         * need real per-pixel GPU support, not implemented yet.
         */
        bool invert_colors = false;

        /**
         * @brief Sampling quality; currently unused by solid-color shape
         * draws (fill/stroke are analytic, not texture-sampled). For image
         * sampling quality, use the `filter_quality` parameter on
         * `Canvas::drawImage()`/`drawTintedImage()` directly.
         */
        FilterQuality filter_quality = FilterQuality::high;

        /**
         * @brief Gradient or fragment shader to paint the shape with,
         * overriding `color`.
         *
         * Mirrors (a subset of) Flutter's `Paint.shader`. A FragmentShader
         * fills the shape's bounding box (`f.position` from its top-left,
         * stroke outset included) and is cut to the shape. Supported by
         * `Canvas::drawRect()`/`drawCircle()`/`drawOval()`/`drawRRect()`/
         * `drawPath()`/`drawArc()`/`drawLine()`; NOT yet supported by
         * `drawDRRect()` or `drawPoints()` (both ignore it and fall back to
         * `color`). Implemented by wrapping the draw in a `beginShaderMask()`
         * / `endShaderMask()` scope internally -- the same mechanism
         * `BoxDecoration`'s own gradient fill/border use -- so it costs one
         * offscreen capture pass per shader-painted draw call, same as those.
         *
         * The gradient's own `Offset` coordinates (`begin`/`end`/`center`)
         * are relative to the drawn shape's own tight bounding box (its
         * top-left corner is the origin), not absolute canvas coordinates --
         * e.g. a `LinearGradient{.begin = {0,0}, .end = {w,0}}` always spans
         * the shape's own bounding box left-to-right, regardless of where
         * that shape is actually drawn. Only `color`'s alpha channel is
         * still honored as an overall opacity multiplier on top of the
         * shader; its RGB is ignored.
         */
        std::optional<Shader> shader;

        /**
         * @brief Blends `color_filter->color` against this shape's own
         * drawn color using `color_filter->blend_mode`, overriding `color`.
         * Mirrors (a subset of) Flutter's `Paint.colorFilter` -- see
         * `ColorFilterMode`'s doc comment for the exact scope.
         *
         * Resolved entirely on the CPU when the draw command is recorded
         * (`Canvas::drawRect()` etc., same as `invert_colors`) -- correct
         * and free, since `ColorFilter.mode` blends against the shape's own
         * color, not the framebuffer's, so the result is a single known
         * value at record time for any solid-color fill/stroke. Exact
         * everywhere in a shape's opaque interior; only an approximation at
         * antialiased edge pixels for blend modes whose true alpha isn't a
         * pure multiplicative function of coverage (`srcOver`/`plus`/
         * `xorMode` and similar -- `srcIn`/`dstIn`/`modulate`/`clear`/
         * `dst`/`srcOut` are exact everywhere).
         *
         * Has no effect when `shader` is also set on the same `Paint` (the
         * shader path resolves its own white mask paint's color separately
         * -- a documented no-op, not a crash) or on `Canvas::drawImage()`/
         * `drawTintedImage()` (no `Paint` parameter there to carry it).
         */
        std::optional<ColorFilterMode> color_filter;

        /** @brief Cap style for the open ends of a stroke. See `StrokeCap`. */
        StrokeCap stroke_cap = StrokeCap::butt;

        /** @brief Join style where a stroke's segments meet. See `StrokeJoin`. */
        StrokeJoin stroke_join = StrokeJoin::miter;

        /**
         * @brief Miter join length limit, as a multiple of `stroke_width / 2`.
         * A `miter` join whose point would extend past this falls back to
         * `bevel`. Matches Flutter's `Paint.strokeMiterLimit` default (4.0).
         */
        float stroke_miter_limit = 4.0f;

        /**
         * @brief Gaussian blur sigma (logical pixels) applied to this
         * shape's own drawn appearance, replacing its normal sharp edge
         * with a soft one. Mirrors Flutter's `MaskFilter.blur(BlurStyle
         * .normal, sigma)` -- the `solid`/`outer`/`inner` edge-clipping
         * styles are not implemented, only the default `normal` style.
         *
         * Supported by every shape: `drawRect()`, `drawCircle()`,
         * `drawOval()`, `drawRRect()`, `drawDRRect()`, `drawPath()` (holes
         * and fill type kept), `drawLine()`, `drawArc()` and `drawPoints()`,
         * fill or stroke, whichever `style` says. Not by `drawImage()` /
         * `drawTintedImage()`, and undefined if `shader` is also set on the
         * same `Paint`. Text has `TextStyle::shadows`. Implemented by
         * capturing the shape into a padded offscreen texture and running
         * the existing Gaussian blur pass over it (the same mechanism
         * `BoxShadow` rendering already uses) -- costs one offscreen
         * capture-and-blur pass per blurred draw call.
         */
        std::optional<float> mask_blur_sigma;

        /**
         * @brief Filters a layer before it is composited (Flutter's
         * `Paint.imageFilter`). Honoured by `Canvas::saveLayer()`: what is
         * drawn until `restore()` is rendered into an offscreen texture of
         * the layer's bounds, the filter runs over it, and the result is
         * drawn at the bounds with this paint's alpha. Ignored by shapes.
         *
         * @code
         * Paint layer;
         * layer.image_filter = ImageFilter::shader(scanlines);
         * canvas.saveLayer(bounds, layer);
         * // ...draw...
         * canvas.restore();
         * @endcode
         */
        std::optional<ImageFilter> image_filter;

        // ------------------------------------------------------------------
        // Named constructors
        // ------------------------------------------------------------------

        static Paint filled(Color color) noexcept
        {
            Paint p;
            p.color = color;
            p.style = PaintStyle::fill;
            return p;
        }

        static Paint stroked(Color color, float width = 1.0f) noexcept
        {
            Paint p;
            p.color        = color;
            p.style        = PaintStyle::stroke;
            p.stroke_width = width;
            return p;
        }

        bool operator==(const Paint&) const noexcept = default;
    };

} // namespace systems::leal::campello_widgets
