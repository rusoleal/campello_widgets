// ImageFilter::bloom, last step: the layer plus `intensity` times the
// blurred bright parts (read with a 4-tap tent so the upscale is smooth).
// Premultiplied; the glow may light transparent pixels. Run by the
// renderer, not by apps.

#include "campello_widgets/shaders/fragment.slang"

struct Uniforms
{
    float intensity;
    float unbounded;  // 1: a float target, colour may go above white (and above alpha)
};
CAMPELLO_UNIFORMS(Uniforms, u);
CAMPELLO_SAMPLER(0, layer);
CAMPELLO_SAMPLER(1, glow);

float4 shade(CampelloFragment f)
{
    const float2 t = 0.5 / glowSize();
    const float4 g = 0.25 * (glow(f.uv + t * float2(-1.0, -1.0)) + glow(f.uv + t * float2(1.0, -1.0)) +
                             glow(f.uv + t * float2(-1.0, 1.0)) + glow(f.uv + t * float2(1.0, 1.0)));
    const float4 c = layer(f.uv);
    const float4 b = g * u.intensity;
    const float a = saturate(c.a + b.a);
    const float3 rgb = c.rgb + b.rgb;
    // 8-bit targets: at most alpha, so valid premultiplied and at most white.
    return float4(u.unbounded > 0.5 ? rgb : min(rgb, float3(a)), a);
}
