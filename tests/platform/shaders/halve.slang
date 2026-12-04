// Test program: the layer at half brightness.
#include "campello_widgets/shaders/fragment.slang"

CAMPELLO_SAMPLER(0, layer);

float4 shade(CampelloFragment f)
{
    float4 c = layer(f.uv);
    return float4(c.rgb * 0.5, c.a);
}
