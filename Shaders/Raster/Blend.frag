#version 450
#extension GL_GOOGLE_include_directive : require
#include "Surface.glsl"
#include "Lighting/Shade.glsl"
#include "Coverage.glsl"

// 在写入链表之前，先用实体深度剔除被遮挡的片元。透明表面之间不写深度。
layout(early_fragment_tests) in;

void main()
{
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    float alpha = sampleAlpha(ids.x, uv, dx, dy);
    if (gl_HelperInvocation || alpha <= 0.0)
    {
        return;
    }

    uint slot = atomicAdd(fragmentCount, 1u);
    uint capacity = uint(layers.length());
    if (slot >= capacity)
    {
        // 保持溢出标志，宿主会缩小绘制区域后重试。
        atomicMin(fragmentCount, capacity + 1u);
        return;
    }
    uint unused;
    vec3 texel = sampleColor(ids.x, color, uv, dx, dy);
    vec3 n = dot(normal, normal) > 0.0 ? normalize(normal) : vec3(0);
    vec3 diffuse, source, diffuseIbl;
    vec3 rgb = shade(ids.x, position, n, texel, unused, diffuse, source, diffuseIbl);
    uint index = uint(gl_FragCoord.y) * width + uint(gl_FragCoord.x);
    uint next = atomicExchange(heads[index], slot + 1u);
    layers[slot] = Layer(rgb.r, rgb.g, rgb.b, alpha, gl_FragCoord.z, ids.z, next);
}
