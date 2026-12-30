// 每个 2×2 区域保存一个接收点。六个 32 位字与 SSDO_WORDS 对齐。
struct SsdoSample
{
    uint object;
    float depth;
    uint guide; // 高 16 位为法线，低两位为接收点在 2×2 块内的坐标
    uint visibilityRG, visibilityB_bounceR, bounceGB;
};

layout(binding = 15) uniform sampler2D radianceDepth;
layout(binding = 16) uniform usampler2D surfaceChange;

vec3 guideNormal(uint bits)
{
    vec3 n = vec3((uvec3(bits) >> uvec3(16,21,26)) & 31u);
    return normalize(n - (giMode == 2u ? 15.0 : 15.5));
}

uvec2 ssdoSize()
{
    return (uvec2(width, height) + 1u) / 2u;
}

// 前半段存原始采样，后半段存滤波结果，避免同一轮读写邻居。
uint filteredOffset()
{
    return ssdoSize().x * ssdoSize().y;
}

float surfaceWeight(vec3 n, float depth, SsdoSample tap)
{
    float dz = abs(tap.depth - depth) / max(1.0 - depth, 1e-5);
    return (1.0 - smoothstep(0.01, 0.04, dz)) * smoothstep(0.8, 0.98, dot(n, guideNormal(tap.guide)));
}

void accumulate(SsdoSample tap, float weight, inout vec3 visibility, inout vec3 bounce)
{
    vec2 middle = unpackHalf2x16(tap.visibilityB_bounceR);
    visibility += vec3(unpackHalf2x16(tap.visibilityRG), middle.x) * weight;
    bounce += vec3(middle.y, unpackHalf2x16(tap.bounceGB)) * weight;
}

SsdoSample packSample(uint object, float depth, uint guide, vec3 visibility, vec3 bounce)
{
    return SsdoSample(object, depth, guide, packHalf2x16(visibility.rg),
                      packHalf2x16(vec2(visibility.b, bounce.r)), packHalf2x16(bounce.gb));
}
