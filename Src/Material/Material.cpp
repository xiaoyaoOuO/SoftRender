#include "Material/Material.h"

#include <utility>

#include "Texture/Texture.h"

Material::Material(const std::string& materialName)
    : name(materialName)
{
}

void Material::SetDiffuseTexture(std::shared_ptr<Texture2D> texture)
{
    // 加载失败的贴图不应该留在材质里：IsValid() 为 false 时按“无贴图”处理，
    // 避免采样阶段每帧拿到洋红占位色。
    if (texture != nullptr && !texture->IsValid())
    {
        texture.reset();
    }
    diffuseTexture = std::move(texture);
}

bool Material::HasDiffuseTexture() const
{
    return diffuseTexture != nullptr && diffuseTexture->IsValid();
}

glm::vec3 Material::ComputeAlbedo(const glm::vec3& vertexColor, const glm::vec2& uv, float uvLod) const
{
    // 无贴图 / 贴图无效时退化为顶点色（Kd tint），保持旧管线行为。
    if (!HasDiffuseTexture())
    {
        return vertexColor;
    }
    // 有贴图时逐通道相乘：顶点色可以当作 tint，贴图提供细节。
    // uvLod > 0 时走 mip 三线性采样，避免贴图缩小时出现闪烁/摩尔纹。
    return vertexColor * diffuseTexture->Sample(uv, uvLod);
}

Color Material::ToVertexColor() const
{
    const glm::vec3 clamped = glm::clamp(diffuse, glm::vec3(0.0f), glm::vec3(1.0f));
    return Color(clamped, 1.0f);
}
