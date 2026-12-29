#pragma once

#include <memory>
#include <vector>
#include <campello_widgets/ui/draw_command.hpp>
#include <campello_widgets/ui/rect.hpp>
#include <campello_widgets/ui/size.hpp>
#include <campello_widgets/ui/text_span.hpp>
#include <campello_widgets/ui/fragment_program.hpp>
#include <campello_widgets/ui/image_filter.hpp>
#include <campello_widgets/ui/shader.hpp>
#include <campello_gpu/constants/pixel_format.hpp>

namespace systems::leal::campello_gpu
{
    class RenderPassEncoder;
    class CommandEncoder;
    class Device;
    class Texture;
    class BindGroup;
}

namespace systems::leal::campello_widgets
{

    /**
     * @brief Interface for platform-specific GPU primitive drawing.
     *
     * IDrawBackend receives high-level draw commands from the Renderer and
     * translates them into campello_gpu pipeline calls. Each platform
     * (macOS/Metal, Windows/DX12, Android/Vulkan) provides its own
     * implementation with precompiled shader pipelines.
     *
     * Register an implementation with `Renderer::setDrawBackend()`.
     * Until a backend is registered the draw list is accumulated but
     * not executed on the GPU.
     *
     * Implementations must be thread-compatible with the render thread.
     */
    /// One area of a blurRegions() pass.
    struct BlurRegion
    {
        Rect  dst;    ///< Pixels of the destination texture.
        Rect  src;    ///< The area it reads, normalised to the source (0..1).
        float sigma;  ///< Gaussian sigma, in texels of the source.
    };

    /// How IDrawBackend::blurTexture() may return its result.
    struct BlurOptions
    {
        /// The result may be smaller than the source: the caller draws it
        /// stretched over the source's whole area, filtered (a shadow or a
        /// glow). Saves scaling a reduced-resolution blur back up.
        bool any_size = false;
        /// The result is kept past this frame (an identity-replay cache):
        /// it gets a dedicated texture, not one from the per-frame pool.
        bool keep = false;
    };

    class IDrawBackend
    {
    public:
        virtual ~IDrawBackend() = default;

        /**
         * @brief Set the viewport dimensions for the current frame.
         *
         * Must be called exactly once per real frame, before renderFrame().
         * Besides recording (w, h), this advances per-frame bookkeeping
         * (uniform-buffer pool generations, the text-texture-cache eviction
         * counter, the scissor-redundancy cache) — calling it more than once
         * within a single still-being-encoded frame wraps that bookkeeping
         * around and can make an in-flight draw's pooled uniform buffer get
         * overwritten by a later draw before the GPU ever reads it. Code
         * that needs to temporarily point coordinate transforms at a
         * differently-sized offscreen target mid-frame (e.g. ClipRRect/
         * ShaderMask's offscreen composites) must use setViewportSize()
         * instead, which only updates the transform-facing (w, h).
         */
        virtual void setViewport(float /*w*/, float /*h*/) noexcept {}

        /**
         * @brief Updates only the (w, h) used for NDC/scissor conversion,
         * without the once-per-frame bookkeeping setViewport() performs.
         *
         * Safe to call multiple times within a single frame — e.g. to
         * temporarily target a smaller offscreen texture during a
         * ClipRRect/ClipOval/ShaderMask composite, then restore the
         * frame's real viewport size afterward.
         */
        virtual void setViewportSize(float /*w*/, float /*h*/) noexcept {}

        /**
         * @brief Set the device pixel ratio for the current frame.
         *
         * Called from Renderer::rasterFrame() (the raster phase) with the
         * DPR value frozen into that frame's FramePackage — backends that
         * cache rasterized content keyed partly by physical-pixel size
         * (e.g. a glyph/text-texture cache) must treat this as exclusively
         * raster-phase state, not read it from elsewhere.
         */
        virtual void setDevicePixelRatio(float /*dpr*/) noexcept {}

