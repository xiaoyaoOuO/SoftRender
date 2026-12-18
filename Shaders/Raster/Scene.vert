#version 450
#extension GL_GOOGLE_include_directive : require
#include "Common/Mesh.glsl"
#include "Common/Material.glsl"

layout(location = 0) out vec3 position;
layout(location = 1) out vec3 normal;
layout(location = 2) noperspective out vec3 color;
layout(location = 3) out vec2 uv;
layout(location = 4) flat out uvec3 ids;

void main()
{
    uint face = uint(gl_VertexIndex) / 3u;
    uint mat = faces[face].materialId;
    // 两次绘制共用原始面序。实例 0 写实体深度，实例 1 只收集可见的透明片元。
    if ((alphaMode(mat) == 2u) != (gl_InstanceIndex == 1) || skipMaterial(mat))
    {
        gl_Position = vec4(0, 0, -1, 1);
        return;
    }

    uint object = faces[face].objectId;
    Vertex v = faces[face].v[gl_VertexIndex % 3];
    vec4 world = instances[object].model * v.position;
    vec4 clip = viewProjection * world;
    // 相机和 TAA 沿用 OpenGL 的 NDC。这里转到 Vulkan 的向下 Y 和 [0,w] 深度。
    gl_Position = vec4(clip.x, -clip.y, 0.5 * (clip.z + clip.w), clip.w);
    position = world.xyz;
    vec3 n = mat3(instances[object].normalMatrix) * v.normalU.xyz;
    normal = dot(n, n) > 0.0 ? normalize(n) : vec3(0);
    color = v.colorV.rgb;
    uv = texcoord(v);
    ids = uvec3(mat, object + 1u, face);
}
