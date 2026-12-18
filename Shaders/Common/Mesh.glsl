#include "Frame.glsl"

struct Vertex {
    vec4 position;
    vec4 normalU;
    vec4 colorV;
};

struct Face {
    Vertex v[3];
    uint objectId, materialId;
    uvec2 padding;
};
layout(std430, binding = 1) readonly buffer Mesh { Face faces[]; };

vec2 texcoord(Vertex v) { return vec2(v.normalU.w, v.colorV.w); }
