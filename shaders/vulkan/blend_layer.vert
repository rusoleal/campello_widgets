#version 450

// A layer composited with a mode that blends with what's under it
// (ADVANCED_BLEND_MODES_PROPOSAL.md): as quad.vert, with the mode and the
// backdrop's origin passed on to blend_layer.frag.
layout(push_constant) uniform BlendLayerUniforms {
    vec2  viewport;  // w, h (physical pixels)
    float opacity;
    float mode;      // BlendMode's value (15 overlay .. 28 luminosity)
    vec2  origin;    // where the backdrop's texel (0, 0) is in the target
    vec2  pad;
} u;

layout(location = 0) in vec3 in_posw;
layout(location = 1) in vec2 in_uv;

layout(location = 0) out vec2 v_uv;
layout(location = 1) flat out float v_opacity;
layout(location = 2) flat out float v_mode;
layout(location = 3) flat out vec2 v_origin;

void main()
{
    float clip_x = 2.0 * in_posw.x / u.viewport.x - in_posw.z;
    float clip_y = 2.0 * in_posw.y / u.viewport.y - in_posw.z;
    gl_Position = vec4(clip_x, clip_y, 0.0, in_posw.z);
    v_uv      = in_uv;
    v_opacity = u.opacity;
    v_mode    = u.mode;
    v_origin  = u.origin;
}