        /**
         * @brief Called at the start of each flushDrawList() invocation.
         *
         * Each call to flushDrawList() follows a beginRenderPass(), which
         * resets GPU dynamic state (viewport, scissor). Implementations that
         * cache GPU state (e.g. scissor rect) must invalidate their cache here
         * so that the first draw command after beginRenderPass always re-emits
         * the necessary GPU state.
         */
        virtual void onBeginFlush() noexcept {}

        /**
         * @brief Draw a filled or stroked rectangle.
         *
         * @param cmd       The draw rect command (rect + paint).
         * @param transform Effective transform matrix at the time of the command.
         * @param clip      Effective clip rectangle at the time of the command.
         * @param encoder   Active render pass encoder for this frame.
         */
        virtual void drawRect(
            const DrawRectCmd&               cmd,
            const Matrix4&                   transform,
            const Rect&                      clip,
            campello_gpu::RenderPassEncoder& encoder) = 0;

        /**
         * @brief Rasterizes `span` to a new GPU texture using the platform's
         * native text system (GDI/CoreText/FreeType+HarfBuzz).
         *
         * No caching — callers that want caching do it themselves (see
         * Renderer::text_texture_cache_, the sole caller of this method).
         * Returns nullptr on failure (`out_width`/`out_height` are then
         * unspecified).
         *
         * @param span      Text content + style to rasterize.
         * @param dpr       Device pixel ratio — rasterize at physical
         *                  resolution, matching what drawTextTexture()'s
         *                  `transform` will project the quad through.
         * @param out_width  Rasterized texture width, in pixels.
         * @param out_height Rasterized texture height, in pixels.
         */
        virtual std::shared_ptr<campello_gpu::Texture> rasterizeText(
            const TextSpan& /*span*/, float /*dpr*/,
            uint32_t& /*out_width*/, uint32_t& /*out_height*/) { return nullptr; }

        /**
         * @brief Draws a previously-rasterized text texture (from
         * rasterizeText()) as a quad at `origin`.
         *
         * @param texture           The rasterized glyph-bitmap texture.
         * @param cached_bind_group A bind group this same `texture` was
         *                          already drawn with, if any (nullptr on a
         *                          cache miss — the implementation builds
         *                          one). Passing the previous call's return
         *                          value back in on every subsequent draw
         *                          of the same texture skips rebuilding it.
         * @param width             Texture width, in pixels (from
         *                          rasterizeText()'s `out_width`).
         * @param height            Texture height, in pixels.
         * @param origin            Top-left of the text quad, in the
         *                          current transform's coordinate space.
         * @param transform         Effective transform matrix.
         * @param clip              Effective clip rectangle.
         * @param encoder           Active render pass encoder.
         * @return The bind group actually used — either `cached_bind_group`
         *         passed straight through, or a freshly built one. Callers
         *         that want to skip rebuilding next time should store this
         *         and pass it back in as `cached_bind_group`.
         *
         * `quad_scale` stretches the quad (1 normally): the Renderer passes
         * more than 1 only when it capped the raster size of scaled text.
         *
         * `brightness` (1 normally) multiplies the colour, not the alpha:
         * text whose colour is above white (channels over 1, kept by float
         * targets) is rasterized at colour / brightness, since glyph
         * textures are 8-bit, and brought back up here.
         */
        virtual std::shared_ptr<campello_gpu::BindGroup> drawTextTexture(
            std::shared_ptr<campello_gpu::Texture>   /*texture*/,
            std::shared_ptr<campello_gpu::BindGroup> /*cached_bind_group*/,
            uint32_t /*width*/, uint32_t /*height*/,
            const Offset&                     /*origin*/,
            const Matrix4&                    /*transform*/,
            const Rect&                       /*clip*/,
            campello_gpu::RenderPassEncoder&  /*encoder*/,
            float                             /*quad_scale*/ = 1.0f,
            float                             /*brightness*/ = 1.0f) { return nullptr; }

