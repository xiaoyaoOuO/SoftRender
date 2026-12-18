#include "Renderer/LightingData.h"

#include "Color/Srgb.h"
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
};
static_assert(sizeof(LightData) == 96 && offsetof(LightData, center) == 16);

void PackLights(Buffer& dst, std::span<const Light> lights, float iblIntensity)
{
    dst.clear();
    if (lights.size() > UINT32_MAX)
    {
        throw std::length_error("Too many lights");
    }
    const bool hasArea = std::any_of(lights.begin(), lights.end(), [](const Light& l) {
        return l.enabled && l.getType() == LightType::RectArea;
    });
    Append(dst, glm::uvec4(hasArea, std::bit_cast<Word>(iblIntensity), 0, 0));
    for (const auto& light : lights)
    {
        LightData data{};
        data.type = static_cast<Word>(light.getType());
        data.enabled = light.enabled;
        data.center = light.GetPosition();
        data.direction = glm::vec4(light.getDirection(), 0);
        data.radiance = glm::vec4(light.getColor().getLinearColor() * light.getIntensity(), 0);
        if (light.getType() == LightType::RectArea)
        {
            // 与编辑器轮廓共用矩形定义。灯序保持不变，阴影仍按原下标索引。
            const auto rect = Ltc::Prepare(light);
            data.enabled = rect.active;
            data.radiance = glm::vec4(rect.radiance, 0);
            data.twoSided = rect.twoSided;
            data.epsilon = static_cast<float>(rect.epsilon);
            data.direction = glm::vec4(rect.normal, 0);
            data.halfU = glm::vec4(rect.u, 0);
            data.halfV = glm::vec4(rect.w, 0);
        }
        Append(dst, data);
    }
}
}

void LightingData::Build(std::span<const Material* const> materials, std::span<const Light> lights,
                         const Environment* environment, float iblIntensity)
{
    auto& [materialBuffer, textures, environmentBuffer, lightBuffer] = buffers;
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
            static_cast<Word>(m.GetAlphaMode()), m.GetAlphaCutoff()});
    }

    const auto revision = environment ? environment->Revision() : 0;
    environmentChanged = revision != environmentId;
    if (environmentChanged)
    {
        PackEnvironment(environmentBuffer, environment);
        environmentId = revision;
    }
    PackLights(lightBuffer, lights, iblIntensity);
}
