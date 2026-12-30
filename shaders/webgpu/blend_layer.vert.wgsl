// WGSL port of shaders/vulkan/blend_layer.vert (y-up clip space). The layout
// has one bind group (the textures), so the push constants are in group 1.
struct BlendLayerUniforms { viewport: vec2f, opacity: f32, mode: f32, origin: vec2f, pad: vec2f };
@group(1) @binding(0) var<uniform> u: BlendLayerUniforms;

struct VSOut {
    @builtin(position) pos: vec4f,
    @location(0) uv: vec2f,
    @location(1) @interpolate(flat) opacity: f32,
    @location(2) @interpolate(flat) mode: f32,
    @location(3) @interpolate(flat) origin: vec2f,
};

@vertex fn main(@location(0) posw: vec3f, @location(1) uv: vec2f) -> VSOut {
    var out: VSOut;
    out.pos = vec4f(2.0 * posw.x / u.viewport.x - posw.z,
                    posw.z - 2.0 * posw.y / u.viewport.y, 0.0, posw.z);
    out.uv = uv;
    out.opacity = u.opacity;
    out.mode = u.mode;
    out.origin = u.origin;
    return out;
}
