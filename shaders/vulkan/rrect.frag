#version 450

layout(push_constant) uniform RRectUniforms {
    vec4  rect;
    vec4  color;
    vec2  viewport;
    float radius;
    float stroke_w;  // 0 = fill, >0 = stroke width in pixels
    float kind;      // 0 = rounded rect, 1 = ellipse / oval
} u;

layout(location = 0) in  vec2 v_pos;
layout(location = 0) out vec4 out_color;

// Signed distance to an axis-aligned rounded rectangle centred at origin.
// b = half-extents, r = corner radius.
float roundedBox(vec2 p, vec2 b, float r)
{
    vec2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main()
{
    vec2  center    = vec2(u.rect.x + u.rect.z * 0.5,
                           u.rect.y + u.rect.w * 0.5);
    vec2  half_size = vec2(u.rect.z, u.rect.w) * 0.5;
    vec2  p         = v_pos - center;

    // The same distance fields as shapeFragment() in shaders/metal/widgets.metal,
    // so every backend draws the same shape.
    float d;
    if (u.kind < 0.5) {
        float r = clamp(u.radius, 0.0, min(half_size.x, half_size.y));
        d = roundedBox(p, half_size, r);
    } else {
        // Ellipse (a circle when the half sizes match).
        d = (length(p / half_size) - 1.0) * min(half_size.x, half_size.y);
    }

    const float aa = 0.5;
    float alpha;
    if (u.stroke_w > 0.0) {
        // Stroke: centred on the boundary, stroke_w/2 each side (as Metal).
        alpha = 1.0 - smoothstep(-aa, aa, abs(d) - u.stroke_w * 0.5);
    } else {
        alpha = 1.0 - smoothstep(-aa, aa, d);
    }

    // Fragments outside the shape (alpha == 0) must not reach the blend unit:
    // non-srcOver Porter-Duff modes use blend factors that are independent of
    // source alpha (e.g. clear/src/srcIn use dstFactor=0), so a blended-but-
    // zero-coverage fragment would still clobber the destination across the
    // whole bounding quad instead of just the SDF shape.
    if (alpha <= 0.0) discard;

    // Premultiplied-alpha output, matching rect.frag convention.
    vec4 c    = u.color;
    out_color = vec4(c.rgb * c.a, c.a) * alpha;
}
