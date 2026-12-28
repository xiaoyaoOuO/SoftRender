struct ShadowMap {
    vec4 xAxis;
    vec4 yAxis;
    vec4 direction; // 正交 w 为纹素世界尺寸，透视 w 为半视场角正切
    vec2 quantize;
    uint offset, size;
};

#ifdef WRITE_SHADOW_MAP
layout(std430, binding = 8) buffer ShadowMaps { ShadowMap maps[]; };
#else
layout(std430, binding = 8) readonly buffer ShadowMaps { ShadowMap maps[]; };
#endif

vec2 projectShadow(ShadowMap m, vec3 position)
{
    return vec2(dot(position,m.xAxis.xyz)+m.xAxis.w,
                dot(position,m.yAxis.xyz)+m.yAxis.w);
}

// rel 是从灯心到世界坐标点的向量。正向深度作为 w，近、远平面分别映射到 0 和 1。
vec4 perspectiveClip(ShadowMap m, vec3 rel)
{
    float z = dot(m.direction.xyz, rel);
    return vec4(projectShadow(m, rel) / m.direction.w, z*m.quantize.x + m.quantize.y, z);
}
