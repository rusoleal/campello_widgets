# Proposal: Flutter's other blend modes (multiply, overlay, difference…), for layers

Status: **items 1-3 implemented** (Unreleased): the modes and their formulas, layers on every backend (checked on Metal with an Intel GPU, on D3D12, and on Vulkan and WebGPU by CI), the tests, and reading the target in the shader on Apple GPUs (framebuffer fetch), as Impeller does there (checked on an iPad, A10, with `tests/ios_device/run.sh`). On Vulkan GPUs with advanced blend operations (campello_gpu 1.1.1, `VK_EXT_blend_operation_advanced`; not on CPU rasterizers such as lavapipe, where it drew the layers as if they weren't there), the blending hardware composites multiply, overlay … exclusion in place, with no copy (checked on a Galaxy Tab S7 FE, Adreno 642L); hue, saturation, color and luminosity keep the copy there, because that driver gets them wrong. Direct3D 12 and Vulkan without the extension keep the copy; rasterizer-ordered views (D3D12) or fragment shader interlock (Vulkan) could read the target in the shader there, if the benchmark shows the copy is what costs. Still to do: the benchmark against Impeller (`benchmarks/blend_modes/`). Item 4 later.

Requested by campello_fui, whose layers blend Normal, Add (`plus`) and Screen today (its D-098) and whose designers expect a compositor's full list: Multiply to darken a panel through a texture, Overlay and Soft Light for grading, Difference for "inverted" scan bars, Color and Luminosity to tint footage. It's also the last gap between `BlendMode` and Flutter's: we have 15 of its 29.

| # | Item | Size |
|---|------|------|
| 1 | The 14 modes in `BlendMode`, and their formulas on the CPU (`blend_colors.cpp`) | S |
| 2 | A layer composites with them on every backend: read what's under it, blend in the shader | L |
| 3 | Tests and a gallery page | S |
| 4 | Later: the same modes on ordinary draws (as a layer of one draw) | M |

Code written against Flutter (`saveLayer(bounds, Paint()..blendMode = BlendMode.multiply)`) then carries over.

---

## Today

- `BlendMode` has the Porter-Duff modes, `plus`, `modulate` and `screen`. All are fixed-function blend states: the GPU combines the layer's colour with what's under it, and no shader sees what's under it.
- A layer (`saveLayer`) is drawn into its own texture before the pass (`OFFSCREEN_PREPASS_PROPOSAL.md`), then `saveLayerComposite()` draws it as a textured quad with the pipeline for its mode (`layer_blend_pipelines_`, `LAYER_BLENDING_PROPOSAL.md`, 0.41.0).
- `modulate` is `s·d` with alpha `sa·da`, so where a layer is empty it clears what's under it. It isn't Flutter's `multiply`, which leaves what's under an empty area alone.
- `BackdropFilter` reads what's under it, but by drawing the whole scene a second time into `backdrop_tex_` before the main pass. That suits one blur per frame, not a blend per layer.

## 1. The modes

Appended to `BlendMode`, in Flutter's order, so no existing value moves (and, as the existing ones already were, every value is Flutter's):

`multiply, overlay, darken, lighten, colorDodge, colorBurn, hardLight, softLight, difference, exclusion, hue, saturation, color, luminosity`.

Formulas as Flutter's (Skia's), which are the W3C Compositing and Blending Level 1 ones. With premultiplied source `s` and destination `d`, colours unpremultiplied as `Cs`, `Cd`:

```
result.rgb = (1 − da)·s.rgb + (1 − sa)·d.rgb + sa·da·B(Cs, Cd)
result.a   = sa + da − sa·da
```

- Separable (per channel): multiply `Cs·Cd`; screen as today; overlay = hardLight with the arguments swapped; darken `min`; lighten `max`; colorDodge, colorBurn, hardLight, softLight, difference `|Cs − Cd|`, exclusion `Cs + Cd − 2·Cs·Cd`, each as the spec gives them (edge cases at 0 and 1 included).
- Non-separable: hue, saturation, color, luminosity, through the spec's `Lum`, `ClipColor`, `SetLum`, `Sat`, `SetSat`, with Rec. 601 weights (0.3, 0.59, 0.11), as Skia.
- The term `sa·da·B` makes an empty part of the layer (`sa = 0`) leave what's under it alone, and a layer over nothing (`da = 0`) show as it is: the behaviour `modulate` lacks.
- `blend_colors.cpp` gains the same, for CPU paths and as the tests' reference.

