// ColorFilter::matrix on a layer (LAYER_BLENDING_PROPOSAL.md item 3): each
// pixel's straight colour times the 4x5 matrix, clamped, premultiplied
// again. Run by the renderer, not by apps.

#include "campello_widgets/shaders/fragment.slang"

struct Uniforms
{
    float4 row0;  // r' = dot(row0, rgba) + offset.x
    float4 row1;
    float4 row2;
    float4 row3;  // a'
    float4 offset;
};
CAMPELLO_UNIFORMS(Uniforms, u);
CAMPELLO_SAMPLER(0, layer);

float4 shade(CampelloFragment f)
{
    const float4 c = layer(f.uv);
    const float4 s = float4(c.a > 0.0 ? c.rgb / c.a : float3(0.0), c.a);
    const float4 o = saturate(float4(dot(u.row0, s), dot(u.row1, s), dot(u.row2, s), dot(u.row3, s)) + u.offset);
    return float4(o.rgb * o.a, o.a);
}
