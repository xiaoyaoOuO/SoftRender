#include "Common/Mesh.glsl"
#include "Common/Material.glsl"
#include "ShadowMap.glsl"

layout(push_constant) uniform ShadowPass {
    vec4 direction;
    uint light, offset;
} pass;

bool casts(Face face)
{
    return instances[face.objectId].options.x != 0 &&
           alphaMode(face.materialId) != 2 && !skipMaterial(face.materialId);
}
