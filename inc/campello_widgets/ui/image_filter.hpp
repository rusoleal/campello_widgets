#pragma once

#include <campello_widgets/ui/color.hpp>

#include <memory>

namespace systems::leal::campello_widgets
{
    class FragmentShader;

    /** @brief Which effect an ImageFilter describes. */
    enum class ImageFilterKind
    {
        gaussianBlur,
        liquidGlass,
        shader,   ///< a FragmentShader over the layer (input 0)
        compose,  ///< `inner`, then `outer` over its result
        bloom,    ///< the layer's bright parts, blurred, added back
    };

    /**
     * @brief Describes a per-pixel image filter applied to a compositing layer.
     *
     * A single struct rather than a `std::variant` deliberately: a backend
     * that doesn't implement `liquidGlass` yet can still do something
     * reasonable by just reading `sigma_x`/`sigma_y` and blurring, since
     * those fields mean the same thing for both kinds (the frosted base
     * layer liquid glass refracts). A variant would force every backend to
     * explicitly handle (or reject) the new alternative before it compiles.
     *
     * @code
     * ImageFilter::blur(8.0f)                          // uniform 8px Gaussian blur
     * ImageFilter::blur(12.0f, 6.0f)                    // anisotropic blur
     * ImageFilter::liquidGlass(16.0f)                   // rounded-rect glass, corner radius 16px
     * ImageFilter::shader(scanlines)                    // an app's fragment program
     * ImageFilter::compose(ImageFilter::shader(crt), ImageFilter::blur(2.0f))  // blur, then crt
     * ImageFilter::bloom(0.6f, 12.0f, 1.0f)            // glow above 60% brightness, 12 logical px
     * @endcode
     *
     * `shader`, `compose` and `bloom` filter a layer (`Paint::image_filter` on
     * `saveLayer()`, the `ImageFiltered` widget); BackdropFilter blurs and
     * makes glass only. A backend without fragment programs draws the
     * layer unfiltered and says so once.
     */
    struct ImageFilter
    {
        ImageFilterKind kind = ImageFilterKind::gaussianBlur;

        float sigma_x = 4.0f;  ///< Horizontal blur radius (Gaussian sigma, pixels).
        float sigma_y = 4.0f;  ///< Vertical   blur radius (Gaussian sigma, pixels).

        // --- liquidGlass-only parameters -----------------------------------
        // Ignored by gaussianBlur, and by any backend that hasn't implemented
        // liquidGlass yet (which just blurs with sigma_x/sigma_y above — a
        // reasonable frosted-glass fallback, not a broken one).

        /// Corner radius (pixels) of the rounded-rect the effect is shaped
        /// to. Clamped to min(width, height)/2 at render time, so this same
        /// field covers a sharp rect (0), a rounded card, a capsule/pill,
        /// and a circle — no separate shape enum needed.
        float corner_radius = 16.0f;

        /// Straight-alpha tint blended over the (blurred, saturated)
        /// backdrop — the "tinted overlay" ingredient of the effect.
        Color tint = Color::fromRGBA(1.0f, 1.0f, 1.0f, 0.14f);

        /// Max UV offset (pixels) applied to the backdrop sample right at
        /// the shape's rim, tapering to 0 toward the interior — this is
        /// what makes the edge visually bend/refract the content behind it.
        float refraction_strength = 10.0f;

        /// Intensity ([0, 1]) of the specular rim highlight.
        float specular_intensity = 0.5f;

        // --- bloom ---------------------------------------------------------

        /// bloom: brightness (0-1, the brightest channel) above which a pixel
        /// glows, with a soft knee; 0 makes everything glow.
        float threshold = 0.6f;
        /// bloom: how much of the glow is added (0 is none).
        float intensity = 1.0f;
        /// bloom: the glow's Gaussian sigma, in the layer's *logical*
        /// pixels (so it looks the same at any pixel ratio or zoom).
        float glow_sigma = 12.0f;

