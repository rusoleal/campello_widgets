# Proposal: layer blend modes and a colour-matrix filter (and so, masks)

Status: **items 1-5 implemented (0.41.0); 6 later.** Item 4 found nested layers weren't drawn at all (a layer ended at its first inner layer's end): fixed. Every backend: Metal, Vulkan (Linux, Android, the web through campello_gpu's WebGPU device) and D3D12.

Requested by campello_fui, whose designers will mask layers with other layers (campello_fui `docs/REPEATER_AND_MASKS.md`, D-058): a scan line wiping a panel on, text showing only inside a moving bar, a picture in a rounded frame, a hole cut by a shape. Any app with reveals, spotlights, fades at an edge or "frosted" cut-outs needs the same, and a compositor's blend modes (`plus`, `screen`) for light that adds up.

| # | Item | Size |
|---|------|------|
| 1 | A layer composites with its `Paint::blend_mode` on every backend | M |
| 2 | `BlendMode::screen` | S |
| 3 | `ColorFilter::matrix` (4x5) on layers, and `ColorFilter::luminanceToAlpha()` | M |
| 4 | Nested layers prepared before the pass, checked (a mask is a layer in a layer) | S |
| 5 | A `Mask` widget, and a gallery page | S |
| 6 | Later: `Paint::blend_mode` for ordinary draws on Metal and D3D12 | M |

Flutter masks the same way: `saveLayer`, draw the content, `saveLayer` with `BlendMode.dstIn` (or `dstOut`, or a luminance-to-alpha colour filter), draw the mask, `restore` twice. Code written against Flutter carries over.

---

## Today

- `Canvas::saveLayer(bounds, paint)` draws its commands into an offscreen texture, then `saveLayerComposite()` draws it as a textured quad with `paint.color.a` as opacity and, with `paint.image_filter`, its filter first. Every backend composites **source-over**: `paint.blend_mode` is ignored.
- `Paint::blend_mode` reaches ordinary draws only on Vulkan (`blendStateForBlendMode()`, pipeline variants per mode). Metal and D3D12 read it only inside `ShaderMask`, for `srcIn` and `modulate`.
- `ShaderMask` masks with a gradient or an app's fragment program, not with drawings. A path clip (`PushClipPathCmd`) masks with one path's hard edges: no text, strokes, soft edges, brightness or inversion.
- `ColorFilterMode` blends a fixed colour into a shape's colour; the 4x5 colour matrix isn't implemented.
- An app's fragment program can take extra images (`setImageSampler`), but only textures the app already has: nothing renders draw commands into one for it.
- Layers, shader masks and clip shapes are prepared before the main pass, nested lists recursing (`OFFSCREEN_PREPASS_PROPOSAL.md`, 0.39).

So an app can't draw one set of things through the shape of another.

## 1. Layers honour their blend mode

`saveLayerComposite()` picks the textured-quad pipeline for `cmd.paint.blend_mode`:

- **Porter-Duff modes and `plus`, `modulate`**: fixed-function blend states on the composite pipeline, the same factors as Vulkan's `blendStateForBlendMode()` (premultiplied alpha). Vulkan builds them with `buildBlendVariants`; Metal and D3D12 get the same per-mode pipeline cache, built on first use of a mode (most apps never use one).
- The destination is whatever the layer is composited into: the frame, or the enclosing layer's texture. A mask is the second case.
- Default `srcOver`: every existing layer draws as it does, bit for bit (goldens unchanged).
- `ImageFiltered` and the image filter path: the filter runs first, the result composites with the mode.

Masks with it:

| Mask | Layers |
|---|---|
| Alpha | `saveLayer(content)`, draw content, `saveLayer(dstIn)`, draw mask, `restore`, `restore` |
| Inverted | the same with `dstOut` |
| Luma | the inner layer with `dstIn` and `ColorFilter::luminanceToAlpha()` (item 3) |
| Luma inverted | `dstOut` and `luminanceToAlpha()` |

Bounds: the inner layer's composite only touches its own bounds, so outside them `dstIn` never runs and the content stays unmasked. The mask layer must cover the content's bounds, transparent where nothing is drawn. The `Mask` widget (item 5) gives both layers the content's bounds, so outside the mask's drawing nothing shows, as expected.

## 2. `BlendMode::screen`

`s + d − s·d`: fixed function (`one`, `oneMinusSrc`). Brightens without blowing out as `plus` does; what compositors call "screen" and what glows over glows want. Added to the enum (at the end: values don't move), to `blend_colors.cpp` for CPU paths, and to each backend's table. `multiply` and the other separable modes need the destination in the shader, so they stay out.

## 3. Colour-matrix filter on layers

```cpp
struct ColorFilter {
    static ColorFilter mode(Color, BlendMode);          // today's ColorFilterMode
    static ColorFilter matrix(const std::array<float, 20>&);  // Flutter's row-major 4x5, offsets in 0..1
    static ColorFilter luminanceToAlpha();              // alpha = 0.2126 r + 0.7152 g + 0.0722 b, rgb = 0
};
```

- On `Paint::color_filter` of a **layer** (`saveLayer`, and a `ColorFiltered` widget): the composite shader unpremultiplies, applies the matrix, clamps, premultiplies. One `float4x4` and a `float4` in the composite's uniforms; identity costs a multiply. Per backend: the Metal, SPIR-V and DXIL textured-quad shaders.
- On ordinary shapes it stays as today (`mode` only); a matrix on a shape draws as if it were in a layer of its own, or is documented as layers-only for now. Proposed: layers only, said in the doc comment.
- Also gives apps desaturate, tint, invert, sepia, contrast: what Flutter's `ColorFiltered` is mostly used for.
- `ColorFilterMode` stays as an alias for source compatibility.

## 4. Nested layers before the pass

A mask is a layer inside a layer: the inner one must be prepared first, composited into the outer one's texture, and the outer one composited into the frame, with no main-pass restart. The prepare walk recurses into nested lists already; this item adds the test that proves it for blend-moded layers (`renderPassRestarts() == 0` for a masked layer, nested masks, and masks inside a `ShaderMask`), and fixes what it finds.

## 5. `Mask` widget and gallery

```cpp
Mask{ .mask = <widget>, .mode = MaskMode::alpha /* luma */, .inverted = false, .child = <widget> }
```

Paints `child` in a layer and `mask` in a nested layer with the mode above, both bounded by the child. Gallery page "Masks and blending": alpha, luma (a gradient image), inverted text cut-out, an animated wipe, every blend mode over a test pattern, and colour matrices (greyscale, sepia, invert).

## 6. Later: blend modes on ordinary draws

`Paint::blend_mode` on shapes, text and images on Metal and D3D12, as Vulkan already does: per-mode pipeline variants for every draw pipeline. Bigger (many pipelines), and not needed for masks: an app can put the draws in a layer with the mode. Left for when an app asks.

## Tests

- Per backend, against reference images (the parity / fidelity harness): each blend mode for a layer over a test pattern; alpha, luma, inverted and nested masks; colour matrices (identity unchanged to the bit, greyscale, luminance-to-alpha).
- Goldens with default layers unchanged.
- `renderPassRestarts() == 0` for masked layers (item 4).
- Unit: `ColorFilter::matrix` / `luminanceToAlpha()` values, `blend_colors.cpp` for `screen`.

## What campello_fui does with it

Its painter draws a masked run (`maskBegin`, the mask, `maskContent`, the content, `maskEnd`) as: `saveLayer` (content bounds), the content, `saveLayer(dstIn or dstOut, luminanceToAlpha for luma)`, the mask, `restore`, `restore`. The order is reversed from its display list (content first), which the painter handles by drawing the content items before the mask items. Its additive glows can later go in `plus` or `screen` layers.

## Decided

- **Colour matrices on layers only** for now, said in `ColorFilter`'s doc comment; shapes keep `mode`.
- **`screen` only.** The separable modes that read the destination (`multiply`, `overlay`, `difference`) would need a copy of it or framebuffer fetch: a proposal of their own if an app asks.
