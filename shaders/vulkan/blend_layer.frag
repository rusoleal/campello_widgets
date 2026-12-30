#version 450

// The layer blended with the copy of what's under it; the result replaces
// the target's pixel (blending off). The W3C's formulas
// (https://www.w3.org/TR/compositing-1/#blending), as Flutter's; the same
// as widgets.metal's blendLayerFragment, and src/ui/blend_colors.cpp.

layout(location = 0) in vec2 v_uv;
layout(location = 1) flat in float v_opacity;
layout(location = 2) flat in float v_mode;
layout(location = 3) flat in vec2 v_origin;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 1) uniform texture2D u_texture;
layout(set = 0, binding = 2) uniform sampler   u_sampler;
layout(set = 0, binding = 3) uniform texture2D u_backdrop;

vec3 blendMultiply(vec3 s, vec3 d) { return s * d; }
vec3 blendScreen(vec3 s, vec3 d) { return s + d - s * d; }
vec3 blendHardLight(vec3 s, vec3 d)
{
    return mix(blendScreen(d, 2.0 * s - 1.0), blendMultiply(d, 2.0 * s), lessThanEqual(s, vec3(0.5)));
}
vec3 blendColorDodge(vec3 s, vec3 d)
{
    vec3 r = min(vec3(1.0), d / max(1.0 - s, vec3(1e-6)));
    r = mix(r, vec3(1.0), greaterThanEqual(s, vec3(1.0)));
    return mix(r, vec3(0.0), lessThanEqual(d, vec3(0.0)));
}
vec3 blendColorBurn(vec3 s, vec3 d)
{
    vec3 r = 1.0 - min(vec3(1.0), (1.0 - d) / max(s, vec3(1e-6)));
    r = mix(r, vec3(0.0), lessThanEqual(s, vec3(0.0)));
    return mix(r, vec3(1.0), greaterThanEqual(d, vec3(1.0)));
}
vec3 blendSoftLight(vec3 s, vec3 d)
{
    vec3 dd = mix(sqrt(d), ((16.0 * d - 12.0) * d + 4.0) * d, lessThanEqual(d, vec3(0.25)));
    return mix(d + (2.0 * s - 1.0) * (dd - d), d - (1.0 - 2.0 * s) * d * (1.0 - d), lessThanEqual(s, vec3(0.5)));
}
float blendLum(vec3 c) { return dot(c, vec3(0.3, 0.59, 0.11)); }
vec3 blendClipColor(vec3 c)
{
    float l = blendLum(c);
    float n = min(min(c.r, c.g), c.b);
    float x = max(max(c.r, c.g), c.b);
    if (n < 0.0) c = l + (c - l) * l / (l - n);
    if (x > 1.0) c = l + (c - l) * (1.0 - l) / (x - l);
    return c;
}
vec3 blendSetLum(vec3 c, float l) { return blendClipColor(c + (l - blendLum(c))); }
float blendSat(vec3 c) { return max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b); }
vec3 blendSetSat(vec3 c, float s)
{
    float n = min(min(c.r, c.g), c.b);
    float x = max(max(c.r, c.g), c.b);
    return x > n ? (c - n) * s / (x - n) : vec3(0.0);
}

vec3 blendColours(int mode, vec3 s, vec3 d)
{
    switch (mode)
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

void main()
{
    vec4 src = texture(sampler2D(u_texture, u_sampler), v_uv) * v_opacity;
    ivec2 last = textureSize(sampler2D(u_backdrop, u_sampler), 0) - 1;
    ivec2 at = clamp(ivec2(floor(gl_FragCoord.xy - v_origin)), ivec2(0), last);
    vec4 dst = texelFetch(sampler2D(u_backdrop, u_sampler), at, 0);
    vec3 cs = src.a > 0.0 ? clamp(src.rgb / src.a, 0.0, 1.0) : vec3(0.0);
    vec3 cd = dst.a > 0.0 ? clamp(dst.rgb / dst.a, 0.0, 1.0) : vec3(0.0);
    vec3 b = blendColours(int(v_mode + 0.5), cs, cd);
    out_color = vec4(src.rgb * (1.0 - dst.a) + dst.rgb * (1.0 - src.a) + src.a * dst.a * b,
                     src.a + dst.a - src.a * dst.a);
}
