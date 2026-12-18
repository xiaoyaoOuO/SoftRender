struct ShadowMap {
    vec4 xAxis;
    vec4 yAxis;
    vec4 direction; // w 是纹素世界尺寸，0 表示无有效投射者
    vec2 quantize;
    uint offset, padding;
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
