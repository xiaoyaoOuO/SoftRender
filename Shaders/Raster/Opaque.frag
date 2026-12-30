#version 450
#extension GL_GOOGLE_include_directive : require
#include "Surface.glsl"
#ifndef SSDO_PASS
#include "Lighting/Indirect.glsl"
#endif

layout(location = 0) out vec4 radianceDepth;
layout(location = 1) out uvec4 surfaceChange;
#ifdef SSDO_PASS
layout(location = 2) out vec4 diffuseIbl;
#endif

void main()
{
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    uint mat = ids.x;
    if (alphaMode(mat) == 1u && sampleAlpha(mat, uv, dx, dy) < alphaCutoff(mat))
    {
        discard;
    }
    uint change;
    vec3 diffuse, n, source, ambient;
    vec3 rgb = shade(mat, position, normal, color, uv, dx, dy, change, diffuse, n, source, ambient);
    radianceDepth = vec4(rgb, gl_FragCoord.z * 2.0 - 1.0);
    surfaceChange = uvec4(ids.y, change, 0, 0);
#ifdef SSDO_PASS
    diffuseIbl = vec4(ambient, 0);
    // 纯金属也遮挡环境光，零漫反射率的发光面也能向邻近表面供光。
    if (!(dot(n,n) > 0.0))
    {
        return;
    }
    vec3 bounce = clamp(source, 0.0, 65504.0);
    // 让零分量精确落在量化刻度上，避免轴对齐的地面在切向上自反弹。
    uvec3 guide = uvec3(round(n * 15.0) + 15.0);
    surfaceChange.w = 0x80000000u; // 最高位标记 SSDO 法线有效。
#else
    if (giLight >= lightCount || !(dot(n,n) > 0.0) || !any(greaterThan(diffuse, vec3(0))))
    {
        return;
    }
    vec3 bounce = min(indirectDiffuse(position, n), vec3(65504.0));
    uvec3 guide = uvec3(round((n * 0.5 + 0.5) * 31.0));
#endif
    // y 低 8 位保留阴影变化，高 24 位保存开方编码的漫反射率。zw 存三个半精度通道和 5:5:5 法线。
    uint packedNormal = guide.x | (guide.y << 5) | (guide.z << 10);
    surfaceChange.y |= packUnorm4x8(vec4(0, sqrt(diffuse)));
    surfaceChange.z = packHalf2x16(bounce.rg);
    surfaceChange.w |= packHalf2x16(vec2(bounce.b,0)) | (packedNormal << 16);
}
