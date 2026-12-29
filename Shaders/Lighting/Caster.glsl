#include "Common/Mesh.glsl"
#include "Common/Material.glsl"
#include "ShadowMap.glsl"

layout(push_constant) uniform ShadowPass {
    vec4 source;
    uint view;
} pass;

bool casts(Face face)
{
    // 地面不投射直接阴影，但需要向角色反射主光。
    return (pass.view == rsmView || instances[face.objectId].options.x != 0) &&
           alphaMode(face.materialId) != 2 && !skipMaterial(face.materialId);
}