## 2. Layers composite with them

The composite shader needs what's under the layer. Proposed: **split the pass and copy that area**.

1. Before the pass, the prepass draws the layer's texture as it does now.
2. In the pass, at a `saveLayerComposite()` with one of the new modes: end the render pass, copy the area under the layer's bounds (transformed and clipped, rounded out to whole pixels) from the current target into a scratch texture (`CommandEncoder::copyTextureToTexture`), start the pass again loading what's there.
3. Draw the layer's quad with an "advanced blend" pipeline: the fragment shader samples the layer and the copy at the same pixel, applies the formula for the mode (a uniform picks it: one pipeline, not 14), and writes the result with blending off (`src`).

**Where it applies:** the target is the frame, or the enclosing layer's texture when the blended layer is inside another (a mask, a group). Both work the same.

**Cost:**
- Only for layers with one of the new modes. Everything else draws as today, bit for bit, with no extra pass.
- One pass restart and one copy of the layer's area per blended layer. On tile-based GPUs (Apple, mobile) a restart also stores and reloads the target. For campello_fui's case, a few blended layers a frame, that's small. An app with hundreds would want to group them in one layer.
- The scratch texture is reused across layers and frames, grown as needed.

**Per backend:**
- Metal: the drawable must be a copy source (`CAMetalLayer.framebufferOnly = NO`), which can cost a little on some GPUs. Proposed: set it only once a frame uses an advanced mode, or always draw such a frame into an offscreen texture and present that (see the open questions).
- Vulkan: the swapchain images need `TRANSFER_SRC` usage, and the copy needs layout transitions. Linux, Android, and the web through campello_gpu's WebGPU device.
- D3D12: back buffers can be copy sources; resource barriers round the copy.
- The shader in each backend's language (Metal, SPIR-V, DXIL), as the textured-quad shaders now.

**Not chosen:**
- *Framebuffer fetch* (reading the target in the shader without a copy): Apple GPUs and some Vulkan devices only, not D3D12 or WebGPU. It could come later as a fast path behind the same API.
- *`BackdropFilter`'s approach* (drawing the scene twice): wrong for blended layers that stack, and far more work per frame.
- *Fixed-function approximations* (for example multiply as `dstColor`, `oneMinusSrcAlpha`): right only over an opaque destination, so wrong inside masks and layers, which is where campello_fui uses them.

## 3. Tests and gallery

- Unit: `blend_colors.cpp` for every mode at chosen values, against the spec's formulas (edge cases: black, white, zero alpha on each side).
- Per backend, against reference images (the parity harness): each mode for a layer over a test pattern, over transparent, inside a masked layer, and two blended layers stacked.
- Goldens with existing modes unchanged; `renderPassRestarts() == 0` with no advanced mode.
- Gallery: the "Masks and blending" page gains every mode over a test pattern.

## 4. Later: ordinary draws

`Paint::blend_mode` with a new mode on a shape, text or image draws it as a layer of one draw (bounds: the draw's), so it goes through item 2. Flutter applies the mode per draw, so this matches it. Left for when an app asks: campello_fui only needs layers.

## Open questions

1. **Swapchain as copy source, or an offscreen scene when needed?** Making the drawable copyable is the smaller change; drawing a frame that uses an advanced mode into an offscreen texture and blitting it keeps the swapchain untouched, at one full-frame copy. Proposed: the swapchain as a copy source where it's cheap (D3D12, Vulkan), and decided on Metal by measuring.
2. **One release or two?** Separable modes first (the 10 that need only per-channel formulas), then the 4 non-separable ones, if the first is wanted sooner.
3. **`modulate`:** keep it as it is (Flutter has it too, with the same meaning). Its doc comment should say it isn't `multiply` on a layer.

## What campello_fui does with it

Its layers' Blend setting gains the 14 modes (already a single `blend` field in its files: new names, no new fields). Its painter draws a blended run as `saveLayer(bounds, Paint{blend_mode})` as it does for Add and Screen, so it needs nothing else.
