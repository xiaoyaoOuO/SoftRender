#include "Common/Mesh.glsl"
#include "Common/Material.glsl"
#include "ShadowMap.glsl"

layout(push_constant) uniform ShadowPass {
    vec4 source;
    uint view;
} pass;

vec4 casterClip(ShadowMap m, vec3 world)
{
    if (pass.source.w != 0.0)
    {
        return perspectiveClip(m, world - pass.source.xyz);
    }
    vec2 xy = projectShadow(m, world) * (2.0 / float(m.size)) - 1.0;
    float z = dot(world, m.direction.xyz) * m.quantize.x + m.quantize.y;
    return vec4(xy, z / 65535.0, 1.0);
}

bool casts(Face face)
{
    // 地面不投射直接阴影，但需要向角色反射主光。
    return (pass.view == rsmView || instances[face.objectId].options.x != 0) &&
           alphaMode(face.materialId) != 2 && !skipMaterial(face.materialId);
}
