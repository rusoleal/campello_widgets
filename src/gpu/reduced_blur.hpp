#pragma once

// A Gaussian blur at reduced resolution, shared by the draw backends'
// blurTexture() (OFFSCREEN_PREPASS_PROPOSAL.md step 5).
//
// A wide Gaussian has no detail a smaller texture loses, so (as Skia and
// Impeller do) the source is halved, each halving through a small low-pass,
// until the sigma left is at most kMaxSigmaPerLevel texels; the separable
// blur runs at that size, where its passes touch 4-256x fewer texels with
// fewer taps each. The variance the halvings add is taken off the blur, so
// the result matches a full-size blur closely (within a few levels of 255
// at a glow's edge). Without BlurOptions::any_size the result is scaled back
// up to the source's size.

#include <campello_gpu/texture.hpp>
#include <campello_widgets/ui/draw_backend.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

namespace systems::leal::campello_widgets::detail
{
    struct BlurLevels
    {
        static constexpr int   kMaxLevels        = 4;
        static constexpr float kMaxSigmaPerLevel = 2.0f;  // texels of the level it runs at
        static constexpr float kDownSigma        = 0.5f;  // each halving's low-pass, in its source's texels

        int   levels  = 0;     // halvings before the blur
        float sigma_x = 0.0f;  // the blur left, in texels of the last level
        float sigma_y = 0.0f;
    };

    inline uint32_t blurLevelSize(uint32_t size, int level)
    {
        return std::max<uint32_t>(size >> level, 1u);
    }

    inline BlurLevels planBlurLevels(uint32_t width, uint32_t height, float sigma_x, float sigma_y)
    {
        BlurLevels plan;
        const float sigma = std::max(sigma_x, sigma_y);
        while (plan.levels < BlurLevels::kMaxLevels &&
               sigma / static_cast<float>(1 << plan.levels) > BlurLevels::kMaxSigmaPerLevel &&
               (width >> (plan.levels + 1)) >= 4 && (height >> (plan.levels + 1)) >= 4)
            ++plan.levels;

        // Each halving blurs by its low-pass plus the 2:1 average of its
        // bilinear sample (variance 1/4 texel squared), in texels of the
        // level it reads, which are 2^(level-1) source texels.
        float spent = 0.0f;
        for (int level = 1; level <= plan.levels; ++level)
        {
            const float texel = static_cast<float>(1 << (level - 1));
            spent += (BlurLevels::kDownSigma * BlurLevels::kDownSigma + 0.25f) * texel * texel;
        }
        const float scale = static_cast<float>(1 << plan.levels);
        plan.sigma_x = std::sqrt(std::max(sigma_x * sigma_x - spent, 0.0f)) / scale;
        plan.sigma_y = std::sqrt(std::max(sigma_y * sigma_y - spent, 0.0f)) / scale;
        return plan;
    }

    // `make(w, h, result)`: a render target; `result` is true for the
    // texture returned (dedicated when options.keep, so a cache can hold it).
    // `pass(src, dst, sigma, horizontal)`: one separable blur pass, src to
    // dst (any size: it samples src over its whole area).
    // `upscale(src, dst)`: src drawn over the whole of dst, filtered.
    template <typename Make, typename Pass, typename Upscale>
    std::shared_ptr<campello_gpu::Texture> reducedBlur(
        const std::shared_ptr<campello_gpu::Texture>& source,
        float sigma_x, float sigma_y, const BlurOptions& options,
        Make&& make, Pass&& pass, Upscale&& upscale)
    {
        if (!source) return nullptr;
        const uint32_t tw = static_cast<uint32_t>(source->getWidth());
        const uint32_t th = static_cast<uint32_t>(source->getHeight());
        const BlurLevels plan = planBlurLevels(tw, th, sigma_x, sigma_y);

        std::shared_ptr<campello_gpu::Texture> cur = source;
        for (int level = 1; level <= plan.levels; ++level)
        {
            const uint32_t w = blurLevelSize(tw, level);
            const uint32_t h = blurLevelSize(th, level);
            auto half_w = make(w, static_cast<uint32_t>(cur->getHeight()), false);
            auto half   = make(w, h, false);
            if (!half_w || !half) return nullptr;
            pass(cur,    half_w, BlurLevels::kDownSigma, true);
            pass(half_w, half,   BlurLevels::kDownSigma, false);
            cur = half;
        }

        const uint32_t bw = static_cast<uint32_t>(cur->getWidth());
        const uint32_t bh = static_cast<uint32_t>(cur->getHeight());
        const bool last = plan.levels == 0 || options.any_size;
        auto blur_h = make(bw, bh, false);
        auto blur_v = make(bw, bh, last);
        if (!blur_h || !blur_v) return nullptr;
        pass(cur,    blur_h, plan.sigma_x, true);
        pass(blur_h, blur_v, plan.sigma_y, false);
        if (last) return blur_v;

        auto out = make(tw, th, true);
        if (!out) return nullptr;
        upscale(blur_v, out);
        return out;
    }
}