        /**
         * @brief Draw a GPU texture into a destination rectangle.
         *
         * @param cmd       The draw image command (texture + src/dst rects).
         * @param transform Effective transform matrix.
         * @param clip      Effective clip rectangle.
         * @param encoder   Active render pass encoder.
         */
        virtual void drawImage(
            const DrawImageCmd&              cmd,
            const Matrix4&                   transform,
            const Rect&                      clip,
            campello_gpu::RenderPassEncoder& encoder) = 0;

        /**
         * @brief Draw a template texture recolored to an arbitrary tint —
         * see `DrawTintedImageCmd`'s doc comment. Default: no-op (a
         * backend without icon support renders nothing rather than an
         * untinted/wrong-colored texture).
         */
        virtual void drawTintedImage(
            const DrawTintedImageCmd&        cmd,
            const Matrix4&                   transform,
            const Rect&                      clip,
            campello_gpu::RenderPassEncoder& encoder) { (void)cmd; (void)transform; (void)clip; (void)encoder; }

        /** @brief Draw a circle (fill or stroke). Default: no-op. */
        virtual void drawCircle(
            const DrawCircleCmd&             cmd,
            const Matrix4&                   transform,
            const Rect&                      clip,
            campello_gpu::RenderPassEncoder& encoder) { (void)cmd; (void)transform; (void)clip; (void)encoder; }

        /** @brief Draw an oval filling rect (fill or stroke). Default: no-op. */
        virtual void drawOval(
            const DrawOvalCmd&               cmd,
            const Matrix4&                   transform,
            const Rect&                      clip,
            campello_gpu::RenderPassEncoder& encoder) { (void)cmd; (void)transform; (void)clip; (void)encoder; }

        /** @brief Draw a rounded rectangle (fill or stroke). Default: no-op. */
        virtual void drawRRect(
            const DrawRRectCmd&              cmd,
            const Matrix4&                   transform,
            const Rect&                      clip,
            campello_gpu::RenderPassEncoder& encoder) { (void)cmd; (void)transform; (void)clip; (void)encoder; }

        /** @brief Draw a line segment. Default: no-op. */
        virtual void drawLine(
            const DrawLineCmd&               cmd,
            const Matrix4&                   transform,
            const Rect&                      clip,
            campello_gpu::RenderPassEncoder& encoder) { (void)cmd; (void)transform; (void)clip; (void)encoder; }

        /** @brief Draw an arc (pie wedge or open arc segment). Default: no-op. */
        virtual void drawArc(
            const DrawArcCmd&                cmd,
            const Matrix4&                   transform,
            const Rect&                      clip,
            campello_gpu::RenderPassEncoder& encoder) { (void)cmd; (void)transform; (void)clip; (void)encoder; }

        /** @brief Draw a custom path (filled or stroked). Default: no-op. */
        virtual void drawPath(
            const DrawPathCmd&               cmd,
            const Matrix4&                   transform,
            const Rect&                      clip,
            campello_gpu::RenderPassEncoder& encoder) { (void)cmd; (void)transform; (void)clip; (void)encoder; }

        /** @brief Draw points / lines / polygon according to PointMode. Default: no-op. */
        virtual void drawPoints(
            const DrawPointsCmd&             cmd,
            const Matrix4&                   transform,
            const Rect&                      clip,
            campello_gpu::RenderPassEncoder& encoder) { (void)cmd; (void)transform; (void)clip; (void)encoder; }

        /** @brief Draw an arbitrary triangle mesh (already-blended per-vertex colors). Default: no-op. */
        virtual void drawVertices(
            const DrawVerticesCmd&           cmd,
            const Matrix4&                   transform,
            const Rect&                      clip,
            campello_gpu::RenderPassEncoder& encoder) { (void)cmd; (void)transform; (void)clip; (void)encoder; }

