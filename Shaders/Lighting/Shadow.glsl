#include "ShadowMap.glsl"

// D16 深度附件按原样复制，一个 32 位字含两个相邻纹素。
layout(std430, binding = 9) readonly buffer Depths { uint shadowDepth[]; };

uint depthAt(ShadowMap m, uvec2 xy)
{
    uint index = m.offset + xy.y * SHADOW_SIZE + xy.x;
    return (shadowDepth[index / 2u] >> (16u * (index & 1u))) & 65535u;
}

float visibility(ShadowMap m, vec3 p, vec3 normal, float nDotL)
{
    float texel = m.direction.w;
    if (texel == 0.0)
    {
        return 1.0;
    }
    vec2 rough = projectShadow(m,p);
    if (any(lessThan(rough,vec2(-13))) || any(greaterThanEqual(rough,vec2(SHADOW_SIZE+13))))
    {
        return 1.0;
    }
    float slope = sqrt(max(0.0,1.0-nDotL*nDotL)) / max(nDotL,0.05);
    p += normal * (min(1.0+1.5*slope,8.0)*texel);
    vec2 xy = projectShadow(m,p);
    if (any(lessThan(xy,vec2(5))) || any(greaterThanEqual(xy,vec2(SHADOW_SIZE-5))))
    {
        return 1.0;
    }
    float z = dot(m.direction.xyz,p)-0.6*texel;
    uint depth = uint(clamp(z*m.quantize.x+m.quantize.y+0.5,0.0,65535.0));
    uvec2 center = uvec2(xy);
    uint stored = depthAt(m,center);
    if (stored != 65535 && abs(int(depth)-int(stored)) <= int(20.0*texel*m.quantize.x+0.5))
    {
        return float(depth <= stored);
    }

    uint rotation = ((center.x*73856093u) ^ (center.y*19349663u)) & 15u;
    float angle = float(rotation)*(6.28318530718/16.0);
    float lit = 0;
    for (int i = 0; i < 8; ++i) {
        float phi = angle + float(i)*2.39996322973;
        vec2 tap = xy + 5.0*sqrt((i+0.5)/8.0)*vec2(cos(phi),sin(phi));
        lit += float(depth <= depthAt(m,uvec2(tap)));
    }
    return lit*0.125;
}

float shadowVisibility(uint light, vec3 p, vec3 normal, float nDotL, inout uint change)
{
    float value = visibility(maps[shadowSlot*lightCount+light],p,normal,nDotL);
    if (hasHistory != 0) {
        // 物体移动时拟合范围可能改变，两帧必须各用自己的投影。
        ShadowMap old = maps[(1-shadowSlot)*lightCount+light];
        float previous = visibility(old,p,normal,max(0.0,-dot(old.direction.xyz,normal)));
        change = uint(abs(previous-value)*255.0+0.5);
    }
    return value;
}
