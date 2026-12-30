#version 450
#extension GL_GOOGLE_include_directive : require
#include "Surface.glsl"

layout(location = 0) out uvec4 surface;
layout(location = 1) out vec4 sampledColor;

void main()
{
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    uint mat = ids.x;
    if (alphaMode(mat) == 1u && sampleAlpha(mat, uv, dx, dy) < alphaCutoff(mat))
    {
        discard;
    }
    // 保留线性纹素，光照时再分别乘 Kd、Ka 和 Ke。无材质的面沿用插值顶点色。
    vec3 texel = sampleColor(mat, color, uv, dx, dy);
    sampledColor = vec4(texel, normal.z);
    // 世界法线的 xy 用有符号定点数，z 独立保存，零法线和负半球都能还原。
    surface = uvec4(ids.y, mat, floatBitsToUint(gl_FragCoord.z * 2.0 - 1.0), packSnorm2x16(normal.xy));
}
