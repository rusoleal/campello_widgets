# Proposal: user fragment shaders, shader image filters, bloom

Status: **accepted** (2026-12-04); step 1 done in v0.27.0 (see the
CHANGELOG; as built, apps write `float4 shade(CampelloFragment f)` and
the engine wraps it in the entry points); step 3 (bloom, Vulkan, WebGPU)
in v0.28.0; step 4 (D3D12, DXIL through dxc) in the release after
v0.34.0. Decided in discussion and review:

- Shaders are compiled **at build time** (Flutter's model, and
  campello_renderer's). No shader compiler in apps; shaders written by users
  at runtime can come later on the same API.
- Shaders are written in **Slang**, one source compiled for Metal, Vulkan,
  DirectX and WebGPU, reusing campello_renderer's CMake approach.
- First user: campello_fui's **look** (scanlines, CRT, chromatic aberration,
  bloom, grain...), applied **per screen**.
- **What lives where.** campello_widgets gets only the general machinery
  any app can use to run its own shaders: loading programs, uniforms and
  textures, running them on each backend, `ImageFilter::shader` /
  `compose`, `saveLayer` with a filter, and the CMake helper. It ships no
  FUI effects. The effect shaders (scanlines, CRT, chromatic aberration,
  grain, vignette, flicker) are written and compiled in campello_fui.
  **Bloom** is the exception: built into campello_widgets, like blur, as a
  general multi-pass filter on the existing blur.
- Uniforms are set **by index and by name**; **slangc is downloaded by
  CMake** at a pinned version, generated headers committed; the effect list
  in section 3 is the first set.

## Today

- campello_gpu takes each backend's own format: `.metallib` (Metal),
  SPIR-V (Vulkan), WGSL text (WebGPU), HLSL bytecode (DirectX, not wired
  yet). Nothing compiles source at runtime except WGSL in the browser.
- campello_widgets' 11 built-in shaders are hand-written four times
  (`shaders/metal`, `vulkan`, `dx12`, `webgpu`), compiled by scripts, and
  committed.
- `Paint::shader` is a gradient (`LinearGradient`, `RadialGradient`,
  `SweepGradient`). `ImageFilter` is blur or liquid glass, used only by
  `BackdropFilter`. `saveLayer()` has no image filter, and there is no
  `ImageFiltered` widget.
- campello_renderer has `campello_renderer_add_shader_program()`: one Slang
  source compiled by slangc at build time to Metal, SPIR-V, HLSL (then dxc)
  and WGSL, embedded in a generated header. Its notes record a large PBR
  shader running ~10x slower through Slang than hand-written MSL on an
  Intel UHD 630, cause not found.

## 1. `FragmentProgram` and `FragmentShader` (Flutter's `dart:ui` API)

```cpp
// inc/campello_widgets/ui/fragment_program.hpp
class FragmentProgram
{
public:
    /// From the header campello_widgets_add_fragment_program() generates:
    /// the binaries for every backend, its uniforms and its samplers.
    static std::shared_ptr<FragmentProgram> fromDesc(const FragmentProgramDesc& desc);

    std::shared_ptr<FragmentShader> fragmentShader() const;  // a new instance
    std::size_t uniformFloatCount() const;
    std::size_t samplerCount() const;
};

class FragmentShader
{
public:
    /// Uniform floats numbered in declaration order, as Flutter's setFloat
    /// (a float2 is two indices, a float4 four).
    void setFloat(std::size_t index, float value);
    /// By name: the build step records each uniform's name and offset.
    void setFloat(std::string_view uniform, float value, std::size_t component = 0);
    void setImageSampler(std::size_t index, std::shared_ptr<campello_gpu::Texture> image);
};
```

**The shader contract.** Authors write only the fragment function;
campello_widgets owns the vertex stage (a quad over the area drawn).

```slang
#include "campello_widgets/shaders/fragment.slang"

struct Uniforms { float intensity; float lineCount; float time; };
CAMPELLO_UNIFORMS(Uniforms, u);
CAMPELLO_SAMPLER(0, input);   // for ImageFilter::shader: the layer

float4 fragmentMain(CampelloFragment f) : SV_Target
{
    float2 uv = f.position / campelloSize();          // pixels -> 0..1
    float4 c = input.Sample(uv);
    float line = 0.5 + 0.5 * sin(uv.y * u.lineCount * 6.2831853);
    return float4(c.rgb * lerp(1.0, line, u.intensity), c.a);
}
```

- Built-ins come from the engine, not from user uniforms: the area's size
  and origin in pixels (`campelloSize()`, `f.position`, Flutter's
  `FlutterFragCoord`). Colours are premultiplied, as everywhere in the
  renderer.
