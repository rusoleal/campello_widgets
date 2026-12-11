# Proposal: offscreen work before the main pass (no main-pass restarts)

Status: **proposed**. Every backend (the change is in the shared `Renderer`);
the gain is on tile-based GPUs (iOS, Android).

Requested by campello_fui, whose iOS viewer plays its demo show
(`access_terminal`) at 44–48 fps on an iPad (7th generation, A10) and needs
60. Without its glows the same show runs at 60. Any app that draws blurred
shapes, shadows, layers or masks every frame pays the same cost: a card list
with shadows, a glowing HUD, a game's UI.

| # | Item | Size |
|---|------|------|
| 1 | Count main-pass restarts per frame (a `Renderer` accessor, the debug print, a test) | S |
| 2 | Prepare mask blurs, box shadows and text shadows before the main pass | M |
| 3 | The same for layers, clip shapes, shader masks, path fills and draw surfaces | M |
| 4 | Measure on the iPad and on an Android tablet; goldens unchanged | S |

---

## Today

`Renderer::rasterFrame()` begins one render pass on the frame's target and
walks the draw list with `flushDrawList()`. A command that needs an offscreen
texture (a blurred shape, a shadow, a layer, a mask) **ends the main pass**,
renders and blurs its texture in passes of its own, then calls
`restartRenderPass()`, which begins the main pass again with `LoadOp::load`
and `StoreOp::store`, and draws the texture.

Ten places do this: `applyShaderMask`, `applyClipShape`, `applyBoxShadow`,
`applyBlurredPathFill`, `applyPathFillWinding`, `applyMaskFilterBlur`,
`applySaveLayer` (twice), `compositeFragmentShaderMask` and
`applyDrawSurfaceUpdate`.

On a desktop GPU a restart is cheap. On a tile-based GPU (Apple, Mali,
Adreno, PowerVR) ending a pass writes the whole target from tile memory to
RAM, and beginning it with `load` reads it all back. The cost is the target's
size, not the blur's: making the blur smaller doesn't help.

The renderer already has the shape of the fix: when a `BackdropFilter` is
present, a backdrop pass and its blur run **before** the main pass, and the
main pass only samples the result.

The identity-replay caches (`mask_blur_gpu_cache_`, the save-layer cache)
already skip both the offscreen work and the restart on a hit, but only for
unchanged `RepaintBoundary` content. An animated glow misses every frame.

## Measurements

iPad 7th generation (A10, iOS 18.7, 2160×1620), campello_fui's demo show,
Release build:

| Build | fps |
|---|---|
| 0.37.0 | 47–48 |
| 0.37.0, show without glows | 60 |
| Metal blur textures and uniform buffers pooled (test) | 50 |
| Pooled, and the blur at reduced resolution (test) | 44–47 |

- **Time Profiler:** with pooling the main thread is ~38% busy, so the CPU
  isn't the limit.
- **Metal System Trace:** 70 render encoders per command buffer, 44 command
  buffers a second.
- **A temporary counter in `restartRenderPass()`:** 17–19 restarts per frame,
  ~17 from `applyMaskFilterBlur` (the show's glows) and ~1 from
  `applySaveLayer`.
- **Bandwidth:** the target is 2160×1620×4 bytes = 14 MB. Each restart
  stores and loads it, 28 MB, so 18 restarts are ~0.5 GB a frame. At 47 fps
  that's ~24 GB/s, about the A10's peak memory bandwidth (~25 GB/s). At
  60 fps it would be 30 GB/s, which the GPU can't reach.

So the restarts are the limit. The blur's resolution and allocations are
not: making the blur cheaper didn't move the frame rate.

## Design

**A prepare walk before each pass.** Before `rasterFrame()` begins the main
pass, a new `prepareOffscreen(draw_list, …)` walks the same draw list, with
the same transform, clip and replay-region tracking as `flushDrawList()`. For
every command that today ends the pass, it does the offscreen part:
- render the shape, layer or mask into its texture;
- blur or filter it;
- keep the result in a frame-local table keyed by the command's address in
  the draw list.

It encodes no draw on the target.

**The main pass only composites.** `flushDrawList()` looks each such command
up in the table. If it was prepared, it draws the texture with `drawImage`
(as the cache-hit paths do today) and doesn't touch the pass. A command that
wasn't prepared keeps today's path, restart included, so a case the prepare
walk doesn't cover yet still draws correctly.

**Nested lists recurse.** A layer's or mask's children are a draw list too:
their own offscreen work is prepared before the child's pass begins, the same
way. A glow inside a layer costs no restart of the layer's pass either.

**What stays the same:**
- **Caches:** the prepare walk asks the identity-replay caches first and
  stores misses as today.
- **Textures:** `createOffscreenTexture()` hands out a different texture for
  every call in a frame (per-size index, reset each generation), so prepared
  textures can't alias. They're the same textures as today, so peak memory
  doesn't grow.
- **Output:** each offscreen texture depends only on its command, never on
  the target's content, so the same draws happen in a different order.
  Images are identical and the goldens shouldn't change.
- **The backdrop pass:** it's the existing prepass. `BackdropFilter` keeps it.
- **Synchronisation:** every prepared texture is written before the pass that
  samples it, in the same command encoder, as today. Metal tracks the hazard.
  On Vulkan, D3D12 and WebGPU the barrier at the end of an offscreen pass
  already makes the texture readable; the reader just begins later.

**Culling:** the prepare walk uses the same clip as the flush, so it skips
commands the flush would skip and prepares nothing that isn't drawn.

**Counting:** `Renderer::mainPassRestarts()` returns the last frame's
count, and `DebugFlags::printRasterSubPhaseTimings` prints it. A test draws N blurred
shapes and expects 0 restarts.

## Steps

1. **The restart counter**, with a test that records today's count (expected
   to fail at 0 until step 2).
2. **Mask blur, box shadow, text shadow:** this covers campello_fui's glows
   and the common shadow case. Measure on the iPad.
3. **Layers (including image filters and bloom), clip shapes, shader masks
   (gradient and FragmentShader), blurred and winding path fills, draw
   surfaces.** The restart path stays as the fallback for anything left.
4. **Check:** the GPU goldens on every backend unchanged; the iPad and an
   Android tablet (Vulkan) measured; a desktop check that nothing got slower.

## Not in this proposal

- **The test changes that led here:** pooling Metal's blur textures and
  uniform buffers (+2–3 fps on the iPad) is worth doing on its own,
  separately. The reduced-resolution blur didn't help while the restarts
  bound the frame; measure it again after this change. Its images differed
  from today's by at most 12/255, at glow edges.
- **Batching several glows into one blur**, or blurring at one level for a
  whole layer: more gain is possible, but the output changes. Revisit after
  measuring.
