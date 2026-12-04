// The entry points around an app's shade() (see fragment.slang). Included
// after the app's shader by the source campello_widgets_add_fragment_program()
// generates; not for apps to include.

#pragma once

struct CampelloVaryings
{
    float4 clip : SV_Position;
    float2 uv   : TEXCOORD0;
};

// One triangle covering the target: uv (0,0) top-left, (1,1) bottom-right.
[shader("vertex")]
CampelloVaryings vertexMain(uint id : SV_VertexID)
{
    const float2 p = float2(float((id << 1) & 2), float(id & 2));
    CampelloVaryings v;
    v.clip = float4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
    v.uv = p;
    return v;
}

[shader("fragment")]
float4 fragmentMain(CampelloVaryings v) : SV_Target
{
    CampelloFragment f;
    f.uv = v.uv;
    f.position = campelloBuiltins.origin + v.uv * campelloBuiltins.size;
    float4 c = shade(f);
    if (campelloBuiltins.useMask > 0.5)
        c *= campelloMask.Sample(campelloSampler, v.uv).a;
    return c;
}
