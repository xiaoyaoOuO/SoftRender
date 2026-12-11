#include "Material/Material.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "Texture/Texture.h"

Material::Material(const std::string& materialName)
    : name(materialName)
{
}

void Material::SetRoughness(float roughness)
{
    Roughness = std::isnan(roughness) ? DefaultIblRoughness : std::clamp(roughness, 0.0f, 1.0f);
}

void Material::SetMetallic(float metallic)
{
    // 金属度约束在 [0, 1]：NaN / 越界值会让 IBL 的金属-电介质混合失去意义。
    Metallic = std::isnan(metallic) ? 1.0f : std::clamp(metallic, 0.0f, 1.0f);
}

void Material::SetOpacity(float value)
{
    opacity = std::isnan(value) ? 1.0f : std::clamp(value, 0.0f, 1.0f);
}

void Material::SetAlphaCutoff(float value)
{
    alphaCutoff = std::isnan(value) ? 0.5f : std::clamp(value, 0.0f, 1.0f);
}

void Material::SetDiffuseTexture(std::shared_ptr<Texture2D> texture)
{
    // 加载失败的贴图不应该留在材质里：IsValid() 为 false 时按“无贴图”处理，
    // 避免采样阶段每帧拿到洋红占位色。
    if (texture != nullptr && !texture->HasColor())
    {
        texture.reset();
    }
    diffuseTexture = std::move(texture);
}

bool Material::HasDiffuseTexture() const
{
    return diffuseTexture != nullptr && diffuseTexture->HasColor();
}

void Material::SetOpacityTexture(std::shared_ptr<Texture2D> texture)
{
    opacityTexture = texture && texture->HasAlpha() ? std::move(texture) : nullptr;
}

const Texture2D* Material::GetAlphaTexture() const
{
    if (opacityTexture && opacityTexture->HasAlpha())
    {
        return opacityTexture.get();
    }
    return diffuseTexture && diffuseTexture->HasAlpha() ? diffuseTexture.get() : nullptr;
}

float Material::ComputeAlpha(const glm::vec2& uv, float lod) const
{
    const Texture2D* texture = GetAlphaTexture();
    return std::clamp(opacity * (texture ? texture->SampleAlpha(uv, lod) : 1.0f), 0.0f, 1.0f);
}

glm::vec3 Material::ComputeAlbedo(const glm::vec2& uv, float uvLod) const
{
    const glm::vec3 kd = glm::clamp(diffuse, 0.0f, 1.0f);
    return HasDiffuseTexture() ? kd * diffuseTexture->SampleLinear(uv, uvLod) : kd;
}

glm::vec3 Material::ComputeAmbient(const glm::vec2& uv, float uvLod) const
{
    const glm::vec3 ka = glm::clamp(ambient, 0.0f, 1.0f);
    return HasDiffuseTexture() ? ka * diffuseTexture->SampleLinear(uv, uvLod) : ka;
}

glm::vec3 Material::ComputeSpecular(const glm::vec2 &uv, float uvLod) const
{
    const glm::vec3 ks = glm::clamp(specular, 0.0f, 1.0f);
    return HasDiffuseTexture() ? ks * diffuseTexture->SampleLinear(uv, uvLod) : ks;
}

glm::vec3 Material::ComputeEmissive(const glm::vec2 &uv, float uvLod) const
{
    const glm::vec3 ke = glm::clamp(emissive, 0.0f, 1.0f);
    return HasDiffuseTexture() ? ke * diffuseTexture->SampleLinear(uv, uvLod) : ke;
}

MaterialColors Material::ComputeColors(const glm::vec2& uv, float uvLod) const
{
    if (HasDiffuseTexture())
    {
        const glm::vec3 texel = diffuseTexture->SampleLinear(uv, uvLod);
        return {
            diffuse * texel,
            ambient * texel,
            specular * texel,
            emissive * texel
        };
    }
    return {
        diffuse,
        ambient,
        specular,
        emissive
    };
}

Color Material::ToVertexColor() const
{
    const glm::vec3 clamped = glm::clamp(diffuse, glm::vec3(0.0f), glm::vec3(1.0f));
    return Color(clamped, 1.0f);
}
