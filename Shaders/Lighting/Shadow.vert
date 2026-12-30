#version 450
#extension GL_GOOGLE_include_directive : require
#include "Caster.glsl"

layout(location = 0) out vec2 uv;
layout(location = 1) flat out uint mat;

void main()
{
    Face face = faces[uint(gl_VertexIndex) / 3u];
    ShadowMap m = maps[pass.view];
    if (m.direction.w == 0.0 || !casts(face))
    {
        gl_Position = vec4(0, 0, -1, 1);
        return;
    }
    Vertex v = face.v[gl_VertexIndex % 3];
    vec3 world = (instances[face.objectId].model * v.position).xyz;
    gl_Position = casterClip(m, world);
    uv = texcoord(v);
    mat = face.materialId;
}
