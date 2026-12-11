# Proposal: offscreen work before the main pass (no main-pass restarts)

Status: **steps 1, 2, 3 (layers, shader masks, rounded clips), 5, 6 and 7
implemented** (branch `feature/offscreen-prepass`), step 4 proposed. Every backend (the change is in the shared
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
| Steps 2, 5 and 6 | 1 | 58 (steady) |
| Steps 2, 3, 5 and 6 | 0 | 57–60 (60 once warm, on an iPad that had cooled) |

The last three rows ran on an iPad warm from hours of playing (step 5's
runs started at 57–58 and settled lower; step 6's held 58). A Metal System
Trace of step 6: 14 render passes a frame, from 70 in 0.37.0.

With step 3 the frame takes about 15.7 ms of GPU time on the iPad
(`CommandBuffer::getGPUExecutionTime()`, a cool device; up to ~22 ms warm).
Switching parts of the glows off in turn: the blur passes cost ~1.1 ms, the
composites ~0.4 ms, the shapes next to nothing; all the glow work ~1.5 ms.
The rest is the show itself and campello_fui's look.

**The same show without its look** played at 40–45 fps where the look's
version played at 60: its glows were no longer inside the look's layer,
which is drawn at its scale on screen, and the show is fitted to the iPad
smaller than it was designed. A glow or box shadow was drawn and blurred at
the full pixel ratio whatever its transform's scale, several times the
pixels it shows. Step 7 draws them at their scale on screen: the show
without its look plays at 60, as with it (warm iPad, two runs each).
Tried and dropped on the way: drawing the whole frame into a texture of
its own and that into the drawable in one pass (on the theory that the GPU
waited for the drawable): 3–5 fps slower either way.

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
3. **Layers, shader masks, rounded clips** (done): the prepare walk makes
   a layer (with its image filter, bloom included), a shader mask's
   children (every gradient fill is one) and a rounded or oval clip's
   children in their own passes and keeps the textures for the pass
   they're composited into; nested ones prepare theirs in turn
   (`Renderer::drawChildrenOffscreen()`). Still restarting, as the
   fallback: blurred and winding multi-contour path fills, a
   FragmentShader mask's composite (its program runs after the children),
   draw surfaces, and anything the walk couldn't prepare.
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
6. **One atlas for a walk's blurs** (done): each glow was about seven small
   passes (shape, two halvings, the blur), ~120 a frame for the show. The
   prepare walk now collects its blurred shapes and box shadows
   (`Renderer::runBlurJobs()`) and draws every shape into its own cell of
   one atlas in one pass; each halving runs once over the whole atlas; and
   per level in use, one horizontal and one vertical pass blur every cell
   of that level with its own sigma (`IDrawBackend::blurRegions()`, on
   Metal, Vulkan and D3D12). Cells sit on multiples of 2^levels (so they
   halve exactly) and apart by twice what the passes spread (the blur's
   taps aren't clamped to a cell). Atlas sides round up to 256 so the
   pool reuses them; a shape too big for 4096x4096, a cached one (`keep`),
   or a backend without `blurRegions()` blurs on its own as before.
   Later: precomputed weights with bilinear tap pairs (half the taps).
7. **Glows and shadows at their scale on screen** (done): a blurred shape
   or box shadow whose transform shrinks it is drawn and blurred at that
   scale, its sigma scaled with it (sigma is in pixels at the pixel ratio),
   never above the pixel ratio: it comes out as the same glow drawn at that
   size, and costs what that one costs. As a layer already did.

## Not in this proposal

- **Images:** with steps 5 and 6, campello_fui's parity checkpoints differ
  from 0.37.0's by at most 8/255, and no pixel visibly (Metal; step 5
  alone: 10/255, the atlas halves exactly where a texture of its own
  rounds). Steps 1–4 don't change any image.
- **Blurring a whole layer at one level** instead of each glow: more gain
  is possible, but the output changes.
