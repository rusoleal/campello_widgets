// ===========================================================================
// campello_widgets DirectX 12 shaders — blended layer pipeline
//
// Mirrors blendLayerVertex/blendLayerFragment in shaders/metal/widgets.metal:
// a layer composited with a mode that blends with what's under it
// (ADVANCED_BLEND_MODES_PROPOSAL.md). What's under the layer was copied into
// gBackdrop (its texel (0, 0) at `origin` in the target); the result
// replaces the target's pixel (blending off). The W3C's formulas
// (https://www.w3.org/TR/compositing-1/#blending), as Flutter's;
// src/ui/blend_colors.cpp is the reference the tests check this against.
//
// Bindings, as quad.hlsl's (see its doc comment for the spaceN suffixes):
//   bind group 0: BlendLayerUniforms — register(b0, space0), vertex stage
//   bind group 1: the layer — t0, its sampler — s1, the backdrop — t2 (space1)
// ===========================================================================

cbuffer BlendLayerUniforms : register(b0)
{
    float2 viewport;  // width, height (pixels)
    float  opacity;   // [0, 1]
    float  mode;      // BlendMode's value (15 overlay .. 28 luminosity)
    float2 origin;    // where the backdrop's texel (0, 0) is in the target
    float2 pad;
};

Texture2D    gTex      : register(t0, space1);
SamplerState gSmp      : register(s1, space1);
Texture2D    gBackdrop : register(t2, space1);

struct BlendLayerVertexIn
{
    float3 posw : TEXCOORD0;
    float2 uv   : TEXCOORD1;
};

struct BlendLayerVertOut
{
    float4 pos                      : SV_POSITION;
    float2 uv                       : TEXCOORD0;
    nointerpolation float  opacity  : TEXCOORD1;
    nointerpolation float  mode     : TEXCOORD2;
    nointerpolation float2 origin   : TEXCOORD3;
};

BlendLayerVertOut BlendLayerVS(BlendLayerVertexIn input)
{
    // As QuadVS.
    float clip_x =  2.0 * input.posw.x / viewport.x - input.posw.z;
    float clip_y = -(2.0 * input.posw.y / viewport.y - input.posw.z);
    BlendLayerVertOut o;
    o.pos     = float4(clip_x, clip_y, 0.0, input.posw.z);
    o.uv      = input.uv;
    o.opacity = opacity;
    o.mode    = mode;
    o.origin  = origin;
    return o;
}

float3 blendScreen(float3 s, float3 d) { return s + d - s * d; }
float3 blendHardLight(float3 s, float3 d)
{
    return (s <= 0.5) ? d * (2.0 * s) : blendScreen(d, 2.0 * s - 1.0);
}
float3 blendColorDodge(float3 s, float3 d)
{
    float3 r = min(1.0, d / max(1.0 - s, 1e-6));
    r = (s >= 1.0) ? 1.0 : r;
    return (d <= 0.0) ? 0.0 : r;
}
float3 blendColorBurn(float3 s, float3 d)
{
    float3 r = 1.0 - min(1.0, (1.0 - d) / max(s, 1e-6));
    r = (s <= 0.0) ? 0.0 : r;
    return (d >= 1.0) ? 1.0 : r;
}
float3 blendSoftLight(float3 s, float3 d)
{
    float3 dd = (d <= 0.25) ? ((16.0 * d - 12.0) * d + 4.0) * d : sqrt(d);
    return (s <= 0.5) ? d - (1.0 - 2.0 * s) * d * (1.0 - d) : d + (2.0 * s - 1.0) * (dd - d);
}
float blendLum(float3 c) { return dot(c, float3(0.3, 0.59, 0.11)); }
float3 blendClipColor(float3 c)
{
    float l = blendLum(c);
    float n = min(min(c.r, c.g), c.b);
    float x = max(max(c.r, c.g), c.b);
    if (n < 0.0) c = l + (c - l) * l / (l - n);
    if (x > 1.0) c = l + (c - l) * (1.0 - l) / (x - l);
    return c;
}
float3 blendSetLum(float3 c, float l) { return blendClipColor(c + (l - blendLum(c))); }
float blendSat(float3 c) { return max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b); }
float3 blendSetSat(float3 c, float s)
{
    float n = min(min(c.r, c.g), c.b);
    float x = max(max(c.r, c.g), c.b);
    return x > n ? (c - n) * s / (x - n) : float3(0.0, 0.0, 0.0);
}

float3 blendColours(int m, float3 s, float3 d)
{
    switch (m)
    {
    case 15: return blendHardLight(d, s);
    case 16: return min(s, d);
    case 17: return max(s, d);
    case 18: return blendColorDodge(s, d);
    case 19: return blendColorBurn(s, d);
    case 20: return blendHardLight(s, d);
    case 21: return blendSoftLight(s, d);
    case 22: return abs(s - d);
    case 23: return s + d - 2.0 * s * d;
    case 24: return s * d;
    case 25: return blendSetLum(blendSetSat(s, blendSat(d)), blendLum(d));
    case 26: return blendSetLum(blendSetSat(d, blendSat(s)), blendLum(d));
    case 27: return blendSetLum(s, blendLum(d));
    case 28: return blendSetLum(d, blendLum(s));
    default: return s;
    }
}

float4 BlendLayerPS(BlendLayerVertOut input) : SV_TARGET
{
    float4 src = gTex.Sample(gSmp, input.uv) * input.opacity;
    uint w, h;
    gBackdrop.GetDimensions(w, h);
    int2 at = clamp(int2(floor(input.pos.xy - input.origin)), int2(0, 0), int2(w, h) - 1);
    float4 dst = gBackdrop.Load(int3(at, 0));
    float3 cs = src.a > 0.0 ? saturate(src.rgb / src.a) : float3(0.0, 0.0, 0.0);
    float3 cd = dst.a > 0.0 ? saturate(dst.rgb / dst.a) : float3(0.0, 0.0, 0.0);
    float3 b = blendColours(int(input.mode + 0.5), cs, cd);
    return float4(src.rgb * (1.0 - dst.a) + dst.rgb * (1.0 - src.a) + src.a * dst.a * b,
                  src.a + dst.a - src.a * dst.a);
}