        /**
         * @brief Renders a multi-contour path fill respecting `fill_type`'s
         * winding rule (`Path::FillType::winding`/`::evenOdd`) via a
         * stencil-then-cover technique, into a fresh premultiplied-alpha
         * color texture the caller composites like any other offscreen
         * result (see `Renderer::applyPathFillWinding()`). Single-contour
         * fills don't go through this -- see that method's doc comment.
         *
         * @param triangles Ear-clipped triangles (3 consecutive points each)
         *                  from every contour, concatenated -- see
         *                  `triangulateContour()`. Already shifted/scaled
         *                  into the *returned texture's own* local pixel
         *                  space (i.e. the caller has already subtracted
         *                  the fill's bounds origin and applied the device
         *                  pixel ratio) -- the backend doesn't need
         *                  `transform`/`dpr`/`bounds` itself.
         * @param fill_type Which winding rule to apply.
         * @param color     The fill's straight-alpha paint color.
         * @param width     Texture width in physical pixels.
         * @param height    Texture height in physical pixels.
         *
         * Default: returns `nullptr` (backend doesn't support it yet) --
         * the caller must fall back to the plain concatenated-fill behavior
         * on a null return, same as every other optional-capability
         * `nullptr`/no-op default in this interface.
         */
        virtual std::shared_ptr<campello_gpu::Texture> renderPathFillWinding(
            const std::vector<Offset>& triangles,
            Path::FillType              fill_type,
            const Color&                color,
            uint32_t                    width,
            uint32_t                    height,
            campello_gpu::CommandEncoder& encoder)
        {
            (void)triangles; (void)fill_type; (void)color; (void)width; (void)height; (void)encoder;
            return nullptr;
        }

        /**
         * @brief Measures the bounding size of a text span using real font metrics.
         *
         * Called during the layout pass (no encoder available). The default
         * implementation returns Size::zero(); platform backends should override
         * this to query the native font system.
         */
        virtual Size measureText(const TextSpan& span) const
        {
            const float char_width  = span.style.font_size * 0.6f;
            const float line_height = span.style.font_size * 1.2f;
            return Size{ char_width * static_cast<float>(span.text.size()), line_height };
        }

        /**
         * @brief Measures the tight glyph-ink vertical bounds of a text
         * span, relative to the top-left of `measureText()`'s typographic
         * box.
         *
         * `y` is the offset from the typographic box's top down to the
         * ink's top; `height` is the ink's own tight height. Only used by
         * `RenderText` when `TextStyle::tight_vertical_bounds` is set — see
         * that field's doc comment for why. The default implementation
         * returns the full typographic box unchanged (`y=0`, `height` =
         * `measureText()`'s height) — i.e. no tightening — so backends
         * without a native tight-bounds query (anything but Metal, for
         * now) degrade gracefully to the untightened box instead of
         * miscomputing an offset from a guess.
         */
        virtual Rect measureTextInkBounds(const TextSpan& span) const
        {
            const Size s = measureText(span);
            return Rect{0.0f, 0.0f, s.width, s.height};
        }

        // ------------------------------------------------------------------
        // Offscreen / compositing support (BackdropFilter, ShaderMask)
        // ------------------------------------------------------------------

        /**
         * @brief Returns the pixel format used for offscreen render targets.
         *
         * The Renderer calls this when it needs to allocate backdrop/child
         * textures whose format must match the swapchain.
         */
        virtual campello_gpu::PixelFormat offscreenPixelFormat() const noexcept
        {
            return campello_gpu::PixelFormat::bgra8unorm;
        }

        /**
         * @brief Allocates (or reuses) an RGBA offscreen texture of the given size.
         *
         * The returned texture is suitable as a render-pass color attachment and
         * as a sampled texture binding.  Returns nullptr if allocation fails.
         */
        virtual std::shared_ptr<campello_gpu::Texture> createOffscreenTexture(
            uint32_t /*width*/, uint32_t /*height*/) { return nullptr; }

