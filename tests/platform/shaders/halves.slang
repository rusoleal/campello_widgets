// Test program: one colour left of the middle, another right of it, from
// the position in logical pixels; with a second input added (unset: clear).
#include "campello_widgets/shaders/fragment.slang"

struct Uniforms
{
    float4 left;
    float4 right;
};
CAMPELLO_UNIFORMS(Uniforms, u);
CAMPELLO_SAMPLER(0, unused0);
CAMPELLO_SAMPLER(1, extra);

float4 shade(CampelloFragment f)
{
    float4 c = f.position.x < campelloSize().x * 0.5 ? u.left : u.right;
    return c + extra(f.uv) + unused0(f.uv) * 0.0;
}