        // --- shader / compose ----------------------------------------------

        /// shader: the program instance, its uniforms read when drawn.
        std::shared_ptr<FragmentShader> fragment_shader;
        /// compose: applied first (`inner`), then over its result (`outer`).
        std::shared_ptr<const ImageFilter> inner;
        std::shared_ptr<const ImageFilter> outer;

        /** Construct an isotropic Gaussian blur with the given sigma. */
        static ImageFilter blur(float sigma) noexcept
        {
            ImageFilter f{};
            f.kind    = ImageFilterKind::gaussianBlur;
            f.sigma_x = sigma;
            f.sigma_y = sigma;
            return f;
        }

        /** Construct an anisotropic Gaussian blur with separate per-axis sigmas. */
        static ImageFilter blur(float sigma_x, float sigma_y) noexcept
        {
            ImageFilter f{};
            f.kind    = ImageFilterKind::gaussianBlur;
            f.sigma_x = sigma_x;
            f.sigma_y = sigma_y;
            return f;
        }

        /**
         * @brief Construct a Liquid Glass filter shaped to a rounded rect.
         *
         * @param corner_radius        Pixels; see the field's doc comment.
         * @param tint                 Straight-alpha overlay color.
         * @param blur_sigma           Pre-refraction backdrop blur (Gaussian sigma, pixels).
         * @param refraction_strength  Max rim UV offset, pixels.
         * @param specular_intensity   Rim highlight intensity, [0, 1].
         */
        static ImageFilter liquidGlass(
            float corner_radius,
            Color tint                = Color::fromRGBA(1.0f, 1.0f, 1.0f, 0.14f),
            float blur_sigma          = 16.0f,
            float refraction_strength = 18.0f,
            float specular_intensity  = 1.0f) noexcept
        {
            ImageFilter f{};
            f.kind                = ImageFilterKind::liquidGlass;
            f.sigma_x             = blur_sigma;
            f.sigma_y             = blur_sigma;
            f.corner_radius       = corner_radius;
            f.tint                = tint;
            f.refraction_strength = refraction_strength;
            f.specular_intensity  = specular_intensity;
            return f;
        }

        /**
         * @brief Runs `shader` over the layer: the layer is its input 0,
         * `f.position` is in the layer's logical pixels, and the result
         * replaces the layer (premultiplied).
         */
        static ImageFilter shader(std::shared_ptr<FragmentShader> shader)
        {
            ImageFilter f{};
            f.kind            = ImageFilterKind::shader;
            f.fragment_shader = std::move(shader);
            return f;
        }

        /**
         * @brief Bloom: the parts brighter than `threshold` are blurred by
         * `sigma` (logical pixels) and added back `intensity` times; the
         * glow may spill onto transparent pixels inside the layer.
         * Built into campello_widgets (a fragment program); a backend
         * without fragment programs draws the layer unfiltered.
         */
        static ImageFilter bloom(float threshold, float sigma, float intensity = 1.0f) noexcept
        {
            ImageFilter f{};
            f.kind       = ImageFilterKind::bloom;
            f.threshold  = threshold;
            f.glow_sigma = sigma;
            f.intensity  = intensity;
            return f;
        }

        /** @brief `inner` first, then `outer` over its result (Flutter's `ImageFilter.compose`). */
        static ImageFilter compose(const ImageFilter& outer, const ImageFilter& inner)
        {
            ImageFilter f{};
            f.kind  = ImageFilterKind::compose;
            f.outer = std::make_shared<const ImageFilter>(outer);
            f.inner = std::make_shared<const ImageFilter>(inner);
            return f;
        }

        /// Compares fields; shaders and composed filters by identity (a
        /// shader whose uniforms changed is still equal).
        bool operator==(const ImageFilter&) const noexcept = default;
        bool operator!=(const ImageFilter&) const noexcept = default;
    };

} // namespace systems::leal::campello_widgets
