// WGSL port of shaders/vulkan/blend_layer.frag.
@group(0) @binding(1) var u_texture: texture_2d<f32>;
@group(0) @binding(2) var u_sampler: sampler;
@group(0) @binding(3) var u_backdrop: texture_2d<f32>;

fn blendScreen(s: vec3f, d: vec3f) -> vec3f { return s + d - s * d; }
fn blendHardLight(s: vec3f, d: vec3f) -> vec3f {
    return select(blendScreen(d, 2.0 * s - 1.0), d * (2.0 * s), s <= vec3f(0.5));
}
fn blendColorDodge(s: vec3f, d: vec3f) -> vec3f {
    var r = min(vec3f(1.0), d / max(1.0 - s, vec3f(1e-6)));
    r = select(r, vec3f(1.0), s >= vec3f(1.0));
    return select(r, vec3f(0.0), d <= vec3f(0.0));
}
fn blendColorBurn(s: vec3f, d: vec3f) -> vec3f {
    var r = 1.0 - min(vec3f(1.0), (1.0 - d) / max(s, vec3f(1e-6)));
    r = select(r, vec3f(0.0), s <= vec3f(0.0));
    return select(r, vec3f(1.0), d >= vec3f(1.0));
}
fn blendSoftLight(s: vec3f, d: vec3f) -> vec3f {
    let dd = select(sqrt(d), ((16.0 * d - 12.0) * d + 4.0) * d, d <= vec3f(0.25));
    return select(d + (2.0 * s - 1.0) * (dd - d), d - (1.0 - 2.0 * s) * d * (1.0 - d), s <= vec3f(0.5));
}
fn blendLum(c: vec3f) -> f32 { return dot(c, vec3f(0.3, 0.59, 0.11)); }
fn blendClipColor(c0: vec3f) -> vec3f {
    var c = c0;
    let l = blendLum(c);
    let n = min(min(c.r, c.g), c.b);
    let x = max(max(c.r, c.g), c.b);
    if (n < 0.0) { c = l + (c - l) * l / (l - n); }
    if (x > 1.0) { c = l + (c - l) * (1.0 - l) / (x - l); }
    return c;
}
fn blendSetLum(c: vec3f, l: f32) -> vec3f { return blendClipColor(c + (l - blendLum(c))); }
fn blendSat(c: vec3f) -> f32 { return max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b); }
fn blendSetSat(c: vec3f, s: f32) -> vec3f {
    let n = min(min(c.r, c.g), c.b);
    let x = max(max(c.r, c.g), c.b);
    if (x > n) { return (c - n) * s / (x - n); }
    return vec3f(0.0);
}

fn blendColours(mode: i32, s: vec3f, d: vec3f) -> vec3f {
    switch mode {
        case 15: { return blendHardLight(d, s); }
        case 16: { return min(s, d); }
        case 17: { return max(s, d); }
        case 18: { return blendColorDodge(s, d); }
        case 19: { return blendColorBurn(s, d); }
        case 20: { return blendHardLight(s, d); }
        case 21: { return blendSoftLight(s, d); }
        case 22: { return abs(s - d); }
        case 23: { return s + d - 2.0 * s * d; }
        case 24: { return s * d; }
        case 25: { return blendSetLum(blendSetSat(s, blendSat(d)), blendLum(d)); }
        case 26: { return blendSetLum(blendSetSat(d, blendSat(s)), blendLum(d)); }
        case 27: { return blendSetLum(s, blendLum(d)); }
        case 28: { return blendSetLum(d, blendLum(s)); }
        default: { return s; }
    }
}

@fragment fn main(@builtin(position) pos: vec4f, @location(0) uv: vec2f,
                  @location(1) @interpolate(flat) opacity: f32, @location(2) @interpolate(flat) mode: f32,
                  @location(3) @interpolate(flat) origin: vec2f) -> @location(0) vec4f {
    let src = textureSample(u_texture, u_sampler, uv) * opacity;
    let last = vec2i(textureDimensions(u_backdrop)) - 1;
    let at = clamp(vec2i(floor(pos.xy - origin)), vec2i(0), last);
    let dst = textureLoad(u_backdrop, at, 0);
    var cs = vec3f(0.0);
    if (src.a > 0.0) { cs = clamp(src.rgb / src.a, vec3f(0.0), vec3f(1.0)); }
    var cd = vec3f(0.0);
    if (dst.a > 0.0) { cd = clamp(dst.rgb / dst.a, vec3f(0.0), vec3f(1.0)); }
    let b = blendColours(i32(mode + 0.5), cs, cd);
    return vec4f(src.rgb * (1.0 - dst.a) + dst.rgb * (1.0 - src.a) + src.a * dst.a * b,
                 src.a + dst.a - src.a * dst.a);
}
