struct ShadowMap {
    vec4 xAxis;
    vec4 yAxis;
    vec4 direction; // w 是纹素世界尺寸，0 表示无有效投射者
    vec2 quantize;
    uint offset, padding;
};

layout(std430, binding = 8) buffer ShadowMaps { ShadowMap maps[]; };
layout(std430, binding = 9) buffer Depths { uint shadowDepth[]; };
layout(push_constant) uniform ShadowPass {
    vec4 direction;
    uint light, offset;
} pass;

vec2 projectShadow(ShadowMap m, vec3 position)
{
    return vec2(dot(position,m.xAxis.xyz)+m.xAxis.w,
                dot(position,m.yAxis.xyz)+m.yAxis.w);
}

bool casts(Face face)
{
    return instances[face.objectId].options.x != 0 &&
           alphaMode(face.materialId) != 2 && !skipMaterial(face.materialId);
}
