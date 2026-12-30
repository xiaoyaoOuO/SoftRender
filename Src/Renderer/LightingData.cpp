#include "Renderer/LightingData.h"

#include "Color/Srgb.h"
#include "Common/Constants.h"
#include <cmath>
#include <iostream>
#include "Light/Ltc.h"
#include "Material/Material.h"
#include "Objects/Light.h"
#include "Texture/Environment.h"
#include "Texture/Texture.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>

namespace
{
using Word = std::uint32_t;
using Buffer = std::vector<Word>;

Word Allocate(Buffer& dst, std::size_t count)
{
    if (count > UINT32_MAX - dst.size())
    {
        throw std::length_error("Lighting data exceeds 32-bit buffer addressing");
    }
    const auto offset = static_cast<Word>(dst.size());
    dst.resize(dst.size() + count);
    return offset;
}

template<typename T>
void Append(Buffer& dst, const T& value)
{
    static_assert(std::is_trivially_copyable_v<T> && sizeof(T) % sizeof(Word) == 0);
    const auto offset = Allocate(dst, sizeof(T) / sizeof(Word));
    std::memcpy(dst.data() + offset, &value, sizeof(T));
}

struct MaterialData
{
    glm::vec4 diffuseRoughness, ambientMetallic, emissiveOpacity;
    Word diffuseMap, alphaMap, mode;
    float cutoff;
};
static_assert(sizeof(MaterialData) == 64 && offsetof(MaterialData, diffuseMap) == 48);
static_assert(sizeof(Srgb::Tables) == (256 + 256 + 4097) * sizeof(Word));

Word PackTexture(Buffer& dst, const Texture2D& texture)
{
    // 每级四个字依次记录宽、高、格式和像素起点。偏移相对于 sRGB 表之后的数组。
    constexpr Word base = sizeof(Srgb::Tables) / sizeof(Word);
    const Word header = Allocate(dst, 4 * texture.GetMipLevels().size());
    Word at = header;
    for (const auto& level : texture.GetMipLevels())
    {
        const Word format = !texture.HasColor() ? 1 : level.pixels.empty() ? 4 : 0;
        const auto count = std::size_t(level.width) * level.height;
        const Word start = Allocate(dst, count * (format == 4 ? 4 : 1));
        dst[at++] = level.width;
        dst[at++] = level.height;
        dst[at++] = format;
        dst[at++] = start - base;

        // 原图保留 sRGB8，缩小后的线性均值与遮罩保留 float 精度。
        Word* output = dst.data() + start;
        if (format == 1)
        {
            std::memcpy(output, level.alpha.data(), count * sizeof(float));
            continue;
        }
        for (std::size_t i = 0; i < count; ++i)
        {
            const float alpha = level.alpha.empty() ? 1.0f : level.alpha[i];
            if (format == 0)
            {
                const auto* rgb = level.pixels.data() + 3 * i;
                *output++ = rgb[0] | (Word(rgb[1]) << 8) | (Word(rgb[2]) << 16) | (Word(alpha * 255 + .5f) << 24);
            }
            else
            {
                for (int c = 0; c < 3; ++c)
                {
                    *output++ = std::bit_cast<Word>(level.linearPixels[i][c]);
                }
                *output++ = std::bit_cast<Word>(alpha);
            }
        }
    }
    return header - base;
}

struct EnvironmentData
{
    glm::uvec2 sky, diffuse, brdf; // 像素偏移、单面边长（0 表示不可用）
    glm::uvec2 specular[RenderCommon::Environment::SpecularLevels];
};
static_assert(sizeof(EnvironmentData) == 88 && offsetof(EnvironmentData, specular) == 24);

constexpr float ltcTable[][6] = {
#include "../../third_party/ltc/LtcGgxData.inl"
};
static_assert(sizeof(ltcTable) == 96 * 1024);

void PackEnvironment(Buffer& dst, const Environment* source)
{
    dst.clear();
    EnvironmentData header{};
    Append(dst, header);
    Append(dst, ltcTable);
    if (!source)
    {
        return;
    }
    const auto base = dst.size();
    const auto pack = [&]<int N>(const std::vector<glm::vec<N, float>>& pixels, int size)
    {
        const auto start = Allocate(dst, pixels.size() * N);
        Word i = start;
        for (const auto& pixel : pixels)
        {
            for (int c = 0; c < N; ++c)
            {
                dst[i++] = std::bit_cast<Word>(pixel[c]);
            }
        }
        return glm::uvec2(start - base, size);
    };
    const auto& diffuse = source->Diffuse();
    header.diffuse = pack(diffuse.texels, diffuse.size);
    if (source->HasSpecularIbl())
    {
        header.brdf = pack(source->Brdf(), RenderCommon::Environment::BrdfSize);
        for (std::size_t i = 0; i < source->Specular().size(); ++i)
        {
            const auto& level = source->Specular()[i];
            header.specular[i] = pack(level.texels, level.size);
        }
    }
    const auto& sky = source->SkyPixels();
    header.sky = glm::uvec2(Allocate(dst, sky.size()) - base, source->SkySize());
    std::copy(sky.begin(), sky.end(), dst.end() - sky.size());
    std::memcpy(dst.data(), &header, sizeof(header));
}

struct LightData
{
    Word type, enabled, twoSided;
    float epsilon;
    glm::vec4 center, direction, radiance, halfU, halfV;
    float range, innerCos, outerCos, nearZ;
    Word firstView, viewCount, size, padding;
};
static_assert(sizeof(LightData) == 128 && offsetof(LightData, center) == 16 &&
              offsetof(LightData, range) == 96 && offsetof(LightData, firstView) == 112);
static_assert(sizeof(ShadowMapData) == 64 && offsetof(ShadowMapData, quantize) == 48 &&
              offsetof(ShadowMapData, offset) == 56);

// 正交视图直接把世界坐标映射到纹素和 D16 深度，与相机和场景几何无关。
ShadowMapData DirectionalMap(const Light& light, Word size, Word offset, float padding)
{
    const auto basis = light.ShadowBasis();
    const float texel = 2.f * (light.shadowHalfSize + padding) / size;
    const auto axis = [&](glm::vec3 v) {
        return glm::vec4(v / texel, 0.5f * size - glm::dot(v, light.shadowCenter) / texel);
    };
    const float nearZ = glm::dot(basis[2], light.shadowCenter) + light.shadowMinZ - padding;
    const float scale = 65535.f / (light.shadowMaxZ - light.shadowMinZ + 2.f * padding);
    return {axis(basis[0]), axis(basis[1]), glm::vec4(basis[2], texel),
            {scale, -nearZ * scale}, offset, size};
}

ShadowMapData MakeView(const Light& light, Word face, Word size, Word offset)
{
    if (!light.IsLocal())
    {
        return DirectionalMap(light, size, offset, 0.f);
    }
    ShadowMapData map{};
    map.offset = offset;
    map.size = size;
    // 与片元选面的轴序一致。绘制和采样共用这组基向量，包括竖直方向的备用上轴。
    const bool point = light.getType() == LightType::Point;
    glm::vec3 d = light.getDirection();
    if (point)
    {
        d[face / 2] = face % 2 == 0 ? 1.f : -1.f;
    }
    const auto up = std::abs(d.y) > 0.99f ? glm::vec3(0,0,1) : glm::vec3(0,1,0);
    const auto x = glm::normalize(glm::cross(up, d));
    const float tangent = point ? 1.f : std::tan(glm::radians(light.outerDegrees));
    map.xAxis = glm::vec4(x, 0);
    map.yAxis = glm::vec4(glm::cross(d, x), 0);
    map.direction = glm::vec4(d, tangent);
    const float scale = light.range / (light.range - light.shadowNear);
    map.quantize = {scale, -light.shadowNear * scale};
    return map;
}
}

