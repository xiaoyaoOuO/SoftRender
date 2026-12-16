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

// 用余数修正硬件除法的末位误差，避免近共面深度竞争放大误差。
float quotient(float a, float b)
{
    precise float q = a / b;
    precise float corrected = q + fma(-b,q,a) / b;
    return corrected;
}

float edge(vec2 a, vec2 b, vec2 p)
{
    // 瘦长三角形的两项可能非常接近，禁止把其中一项融合成 FMA。
    precise float value = (b.x-a.x)*(p.y-a.y) - (b.y-a.y)*(p.x-a.x);
    return value;
}

// 共享边固定从同一端点求值，反向只取负号，避免两侧舍入后都认领边界。
bool ownsEdge(vec2 a, vec2 b, vec2 p, bool reverse)
{
    if (reverse) { vec2 tmp = a; a = b; b = tmp; }
    bool topLeft = a.y > b.y || (a.y == b.y && a.x < b.x);
    return topLeft ? edge(a,b,p) >= 0.0 : edge(b,a,p) < 0.0;
}
