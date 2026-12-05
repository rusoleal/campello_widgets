// ImageFilter::bloom, step 1 and 2: halves its input with a 4-tap tent
// (16 texels), and on the first step keeps only what is brighter than
// `threshold` (soft knee). Run by the renderer, not by apps.

#include "campello_widgets/shaders/fragment.slang"

struct Uniforms
{
    float threshold;  // 0-1, on the brightest channel (premultiplied)
    float knee;       // the soft part around threshold
    float prefilter;  // 1: apply the threshold (first step)
};
CAMPELLO_UNIFORMS(Uniforms, u);
CAMPELLO_SAMPLER(0, source);

float4 shade(CampelloFragment f)
{
    const float2 t = 1.0 / sourceSize();
    float4 c = 0.25 * (source(f.uv + t * float2(-1.0, -1.0)) + source(f.uv + t * float2(1.0, -1.0)) +
                       source(f.uv + t * float2(-1.0, 1.0)) + source(f.uv + t * float2(1.0, 1.0)));
    if (u.prefilter > 0.5)
    {
        const float brightness = max(c.r, max(c.g, c.b));
        const float knee = max(u.knee, 1e-4);
        float soft = clamp(brightness - u.threshold + knee, 0.0, 2.0 * knee);
        soft = soft * soft / (4.0 * knee);
        c *= max(soft, brightness - u.threshold) / max(brightness, 1e-4);
    }
    return c;
}
