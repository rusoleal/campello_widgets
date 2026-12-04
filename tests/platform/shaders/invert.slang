// Test program: the layer's colours inverted (premultiplied).
#include "campello_widgets/shaders/fragment.slang"

CAMPELLO_SAMPLER(0, layer);

float4 shade(CampelloFragment f)
{
    float4 c = layer(f.uv);
    return float4(c.a - c.rgb, c.a);
}
