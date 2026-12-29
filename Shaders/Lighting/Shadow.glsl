#include "ShadowMap.glsl"

// D16 深度附件按原样复制，一个 32 位字含两个相邻纹素。
layout(std430, binding = 9) readonly buffer Depths { uint shadowDepth[]; };

uint depthAt(ShadowMap m, uvec2 xy)
{
    uint index = m.offset + xy.y * m.size + xy.x;
    return (shadowDepth[index / 2u] >> (16u * (index & 1u))) & 65535u;
}

float directionalVisibility(ShadowMap m, vec3 p, vec3 normal, float nDotL)
{
    float texel = m.direction.w;
    if (texel == 0.0)
    {
        return 1.0;
    }
    // 先判断真实接收点。盒外仍受平行光照明，不能把远平面外的点钳制到阴影中。
    vec2 rough = projectShadow(m,p);
    float rawDepth = dot(m.direction.xyz,p)*m.quantize.x+m.quantize.y;
    if (rawDepth < 0.0 || rawDepth > 65535.0 ||
        any(lessThan(rough,vec2(0))) || any(greaterThanEqual(rough,vec2(m.size))))
    {
        return 1.0;
    }
    float slope = sqrt(max(0.0,1.0-nDotL*nDotL)) / max(nDotL,0.05);
    p += normal * (min(1.0+1.5*slope,8.0)*texel);
    // 对齐纹素中心，确保 floor(xy) 两侧的 [-1, 2] 采样都在图内。
    vec2 xy = projectShadow(m,p) - 0.5;
    if (any(lessThan(xy,vec2(1.0))) || any(greaterThanEqual(xy,vec2(float(m.size)-2.0))))
    {
        return 1.0;
    }
    float z = dot(m.direction.xyz,p)-0.6*texel;
    uint depth = uint(clamp(z*m.quantize.x+m.quantize.y+0.5,0.0,65535.0));

    // 4×4 帐篷核 PCF。每轴权重随纹素内位置连续变化，单轴权重之和恒为 4。
    uvec2 first = uvec2(xy) - 1u;
    const vec4 offsets = vec4(-1.0, 0.0, 1.0, 2.0);
    vec4 wx = 2.0 - abs(offsets - fract(xy.x));
    vec4 wy = 2.0 - abs(offsets - fract(xy.y));
    float lit = 0.0;
    for (int y = 0; y < 4; ++y)
    {
        for (int x = 0; x < 4; ++x)
        {
            uint stored = depthAt(m, first + uvec2(x,y));
            lit += wx[x] * wy[y] * float(depth <= stored);
        }
    }
    return lit / 16.0;
}

// +X、-X、+Y、-Y、+Z、-Z。等距时优先 X，再 Y。
uint cubeFace(vec3 d)
{
    vec3 a = abs(d);
    uint axis = a.x >= max(a.y,a.z) ? 0u : (a.y >= a.z ? 1u : 2u);
    return 2u * axis + uint(d[axis] < 0.0);
}

float localVisibility(uint first, bool point, vec3 rel, vec3 normal, float nl, float nearZ)
{
    ShadowMap m = maps[first + (point ? cubeFace(rel) : 0u)];
    float z = dot(m.direction.xyz, rel);
    if (z <= nearZ)
    {
        return 1.0;
    }
    // 按接收点深度估算一个纹素的世界尺寸，偏移后重新选面和投影。
    float texel = 2.0 * z * m.direction.w / float(m.size);
    rel += normal * (texel * (0.5 + sqrt(max(0.0, 1.0-nl*nl))));
    if (point)
    {
        m = maps[first + cubeFace(rel)];
    }
    vec4 clip = perspectiveClip(m, rel);
    if (clip.w <= nearZ || clip.z > clip.w)
    {
        return 1.0;
    }
    float side = float(m.size);
    vec2 xy = (clip.xy / clip.w * 0.5 + 0.5) * side - 0.5;
    vec2 f = fract(xy);
    float sum = 0.0, weights = 0.0;
    // 双线性 PCF。跨面时按纹素中心方向在同一球面重新投影，使用目标面的前向深度。
    for (int i = 0; i < 4; ++i)
    {
        vec2 stepXY = vec2(i & 1, i >> 1);
        vec2 tap = floor(xy) + stepXY;
        ShadowMap target = m;
        float depth = clip.z / clip.w;
        if (any(lessThan(tap, vec2(0))) || any(greaterThanEqual(tap, vec2(side))))
        {
            if (!point)
            {
                continue;
            }
            vec2 uv = (tap + 0.5) * (2.0 / side) - 1.0;
            vec3 ray = m.direction.xyz + uv.x * m.xAxis.xyz + uv.y * m.yAxis.xyz;
            target = maps[first + cubeFace(ray)];
            vec4 other = perspectiveClip(target, normalize(ray) * length(rel));
            tap = clamp((other.xy / other.w * 0.5 + 0.5) * side, vec2(0), vec2(side-1.0));
            depth = other.z / other.w;
        }
        vec2 w = mix(1.0-f, f, stepXY);
        float weight = w.x * w.y;
        sum += weight * float(depth * 65535.0 <= float(depthAt(target,uvec2(tap))) + 1.5);
        weights += weight;
    }
    return weights > 0.0 ? sum / weights : 1.0;
}

float lightVisibility(LightData light, uint slot, vec3 p, vec3 normal, float nl)
{
    uint first = slot * viewStride + light.firstView;
    if (light.type == 0u)
    {
        return directionalVisibility(maps[first], p, normal, nl);
    }
    return localVisibility(first, light.viewCount == 6u, p - light.center.xyz, normal, nl, light.nearZ);
}

float shadowVisibility(LightData light, vec3 p, vec3 normal, float nl, inout uint change)
{
    float value = lightVisibility(light, shadowSlot, p, normal, nl);
    if (hasHistory != 0u)
    {
        float previous = lightVisibility(light, 1u-shadowSlot, p, normal, nl);
        change = uint(abs(previous-value)*255.0+0.5);
    }
    return value;
}
