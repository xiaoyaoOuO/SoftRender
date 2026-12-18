#version 450
#extension GL_GOOGLE_include_directive : require
#include "Surface.glsl"

layout(location = 0) out vec4 radianceDepth;
layout(location = 1) out uvec2 surfaceChange;

void main()
{
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    uint mat = ids.x;
    if (alphaMode(mat) == 1u && sampleAlpha(mat, uv, dx, dy) < alphaCutoff(mat))
    {
        discard;
    }
    uint change;
    vec3 rgb = shade(mat, position, normal, color, uv, dx, dy, change);
    radianceDepth = vec4(rgb, gl_FragCoord.z * 2.0 - 1.0);
    surfaceChange = uvec2(ids.y, change);
}
