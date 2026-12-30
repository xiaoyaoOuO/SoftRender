// RGBA32_UINT 的四个通道依次为表面号、材质号、NDC 深度位模式和法线 xy。
layout(binding = 16) uniform usampler2D surface;

// 主光照输出 RGB32 和标记，Resolve 逐像素读完后原位改写为 Common/Pixels.glsl 的 Pixel。
layout(std430, binding = 10) buffer Scene { uvec4 scene[]; };
// 第一段为 RGB16F 入射光或反弹源、5:5:5 引导法线和有效位。仅 SSDO 追加第二段漫反射 IBL。
layout(std430, binding = 15) buffer GiSources { uvec2 sources[]; };

vec3 unpackRgb(uvec2 value)
{
    return vec3(unpackHalf2x16(value.x), unpackHalf2x16(value.y).x);
}

// 相机使用透视投影，逆变换后的 1/w 即沿视线前向轴递增的线性视深。
vec4 reconstruct(ivec2 xy, float depth)
{
    vec2 ndc = (vec2(xy) + 0.5) * (2.0 / vec2(width, height)) - 1.0;
    vec4 p = inverseViewProjection * vec4(ndc.x, -ndc.y, depth, 1);
    return vec4(p.xyz, 1.0) / p.w;
}