- Uniform layout differs between backends (std140, Metal, WGSL packing).
  The build step reads slangc's reflection and records each uniform's
  offset, so `setFloat(i)` means the same on every backend. A mismatch
  fails the build, not the frame.
- Time is a uniform like any other. Nothing in the engine is implicitly
  time-dependent, so the caller (campello_fui: its player clock) keeps
  output deterministic.

**Build.** `cmake/CampelloWidgetsShaders.cmake`:

```cmake
campello_widgets_add_fragment_program(
    TARGET my_app NAME scanlines SLANG shaders/scanlines.slang)
# -> <build>/campello_shaders/scanlines_program.h : scanlines_program::desc()
```

- Compiled with slangc to Metal (then `xcrun metal` for macOS and iOS),
  SPIR-V, WGSL, and HLSL (then dxc, on Windows). Per-backend sources can
  override Slang for one backend if a generated shader is too slow (the
  PBR finding above).
- slangc: a pinned release downloaded by CMake when a shader needs
  compiling (it is one ~30 MB binary per platform). The generated header
  can be committed, so a build without slangc still works. Its licence
  goes in `docs/DECISIONS.md` (campello_fui) when adopted.

## 2. Using them

```cpp
// Fill a shape procedurally (Flutter: Paint.shader = shader).
Paint p;
p.shader = noise;                      // Shader gains FragmentShader
canvas.drawRect(r, p);

// Post-process a layer (Flutter: ImageFilter.shader, ImageFiltered).
Paint layer;
layer.image_filter = ImageFilter::compose(ImageFilter::shader(scanlines),
                                          ImageFilter::bloom(0.7f, 12.0f, 0.8f));
canvas.saveLayer(bounds, layer);
// ...draw the screen...
canvas.restore();
```

- `Shader` (the variant) gains `std::shared_ptr<FragmentShader>`. The shape
  is the mask, as gradients today (the ShaderMask mechanism).
- `ImageFilter` gains three kinds:
  - `shader(FragmentShader)`: the layer is sampler 0;
  - `bloom(threshold, sigma, intensity)`: bright parts, blurred, added
    back. Built in, so looks need no multi-pass graph;
  - `compose(outer, inner)`: inner first, as Flutter.
- `Paint::image_filter`, honoured by `saveLayer()`. A new `ImageFiltered`
  widget, and `BackdropFilter` accepts the new kinds too.
- **Backends:** `DrawBackend` gains one call, run a fragment program over
  a target with uniforms and input textures; pipelines are cached per
  program and target format. Order: Metal, then Vulkan and WebGPU, then
  DirectX 12 on the Windows machine. Until a backend has it, the filter is
  skipped (the layer draws unfiltered) and logs once.

## 3. What campello_fui does with it

- `Screen::look`: an ordered list of effects, each a kind and keyframeable
  settings: scanlines, CRT (curvature, corner shading), chromatic
  aberration, bloom, grain, vignette, flicker.
- The core stays headless: `evaluate()` resolves the look into the display
  list (settings at the playhead, time from the player clock). The painter
  turns it into one composed `ImageFilter` around the screen. The preview,
  outputs, Syphon and renders all draw it.
- The effect shaders live in campello_fui (`shaders/look/*.slang`),
  compiled at build. A format version bump with a migration (no look =
  as today).
- Inspector: a LOOK section on the screen. Later: a per-output "bypass
  look" (e.g. for a real CRT on set). Out of scope: phosphor persistence
  (needs earlier frames: renders could, scrubbing can't).

## Tests

- Per backend: a trivial shader (invert) drawn and read back exactly;
  uniforms by index and by name; two samplers; a shader-filled shape;
  `compose()` order; bloom lights only what passes the threshold.
- Reflection: a uniform struct with mixed sizes maps `setFloat()` to the
  same values on Metal and Vulkan.
- Performance: each campello_fui effect at 1920x1080 on the UHD 630,
  against a hand-written Metal version for the heaviest one (the Slang
  finding).
- campello_fui: look round trip and migration, evaluate resolves settings
  and time, the painter wraps the list; GPU: scanlines darken alternate
  rows, a render is identical frame by frame across two runs.

## Order and releases

1. campello_widgets: API, CMake helper, `ImageFilter::shader` and
   `compose`, `Paint::image_filter`, `ImageFiltered`, on Metal. Release.
2. campello_fui: look with scanlines, chromatic aberration, vignette,
   grain, CRT on macOS.
3. campello_widgets: bloom; Vulkan and WebGPU. Release; campello_fui adds
   bloom.
4. DirectX 12, on the Windows machine.