bool LightingData::UpdateLights(std::span<const Light> lights, float iblIntensity,
                                Word maxBufferBytes, Word maxSide, Word rsmSource)
{
    if (maxBufferBytes < 16 || lights.size() > (maxBufferBytes - 16ull) / sizeof(LightData))
    {
        throw std::length_error("Light table exceeds device limit");
    }
    auto& dst = pendingLights;
    dst.clear();
    views.clear();
    shadowPixels = 0;
    rsmLight = UINT32_MAX;
    const bool hasArea = std::any_of(lights.begin(), lights.end(), [](const Light& l) {
        return l.enabled && l.getType() == LightType::RectArea;
    });
    Append(dst, glm::uvec4(hasArea, std::bit_cast<Word>(iblIntensity), 0, 0));
    for (Word index = 0; index < lights.size(); ++index)
    {
        const auto& light = lights[index];
        LightData data{};
        data.type = static_cast<Word>(light.getType());
        data.enabled = light.enabled && light.IsValid();
        data.center = light.GetPosition();
        data.direction = glm::vec4(light.getDirection(), 0);
        data.radiance = glm::vec4(light.getColor().getLinearColor() * light.getIntensity(), 0);
        data.range = light.range;
        data.nearZ = light.shadowNear;
        data.innerCos = std::cos(glm::radians(light.innerDegrees));
        data.outerCos = std::cos(glm::radians(light.outerDegrees));
        if (light.getType() == LightType::Directional)
        {
            // 平行光没有灯位或面光源边长。复用这两个槽，让范围编辑参与灯表变化检测。
            data.center = glm::vec4(light.shadowCenter, light.shadowHalfSize);
            data.halfU = glm::vec4(light.shadowMinZ, light.shadowMaxZ, 0, 0);
        }
        else if (light.getType() == LightType::RectArea)
        {
            // 与编辑器轮廓共用矩形定义。
            const auto rect = Ltc::Prepare(light);
            data.enabled = data.enabled && rect.active;
            data.radiance = glm::vec4(rect.radiance, 0);
            data.twoSided = rect.twoSided;
            data.epsilon = static_cast<float>(rect.epsilon);
            data.direction = glm::vec4(rect.normal, 0);
            data.halfU = glm::vec4(rect.u, 0);
            data.halfV = glm::vec4(rect.w, 0);
        }
        const bool active = data.enabled && glm::any(glm::greaterThan(glm::vec3(data.radiance), glm::vec3(0)));
        // 直接阴影开关和分辨率不影响 RSM。指定光源关闭时不替换为其他灯。
        if (active && light.SupportsRsm() && rsmLight == UINT32_MAX &&
            (rsmSource == UINT32_MAX || rsmSource == index))
        {
            rsmLight = index;
            // 正交盒多留一个采样半径，聚光灯则复用直接阴影的完整透视光锥。
            rsmMap = light.getType() == LightType::Spot ? MakeView(light, 0, RSM_SIZE, 0) :
                                                        DirectionalMap(light, RSM_SIZE, 0, RSM_RADIUS);
        }
        if (active && light.getType() != LightType::RectArea && light.shadows)
        {
            const Word count = light.getType() == LightType::Point ? 6 : 1;
            const Word size = light.shadowSize;
            // 先以整灯为单位预检，两帧的字节上限也保证了纹素编号可用 uint 表示。
            const bool supported = (size == 512 || size == 1024 || (!light.IsLocal() && size == 2048)) &&
                size <= maxSide;
            if (supported && (shadowPixels + std::uint64_t(size) * size * count) * 4 <= maxBufferBytes &&
                (views.size() + count) * 2ull * sizeof(ShadowMapData) <= maxBufferBytes)
            {
                data.firstView = static_cast<Word>(views.size());
                data.viewCount = count;
                data.size = size;
                for (Word face = 0; face < count; ++face)
                {
                    views.push_back({MakeView(light, face, size, shadowPixels), index});
                    shadowPixels += size * size;
                }
            }
            else
            {
                // 同一盏灯持续超限时只报告一次，避免逐帧刷屏。
                const auto end = dst.size() + sizeof(LightData) / sizeof(Word);
                if (end > lightBuffer.size() ||
                    std::memcmp(lightBuffer.data() + dst.size(), &data, sizeof(data)) != 0)
                {
                    std::cerr << "Light " << index << ": shadows disabled ("
                              << (supported ? "storage buffer limit" : "unsupported shadow size") << ")\n";
                }
            }
        }
        Append(dst, data);
    }
    dst[2] = static_cast<Word>(views.size());
    if (lightBuffer == dst)
    {
        return false;
    }
    lightBuffer.swap(dst);
    return true;
}

