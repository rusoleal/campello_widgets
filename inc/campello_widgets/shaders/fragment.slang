// campello_widgets fragment program contract (Slang). An app shader:
//
//   #include "campello_widgets/shaders/fragment.slang"
//
//   struct Uniforms { float intensity; float lineCount; };
//   CAMPELLO_UNIFORMS(Uniforms, u);
//   CAMPELLO_SAMPLER(0, input);          // ImageFilter::shader: the layer
//
//   float4 shade(CampelloFragment f)
//   {
//       float4 c = input(f.uv);
//       ...
//       return c;                          // premultiplied colour
//   }
//
// Compile it with campello_widgets_add_fragment_program() (CMake). The
// engine owns the vertex stage and the entry points (fragment_entry.slang):
// write only shade(). Uniforms are floats (float, float2-4, arrays of them),
// set by FragmentShader::setFloat() in declaration order or by name.

#pragma once

/// Where the fragment is: `position` in logical pixels, in the coordinate
/// space of the area drawn (a layer's or a shape's bounds), and `uv`, 0 to 1
/// across that area (0,0 top-left). Flutter's FlutterFragCoord() is
/// `position`.
struct CampelloFragment
{
    float2 position;
    float2 uv;
};

/// Filled by the engine for every run.
struct CampelloBuiltins
{
    float2 size;        // logical pixels
    float2 origin;      // logical pixels: the area's top-left
    float  pixelRatio;  // physical pixels per logical pixel of the target
    float  useMask;     // 1: multiply by the mask's alpha (Paint::shader on a shape)
    float2 padding;
};
ConstantBuffer<CampelloBuiltins> campelloBuiltins;

/// Bilinear, clamped to the edge, for every input.
SamplerState campelloSampler;
Texture2D campelloMask;

/// The area's size in logical pixels.
float2 campelloSize() { return campelloBuiltins.size; }
/// Physical pixels per logical pixel (a 1-pixel line is 1 / this wide in logical pixels).
float campelloPixelRatio() { return campelloBuiltins.pixelRatio; }

/// The user uniforms: one struct of floats.
#define CAMPELLO_UNIFORMS(Type, name) ConstantBuffer<Type> name

/// Input image `index` (0-3), read with name(uv).
#define CAMPELLO_SAMPLER(index, name)                                      \
    Texture2D campelloInput##index;                                        \
    float4 name(float2 uv) { return campelloInput##index.Sample(campelloSampler, uv); } \
    float2 name##Size()                                                    \
    {                                                                      \
        uint w, h;                                                         \
        campelloInput##index.GetDimensions(w, h);                          \
        return float2(w, h);                                               \
    }
