#pragma once

// Blend states for BlendMode, shared by the GPU backends (Metal, Vulkan,
// D3D12): premultiplied alpha, `Cr = Cs*Fs + Cd*Fd` for colour and alpha.
// LAYER_BLENDING_PROPOSAL.md.

#include <campello_widgets/ui/paint.hpp>
#include <campello_gpu/device.hpp>
#include <campello_gpu/render_pipeline.hpp>
#include <campello_gpu/descriptors/render_pipeline_descriptor.hpp>

#include <map>
#include <memory>
#include <optional>

namespace systems::leal::campello_widgets::gpu
{
    namespace GPU = ::systems::leal::campello_gpu;

    /// The same (src, dst) factors for colour and alpha: Porter-Duff on
    /// premultiplied colour, alpha being one more channel.
    inline GPU::BlendState porterDuffBlend(GPU::BlendFactor src, GPU::BlendFactor dst)
    {
        GPU::BlendState bs{};
        bs.color = {src, dst, GPU::BlendOperation::add};
        bs.alpha = {src, dst, GPU::BlendOperation::add};
        return bs;
    }

    /// The blend state drawing with `mode` needs; none for a mode no fixed
    /// blend state can express (blendsWithDestination()).
    inline std::optional<GPU::BlendState> blendStateForBlendMode(BlendMode mode)
    {
        using BF = GPU::BlendFactor;
        switch (mode)
        {
        case BlendMode::srcOver: return porterDuffBlend(BF::one, BF::oneMinusSrcAlpha);
        case BlendMode::modulate:
        {
            GPU::BlendState bs{};
            bs.color = {BF::dstColor, BF::zero, GPU::BlendOperation::add};
            bs.alpha = {BF::dstAlpha, BF::zero, GPU::BlendOperation::add};
            return bs;
        }
        case BlendMode::plus: return porterDuffBlend(BF::one, BF::one);
        // s + d - s*d, per channel (alpha too): one, oneMinusSrc.
        case BlendMode::screen:
        {
            GPU::BlendState bs{};
            bs.color = {BF::one, BF::oneMinusSrcColor, GPU::BlendOperation::add};
            bs.alpha = {BF::one, BF::oneMinusSrcAlpha, GPU::BlendOperation::add};
            return bs;
        }
        // Porter-Duff (https://www.w3.org/TR/compositing-1/#porterduffcompositingoperators).
        case BlendMode::clear: return porterDuffBlend(BF::zero, BF::zero);
        case BlendMode::src: return porterDuffBlend(BF::one, BF::zero);
        case BlendMode::dst: return porterDuffBlend(BF::zero, BF::one);
        case BlendMode::dstOver: return porterDuffBlend(BF::oneMinusDstAlpha, BF::one);
        case BlendMode::srcIn: return porterDuffBlend(BF::dstAlpha, BF::zero);
        case BlendMode::dstIn: return porterDuffBlend(BF::zero, BF::srcAlpha);
        case BlendMode::srcOut: return porterDuffBlend(BF::oneMinusDstAlpha, BF::zero);
        case BlendMode::dstOut: return porterDuffBlend(BF::zero, BF::oneMinusSrcAlpha);
        case BlendMode::srcATop: return porterDuffBlend(BF::dstAlpha, BF::oneMinusSrcAlpha);
        case BlendMode::dstATop: return porterDuffBlend(BF::oneMinusDstAlpha, BF::srcAlpha);
        case BlendMode::xorMode: return porterDuffBlend(BF::oneMinusDstAlpha, BF::oneMinusSrcAlpha);
        default: break;  // read what's under them: not a blend state
        }
        return std::nullopt;
    }

    /// `base` (a srcOver pipeline) drawing with `mode` instead: `pipeline`
    /// itself for srcOver, else made from `desc` on first use and kept in
    /// `cache` (most apps never use a mode, and pay nothing for it).
    inline std::shared_ptr<GPU::RenderPipeline> pipelineForBlend(
        GPU::Device& device, const std::shared_ptr<GPU::RenderPipeline>& pipeline,
        GPU::RenderPipelineDescriptor desc, BlendMode mode,
        std::map<BlendMode, std::shared_ptr<GPU::RenderPipeline>>& cache)
    {
        if (mode == BlendMode::srcOver || !desc.fragment || desc.fragment->targets.empty())
            return pipeline;
        if (auto it = cache.find(mode); it != cache.end())
            return it->second ? it->second : pipeline;
        auto bs = blendStateForBlendMode(mode);
        std::shared_ptr<GPU::RenderPipeline> made;
        if (bs)
        {
            desc.fragment->targets[0].blend = *bs;
            made = device.createRenderPipeline(desc);
        }
        cache[mode] = made;  // a failure is remembered too: srcOver from then on
        return made ? made : pipeline;
    }
}
