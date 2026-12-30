#ifndef SOFTRENDER_MATERIAL_GLSL
#define SOFTRENDER_MATERIAL_GLSL

struct MaterialData
{
    vec4 diffuseRoughness;
    vec4 ambientMetallic;
    vec4 emissiveOpacity;
    uint diffuseMap;
    uint alphaMap;
    uint mode; // 低两位为透明模式，第 2 位表示 UV 重复平铺。
    float cutoff;
};

layout(std430, binding = 2) readonly buffer Materials
{
    MaterialData materials[];
};

layout(std430, binding = 3) readonly buffer Textures
{
    float linearFromByte[256];
    float thresholds[256];
    uint bins[4097];
    uint words[];
} textures;

vec3 decodeColor(uint rgba)
{
    return vec3(textures.linearFromByte[rgba & 255u],
                textures.linearFromByte[(rgba >> 8) & 255u],
                textures.linearFromByte[(rgba >> 16) & 255u]);
}

uint encodeChannel(float value)
{
    float linear = clamp(value, 0.0, 1.0);
    uint code = textures.bins[uint(linear * 4096.0)];
    // 一个分箱最多跨越一个半码阈值，最后一步保留 sRGB8 四舍五入规则。
    return code + uint(linear >= textures.thresholds[code]);
}

uint encodeColor(vec3 linear)
{
    return encodeChannel(linear.r) | (encodeChannel(linear.g) << 8) |
           (encodeChannel(linear.b) << 16) | 0xff000000u;
}

vec4 readTexel(uint offset, uint format, uint index)
{
    uint i = offset + index;
    if (format == 0u)
    {
        uint rgba = textures.words[i];
        return vec4(decodeColor(rgba), float(rgba >> 24) * (1.0 / 255.0));
    }
    if (format == 1u)
    {
        return vec4(1.0, 1.0, 1.0, uintBitsToFloat(textures.words[i]));
    }
    i = offset + index * 4u;
    return uintBitsToFloat(uvec4(textures.words[i], textures.words[i + 1],
                                 textures.words[i + 2], textures.words[i + 3]));
}

vec4 sampleMip(uint header, vec2 uv, bool repeatUv)
{
    uvec2 size = uvec2(textures.words[header], textures.words[header + 1]);
    uint format = textures.words[header + 2];
    uint offset = textures.words[header + 3];
    vec2 pixel;
    uvec2 lo, hi;
    if (repeatUv)
    {
        // 用原始 UV 的导数选完层级后再平铺，边界两侧的纹素也参与双线性插值。
        pixel = fract(uv) * vec2(size) - 0.5;
        lo = uvec2(floor(pixel) + vec2(size)) % size;
        hi = (lo + 1u) % size;
    }
    else
    {
        pixel = clamp(uv * vec2(size) - 0.5, vec2(0), vec2(size) - 1.0);
        lo = uvec2(pixel);
        hi = min(lo + 1u, size - 1u);
    }
    vec2 f = fract(pixel);
    uint top = lo.y * size.x, bottom = hi.y * size.x;
    return mix(mix(readTexel(offset, format, top + lo.x), readTexel(offset, format, top + hi.x), f.x),
               mix(readTexel(offset, format, bottom + lo.x), readTexel(offset, format, bottom + hi.x), f.x), f.y);
}

vec4 sampleMap(uint header, vec2 uv, vec2 dx, vec2 dy, bool repeatUv)
{
    if (header == 0u)
    {
        return vec4(1);
    }
    // 遮罩和颜色贴图可以有不同分辨率，必须按各自的纹素尺寸计算 LOD。
    uvec2 size = uvec2(textures.words[header], textures.words[header + 1]);
    float footprint = max(length(dx * vec2(size)), length(dy * vec2(size)));
    float last = float(findMSB(max(size.x, size.y)));
    float lod = footprint > 1.0 ? min(log2(footprint), last) : 0.0;
    uint level = header + 4u * uint(lod);
    vec4 value = sampleMip(level, uv, repeatUv);
    if (fract(lod) > 0.0)
    {
        value = mix(value, sampleMip(level + 4u, uv, repeatUv), fract(lod));
    }
    return value;
}

uint alphaMode(uint matId) { return materials[matId].mode & 3u; }
bool repeatsUv(uint matId) { return (materials[matId].mode & 4u) != 0u; }
float alphaCutoff(uint matId) { return materials[matId].cutoff; }

vec3 sampleColor(uint matId, vec3 color, vec2 uv, vec2 dx, vec2 dy)
{
    return matId == 0u ? color : sampleMap(materials[matId].diffuseMap, uv, dx, dy, repeatsUv(matId)).rgb;
}

vec3 baseColor(uint matId, vec3 texel)
{
    return clamp(matId == 0u ? texel : materials[matId].diffuseRoughness.rgb * texel, 0.0, 1.0);
}

bool skipMaterial(uint matId)
{
    float opacity = materials[matId].emissiveOpacity.a;
    return (alphaMode(matId) == 2u && opacity == 0.0) ||
           (alphaMode(matId) == 1u && opacity < alphaCutoff(matId));
}

float sampleAlpha(uint matId, vec2 uv, vec2 dx, vec2 dy)
{
    if (alphaMode(matId) == 0u)
    {
        return 1.0;
    }
    float alpha = sampleMap(materials[matId].alphaMap, uv, dx, dy, repeatsUv(matId)).a;
    return clamp(materials[matId].emissiveOpacity.a * alpha, 0.0, 1.0);
}
#endif