        /**
         * @brief Allocates an offscreen texture that will NOT be reused by
         * this backend's own internal pool, for callers that intend to keep
         * the returned texture referenced (and its content relied upon)
         * across many future frames.
         *
         * `createOffscreenTexture()` may hand back a texture from a
         * size-keyed rotating pool — safe for a one-off composite that gets
         * fully re-recorded every frame it's used (the pool's own
         * `kGenerations`-deep ring guarantees the GPU is done reading a
         * slot's *previous* content before it's handed out again a few
         * frames later), but NOT safe for `Renderer::applyClipShape()` /
         * `applyShaderMask()` / `applyBoxShadow()`'s replay-cache path
         * (`clip_shape_gpu_cache_` etc.): those stash the returned texture
         * in a map keyed by the paint tree's `OffsetLayer` identity and
         * keep reading it on every subsequent identity-replay, for as long
         * as ~120 frames (or until that `OffsetLayer` is destroyed) — far
         * longer than the pool's own rotation window. If the pool hands
         * that same physical texture to an unrelated composite in the
         * meantime (exactly what happens scrolling a virtualized
         * `GridView`/`ListView`, which mounts/unmounts many same-sized
         * clipped cells), the pool has no way to know a long-lived cache
         * entry still depends on that texture's content — the unrelated
         * composite silently overwrites it, and the next identity-replay
         * of the *original* region shows the *other* cell's content. This
         * variant defaults to `createOffscreenTexture()` (correct for
         * backends, like Vulkan, that don't pool at all — see
         * `VulkanDrawBackend::createOffscreenTexture()`'s always-fresh
         * `device_->createTexture()`), and is overridden by pooled
         * backends to allocate a genuinely dedicated texture instead.
         */
        virtual std::shared_ptr<campello_gpu::Texture> createDedicatedOffscreenTexture(
            uint32_t width, uint32_t height)
        {
            return createOffscreenTexture(width, height);
        }

        /**
         * @brief The campello_gpu device this backend draws with, or nullptr
         * for a backend that has none.
         *
         * For render objects that hand the GPU work the backend doesn't
         * wrap, e.g. `RenderVideoPlayer` copying a decoder's frames into its
         * texture with `Device::copyExternalImageToTexture()`.
         */
        virtual std::shared_ptr<campello_gpu::Device> gpuDevice() const noexcept { return nullptr; }

        /**
         * @brief Begins a render pass that targets `tex`.
         *
         * By default the pass clears the texture to transparent black — the
         * right behavior for a one-shot composite (ClipRRect/ShaderMask/
         * BackdropFilter) that's fully re-painted every time it records.
         * Pass `preserve_content = true` to load the texture's existing
         * contents instead of clearing them, for a caller that accumulates
         * drawing into a persistent texture incrementally across many
         * separate passes (e.g. a freehand-drawing surface appending one
         * new stroke segment at a time) rather than repainting the whole
         * thing from scratch each time.
         *
         * The caller ends the returned encoder when all child commands have
         * been flushed.
         */
        virtual std::shared_ptr<campello_gpu::RenderPassEncoder> beginOffscreenPass(
            std::shared_ptr<campello_gpu::Texture> /*tex*/,
            campello_gpu::CommandEncoder&          /*encoder*/,
            bool                                    /*preserve_content*/ = false) { return nullptr; }

        /**
         * @brief Applies a separable Gaussian blur to `source` and returns the result.
         *
         * A wide blur runs at reduced resolution (src/gpu/reduced_blur.hpp):
         * the source is halved until the sigma left is small, blurred there,
         * and (without `options.any_size`) scaled back up. The result is
         * good for the frame it was made in, unless `options.keep`.
         * Returns nullptr if the backend does not support blur.
         *
         * @param source    Texture to blur (must be readable as a sampled texture).
         * @param sigma_x   Horizontal blur radius (Gaussian sigma, pixels).
         * @param sigma_y   Vertical   blur radius (Gaussian sigma, pixels).
         * @param encoder   Active command encoder for recording the blur passes.
         * @param options   See BlurOptions.
         */
        virtual std::shared_ptr<campello_gpu::Texture> blurTexture(
            std::shared_ptr<campello_gpu::Texture> /*source*/,
            float /*sigma_x*/, float /*sigma_y*/,
            campello_gpu::CommandEncoder& /*encoder*/,
            const BlurOptions& /*options*/ = {}) { return nullptr; }

