#version 450
#extension GL_GOOGLE_include_directive : require
#include "Common/Frame.glsl"
#include "Common/Material.glsl"
#include "Lights.glsl"

layout(location = 0) in vec2 uv;
layout(location = 1) flat in uint mat;
layout(location = 2) in vec3 normal;
layout(location = 3) in vec3 color;
layout(location = 0) out vec4 fluxDepth;
layout(location = 1) out vec4 worldNormal;

void main()
{
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    if (alphaMode(mat) == 1u && sampleAlpha(mat, uv, dx, dy) < alphaCutoff(mat))
    {
        discard;
    }
    MaterialData m = materials[mat];
    vec3 texel = sampleMap(m.diffuseMap, uv, dx, dy).rgb;
    vec3 diffuse = baseColor(mat, color, texel) * (1.0 - m.ambientMetallic.a);
    LightData sun = lights[giLight];
    // 每单位光空间投影面积的通量。入射余弦已包含在投影面积中，背面和金属仍写深度挡光。
    vec3 flux = dot(normal, -sun.direction.xyz) > 0.0 ? diffuse * sun.radiance.rgb : vec3(0);
    // 显式限制到有限的半精度范围，避免极强光源在后续计算中产生 Inf × 0。
    fluxDepth = vec4(clamp(flux, 0.0, 65504.0), gl_FragCoord.z);
    worldNormal = vec4(dot(normal,normal) > 0.0 ? normalize(normal) : vec3(0), 1);
}
