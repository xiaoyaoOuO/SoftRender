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
    if (pass.source.w != 0.0)
    {
        gl_Position = perspectiveClip(m, world - pass.source.xyz);
    }
    else
    {
        vec2 xy = projectShadow(m, world) * (2.0 / float(m.size)) - 1.0;
        float z = dot(world, m.direction.xyz) * m.quantize.x + m.quantize.y;
        gl_Position = vec4(xy, z / 65535.0, 1.0);
    }
    uv = texcoord(v);
    mat = face.materialId;
}