        /**
         * @brief One pass of a separable Gaussian blur over several areas of
         * `src` at once, each with its own sigma, into the same areas of
         * `dst` (cleared first). Taps aren't clamped to an area: what lies
         * around it is read, so areas need empty space between them.
         * Returns false (and does nothing) on a backend without it; the
         * Renderer then blurs each shape on its own.
         */
        virtual bool blurRegions(
            std::shared_ptr<campello_gpu::Texture> /*src*/,
            std::shared_ptr<campello_gpu::Texture> /*dst*/,
            const std::vector<BlurRegion>&         /*regions*/,
            bool                                   /*horizontal*/,
            campello_gpu::CommandEncoder&          /*encoder*/) { return false; }

        /**
         * @brief Draws the pre-blurred backdrop into the current render pass.
         *
         * `blurred_source` is the texture produced by `blurTexture()`.  The
         * implementation samples the region of `blurred_source` corresponding to
         * `cmd.bounds` and draws it as a full-viewport-coordinate textured quad.
         */
        virtual void drawBackdropFilter(
            const DrawBackdropFilterBeginCmd&             /*cmd*/,
            std::shared_ptr<campello_gpu::Texture>        /*blurred_source*/,
            const Matrix4&                                /*transform*/,
            const Rect&                                   /*clip*/,
            campello_gpu::RenderPassEncoder&              /*encoder*/) {}

        /**
         * @brief Composites `child_tex` with the gradient/shader mask from `cmd`.
         *
         * `child_tex` contains the children rendered to an offscreen buffer.
         * The implementation evaluates `cmd.shader` as a gradient mask, multiplies
         * it with `child_tex` according to `cmd.blend_mode`, and draws the result
         * at `cmd.bounds` in the current render pass.
         */
        virtual void drawShaderMaskComposite(
            std::shared_ptr<campello_gpu::Texture>        /*child_tex*/,
            const DrawShaderMaskBeginCmd&                 /*cmd*/,
            const Matrix4&                                /*transform*/,
            const Rect&                                   /*clip*/,
            campello_gpu::RenderPassEncoder&              /*encoder*/) {}

        /**
         * @brief Composites an offscreen layer back to the current render pass.
         *
         * `child_tex` contains the commands recorded between SaveLayerCmd and
         * SaveLayerEndCmd rendered to an offscreen buffer. The implementation
         * draws `child_tex` at `cmd.bounds`, modulated by `cmd.paint.color` and
         * respecting `cmd.paint.blend_mode` where supported.
         */
        virtual void saveLayerComposite(
            std::shared_ptr<campello_gpu::Texture>        /*child_tex*/,
            const SaveLayerCmd&                           /*cmd*/,
            const Matrix4&                                /*transform*/,
            const Rect&                                   /*clip*/,
            campello_gpu::RenderPassEncoder&              /*encoder*/) {}

        /**
         * @brief Whether this backend composites layers with the blend
         * modes that read what's under them (blendsWithDestination(),
         * ADVANCED_BLEND_MODES_PROPOSAL.md): createBackdropTexture() and
         * saveLayerBlendedComposite(). Without, the renderer composites
         * such a layer `srcOver`.
         */
        virtual bool supportsDestinationBlends() const { return false; }

        /**
         * @brief Whether saveLayerBlendedComposite() can composite `mode`
         * where it is, with no copy of what's under the layer: by reading
         * the target's pixels in the shader (framebuffer fetch: Apple GPUs)
         * or in the blending hardware (Vulkan's advanced blend operations).
         * Then it takes a null `backdrop`, and the renderer copies nothing
         * and keeps the pass.
         */
        virtual bool compositesInPlace(BlendMode /*mode*/) const { return false; }

