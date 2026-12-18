#version 450
#extension GL_GOOGLE_include_directive : require
#include "Common/Material.glsl"

layout(location = 0) in vec2 uv;
layout(location = 1) flat in uint mat;

void main()
{
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    if (alphaMode(mat) == 1u && sampleAlpha(mat, uv, dx, dy) < alphaCutoff(mat))
    {
        discard;
    }
}
