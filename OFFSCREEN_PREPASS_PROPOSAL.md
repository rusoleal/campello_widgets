# Proposal: offscreen work before the main pass (no main-pass restarts)

Status: **steps 1, 2 and 5 implemented** (branch `feature/offscreen-prepass`),
steps 3, 4 and 6 proposed. Every backend (the change is in the shared
`Renderer`); the gain is on tile-based GPUs (iOS, Android).

Requested by campello_fui, whose iOS viewer plays its demo show
(`access_terminal`) at 44–48 fps on an iPad (7th generation, A10) and needs
60. Without its glows the same show runs at 60. Any app that draws blurred
shapes, shadows, layers or masks every frame pays the same cost: a card list
with shadows, a glowing HUD, a game's UI.

| # | Item | Size |
|---|------|------|
| 1 | Count render-pass restarts per frame (a `Renderer` accessor, the debug print, a test) | S |
| 2 | Prepare mask blurs, box shadows and text shadows before the pass they're drawn into | M |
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

So the restarts were the first limit: making the blur cheaper didn't move
the frame rate while they were there.

**After step 2** (same iPad, same show):

| Build | Restarts per frame | fps |
|---|---|---|
| 0.37.0 | 16–19 | 47–48 |
| Step 2 | 1 (the look's layer) | 51 |
| Step 2, and Metal's blur pooled and at reduced resolution (test) | 1 | 55–59 |
| Steps 2 and 5 | 1 | 54–57 |
| Steps 2 and 5, the show without its glows (control) | 1 | 60 |

The last two rows ran back to back on an iPad warm from hours of playing
(every run of the show starts at 57–58 and settles lower): the glows still
cost a few frames a second, where they cost 13 before.

The show draws inside a layer (campello_fui's look), so its glows restarted
the layer's full-screen pass, not the frame's: step 2 prepares every
layer's, mask's and clip shape's children before their own pass too. With
the restarts gone, the blur's own cost shows: pooling its textures and
uniform buffers and blurring at reduced resolution, which gained nothing
before, now take the show from 51 to 55–59 fps.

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

**Nested lists recurse.** A layer's, mask's, clip shape's or draw surface's
children are a draw list too: their own offscreen work is prepared before
the child's pass begins, the same way, and forgotten after it (the child
list is a temporary, so its addresses can come back later in the frame). A
glow inside a layer costs no restart of the layer's pass either.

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

**Counting:** `Renderer::renderPassRestarts()` returns the last frame's
count, `DebugFlags::printRasterSubPhaseTimings` prints it, and
`WidgetTester::renderer()` gives tests the renderer. Tests draw blurred
shapes, a box shadow and a text glow and expect 0 restarts, and the same
inside a layer, 1.

## Steps

1. **The restart counter** (done).
2. **Mask blur, box shadow, text shadow**, at every level (done): this
   covers campello_fui's glows and the common shadow case.
3. **Layers (including image filters and bloom), clip shapes, shader masks
   (gradient and FragmentShader), blurred and winding path fills, draw
   surfaces.** The restart path stays as the fallback for anything left.
4. **Check:** the GPU goldens on every backend unchanged; the iPad and an
   Android tablet (Vulkan) measured; a desktop check that nothing got slower.
5. **The blur itself, on every backend** (done): Metal's blur textures and
   uniform buffers pooled (it allocated them every blur); a wide blur runs
   at reduced resolution on Metal, Vulkan and D3D12
   (`src/gpu/reduced_blur.hpp`, one plan for all three); `BlurOptions`:
   `any_size` lets a shadow or glow take the reduced result and stretch it
   (no pass to scale it back up), `keep` gives a result a replay cache holds
   a dedicated texture (before, a cached blur could be a pooled texture a
   later frame reused, or on Metal the one texture every blur wrote).
   Tried and dropped: drawing the shape itself at the reduced resolution
   (three passes a glow instead of seven) widens thin strokes to a texel
   and cut the glows' edges.
6. **Fewer passes per glow:** each glow is still about seven small passes
   (shape, two halvings, the blur), ~120 a frame for the show. All of a
   frame's blurs are known after the prepare walk, so they could share an
   atlas: one pass for every shape, then each halving and blur pass once
   for all of them (each region with its own sigma, sampling clamped to
   it). Precomputed weights with bilinear tap pairs halve the taps.

## Not in this proposal

- **Images:** the reduced-resolution blur of step 5 differs from 0.37.0's
  by at most 10/255, on 0.25% of the pixels of campello_fui's bloom
  checkpoint and 0.01% of its glow checkpoint (Metal); steps 1–4 don't
  change any image.
- **Batching several glows into one blur**, or blurring at one level for a
  whole layer: more gain is possible, but the output changes. Revisit after
  measuring.