        /**
         * @brief A texture to copy what's under a layer into, outside a
         * render pass (CommandEncoder::copyTextureToTexture()), in the
         * offscreen format; sampled by saveLayerBlendedComposite(). Pooled
         * as createOffscreenTexture(): good for this frame only.
         */
        virtual std::shared_ptr<campello_gpu::Texture> createBackdropTexture(
            uint32_t /*width*/, uint32_t /*height*/) { return nullptr; }

        /**
         * @brief Composites `child_tex` as saveLayerComposite() does, with
         * a mode that blends with what's under it: `backdrop` holds the
         * target's pixels from (`origin_x`, `origin_y`) on (target pixels),
         * covering every pixel the composite touches, and the result
         * replaces them. Where compositesInPlace(), `backdrop` is null
         * and the target's own pixels are used.
         */
        virtual void saveLayerBlendedComposite(
            std::shared_ptr<campello_gpu::Texture>        /*child_tex*/,
            std::shared_ptr<campello_gpu::Texture>        /*backdrop*/,
            float                                         /*origin_x*/,
            float                                         /*origin_y*/,
            const SaveLayerCmd&                           /*cmd*/,
            const Matrix4&                                /*transform*/,
            const Rect&                                   /*clip*/,
            campello_gpu::RenderPassEncoder&              /*encoder*/) {}

        /**
         * @brief Whether runFragmentProgram() works on this backend (and
         * the program was compiled for it). The renderer draws unfiltered,
         * and logs once, when it doesn't.
         */
        virtual bool supportsFragmentProgram(const FragmentProgram& /*program*/) const { return false; }

        /**
         * @brief Runs `shader`'s program over all of `target` (cleared
         * first), outside any render pass.
         *
         * `inputs[i]` is bound as input i where set, else the shader's own
         * image i, else transparent; `mask`, when set, is sampled at the
         * same uv and multiplies the output by its alpha (`builtins.use_mask`).
         * `builtins` are the area's logical size, origin and pixel ratio.
         *
         * @return false if nothing ran (unsupported, or the program has no
         * binary for this backend).
         */
        virtual bool runFragmentProgram(
            const FragmentShader&                                       /*shader*/,
            std::shared_ptr<campello_gpu::Texture>                      /*target*/,
            const std::vector<std::shared_ptr<campello_gpu::Texture>>&  /*inputs*/,
            std::shared_ptr<campello_gpu::Texture>                      /*mask*/,
            const FragmentBuiltins&                                     /*builtins*/,
            campello_gpu::CommandEncoder&                               /*encoder*/) { return false; }

        /**
         * @brief Composites `child_tex` through a rounded-rect/oval SDF mask.
         *
         * `child_tex` contains ClipRRect/ClipOval's children rendered to an
         * offscreen buffer. The implementation evaluates a signed-distance
         * mask (rounded rect when `is_oval` is false, ellipse when true) over
         * `bounds` and draws `child_tex * mask_alpha` at `bounds` in the
         * current render pass. `corner_radius` is in the same (logical)
         * units as `bounds` and is ignored when `is_oval` is true. `clip` is
         * the ancestor clip in effect where the ClipRRect/ClipOval was
         * encountered (e.g. a scrollable's viewport) — without applying it,
         * the composited quad ignores any ancestor clipping, so content
         * (e.g. an avatar image, a grid cell) can bleed past a scrolled
         * list's edge into whatever is painted above it.
         */
        virtual void drawClipShapeComposite(
            std::shared_ptr<campello_gpu::Texture>        /*child_tex*/,
            const Rect&                                   /*bounds*/,
            float                                          /*corner_radius*/,
            bool                                           /*is_oval*/,
            const Matrix4&                                /*transform*/,
            const Rect&                                   /*clip*/,
            campello_gpu::RenderPassEncoder&              /*encoder*/) {}
    };

} // namespace systems::leal::campello_widgets
