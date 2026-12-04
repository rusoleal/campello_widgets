// Test program: uniforms of mixed sizes, packed differently per backend.
#include "campello_widgets/shaders/fragment.slang"

struct Uniforms
{
    float  a;
    float2 b;
    float  c[2];
    float4 tint;
};
CAMPELLO_UNIFORMS(Uniforms, u);

float4 shade(CampelloFragment f)
{
    return float4(u.a + u.tint.x, u.b.y + u.tint.y, u.c[1] + u.tint.z, 1.0);
}
