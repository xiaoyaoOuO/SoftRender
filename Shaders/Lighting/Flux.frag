#version 450
#extension GL_GOOGLE_include_directive : require
#include "Common/Frame.glsl"
#include "Common/Material.glsl"
#include "Lights.glsl"
#include "ShadowMap.glsl"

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
    vec3 texel = sampleColor(mat, color, uv, dx, dy);
    vec3 diffuse = baseColor(mat, texel) * (1.0 - m.ambientMetallic.a);
    LightData light = lights[giLight];
    vec3 ray = light.direction.xyz;
    float depth = gl_FragCoord.z;
    vec3 flux = diffuse * light.radiance.rgb;
    if (light.type == 2u)
    {
        // 直接保存轴向深度，避免将半精度的非线性深度反投影到远处。
        depth = 1.0 / gl_FragCoord.w;
        ray = perspectiveRay(maps[rsmView], gl_FragCoord.xy);
        float cosTheta = inversesqrt(dot(ray, ray));
        float d2 = depth * depth * dot(ray, ray);
        // 与光轴垂直的平面面积投影到垂直于射线的平面，还需乘离轴余弦。
        flux *= localAttenuation(light, d2, cosTheta) * cosTheta;
    }
    // 表面入射余弦已包含在投影面积中，背面和金属仍写深度挡光。
    if (dot(normal, -ray) <= 0.0)
    {
        flux = vec3(0);
    }
    // 显式限制到有限的半精度范围，避免极强光源在后续计算中产生 Inf × 0。
    fluxDepth = clamp(vec4(flux, depth), 0.0, 65504.0);
    worldNormal = vec4(dot(normal,normal) > 0.0 ? normalize(normal) : vec3(0), 1);
}