void LightingData::Build(std::span<const Material* const> materials, const Environment* environment)
{
    auto& [materialBuffer, textures, environmentBuffer] = buffers;
    std::vector<const Texture2D*> maps;
    std::vector<std::uint64_t> ids;
    maps.reserve(2 * materials.size());
    ids.reserve(2 * materials.size());
    for (const auto* m : materials)
    {
        maps.push_back(m ? m->GetDiffuseTexture() : nullptr);
        maps.push_back(m ? m->GetAlphaTexture() : nullptr);
    }
    for (const auto* map : maps)
    {
        ids.push_back(map ? map->Revision() : 0);
    }

    textureChanged = ids != textureIds || textureOffsets.empty();
    if (textureChanged)
    {
        textures.clear();
        Append(textures, Srgb::tables);
        textures.push_back(0); // 偏移 0 代表未绑定贴图。
        textureOffsets.resize(ids.size());
        std::unordered_map<std::uint64_t, Word> offsets;
        for (std::size_t i = 0; i < maps.size(); ++i)
        {
            auto& offset = offsets[ids[i]];
            if (ids[i] && !offset)
            {
                offset = PackTexture(textures, *maps[i]);
            }
            textureOffsets[i] = offset;
        }
        textureIds = std::move(ids);
    }

    materialBuffer.clear();
    hasBlend = false;
    const Material fallback;
    for (std::size_t i = 0; i < materials.size(); ++i)
    {
        const Material& m = materials[i] ? *materials[i] : fallback;
        hasBlend |= m.GetAlphaMode() == AlphaMode::Blend && m.GetOpacity() > 0.0f;
        Append(materialBuffer, MaterialData{
            {m.GetDiffuse(), m.GetRoughness()}, {m.GetAmbient(), m.GetMetallic()},
            {m.GetEmissive(), m.GetOpacity()}, textureOffsets[2 * i], textureOffsets[2 * i + 1],
            static_cast<Word>(m.GetAlphaMode()) | (m.RepeatsUv() ? 4u : 0u), m.GetAlphaCutoff()});
    }

    const auto revision = environment ? environment->Revision() : 0;
    environmentChanged = revision != environmentId;
    if (environmentChanged)
    {
        PackEnvironment(environmentBuffer, environment);
        environmentId = revision;
    }
}
