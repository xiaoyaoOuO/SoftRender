#pragma once
#include <cstddef>
#include <memory>
#include <string>

#include <glm/glm.hpp>

#include "Color/Color.h"
#include "Utility/RenderCommon.h"

class Texture2D;

enum class AlphaMode
{
    Opaque,
    Mask,
    Blend
};

struct MaterialColors
{
    glm::vec3 albedo;
    glm::vec3 ambient;
    glm::vec3 specular;
    glm::vec3 emissive;
};

// 渲染材质：漫反射色 Kd（可叠加贴图 map_Kd）、环境色 Ka、高光 Ks 与光泽度 Ns。
// 贴图按“材质”绑定（不是按物体）：同一次模型加载里，不同材质可以各自持有不同贴图，
// 也可以共享同一张（多个材质引用同一个 shared_ptr）。
// 生命周期：贴图由材质以 shared_ptr 持有；VertexOut / Fragment 只保存非拥有指针。
class Material
{
public:
    static constexpr float DefaultIblRoughness = RenderCommon::Material::IblRoughness;

    Material() = default;
    explicit Material(const std::string& name);

    const std::string& GetName() const { return name; }
    void SetName(const std::string& newName) { name = newName; }

    const glm::vec3& GetAmbient() const { return ambient; }   // Ka
    const glm::vec3& GetDiffuse() const { return diffuse; }   // Kd
    const glm::vec3& GetSpecular() const { return specular; } // Ks
    const glm::vec3& GetEmissive() const { return emissive; } // Ke
    float GetShininess() const { return shininess; }          // Ns
    float GetRoughness() const { return Roughness; }
    float GetMetallic()  const { return Metallic; }
    AlphaMode GetAlphaMode() const { return alphaMode; }
    float GetOpacity() const { return opacity; }
    float GetAlphaCutoff() const { return alphaCutoff; }

    void SetAmbient(const glm::vec3& newAmbient) { ambient = newAmbient; }
    void SetDiffuse(const glm::vec3& newDiffuse) { diffuse = newDiffuse; }
    void SetSpecular(const glm::vec3& newSpecular) { specular = newSpecular; }
    void SetEmissive(const glm::vec3& newEmissive) { emissive = newEmissive; }
    void SetShininess(float newShininess) { shininess = newShininess; }
    void SetRoughness(float roughness);
    void SetMetallic(float metallic);
    void SetAlphaMode(AlphaMode mode) { alphaMode = mode; }
    void SetOpacity(float value);
    void SetAlphaCutoff(float value);

    // map_Kd 的原始声明（相对 .mtl 的路径），保留用于日志 / 调试；空 = 没有贴图声明。
    const std::string& GetDiffuseTexturePath() const { return diffuseTexturePath; }
    void SetDiffuseTexturePath(const std::string& newPath) { diffuseTexturePath = newPath; }

    // 绑定解码后的贴图（传 nullptr 表示解绑）；由模型加载器在解析完成后统一加载并绑定。
    void SetDiffuseTexture(std::shared_ptr<Texture2D> texture);
    // 非拥有指针，可直接放进 Fragment / VertexOut；返回 nullptr 表示该材质没有可用贴图。
    const Texture2D* GetDiffuseTexture() const { return diffuseTexture.get(); }
    bool HasDiffuseTexture() const;

    const std::string& GetOpacityTexturePath() const { return opacityTexturePath; }
    void SetOpacityTexturePath(const std::string& path) { opacityTexturePath = path; }
    const Texture2D* GetOpacityTexture() const { return opacityTexture.get(); }
    void SetOpacityTexture(std::shared_ptr<Texture2D> texture);
    const Texture2D* GetAlphaTexture() const;
    float ComputeAlpha(const glm::vec2& uv, float lod) const;

    // 漫反射基色 albedo
    glm::vec3 ComputeAlbedo(const glm::vec2& uv, float uvLod = 0.0f) const;
    // 高光颜色 specularColor
    glm::vec3 ComputeSpecular(const glm::vec2& uv, float uvLod = 0.0f) const;
    // 自发光颜色 emissiveColor
    glm::vec3 ComputeEmissive(const glm::vec2& uv, float uvLod = 0.0f) const;
    // 环境光颜色 ambientColor
    glm::vec3 ComputeAmbient(const glm::vec2& uv, float uvLod = 0.0f) const;
    MaterialColors ComputeColors(const glm::vec2& uv, float uvLod = 0.0f) const;

    // Kd -> 顶点色，量级是 [0, 1]。
    Color ToVertexColor() const;

private:
    std::string name;
    glm::vec3 ambient{1.0f, 1.0f, 1.0f};  // Ka
    glm::vec3 diffuse{1.0f, 1.0f, 1.0f};  // Kd
    glm::vec3 specular{1.0f, 1.0f, 1.0f}; // Ks
    glm::vec3 emissive{0.0f, 0.0f, 0.0f}; // Ke
    float shininess = 64.0f;               // Ns
    float Roughness = DefaultIblRoughness; //粗糙度
    float Metallic  = 1.0f;                //金属度
    AlphaMode alphaMode = AlphaMode::Opaque;
    float opacity = 1.0f;
    float alphaCutoff = 0.5f;
    std::string diffuseTexturePath;       // map_Kd 原始声明
    std::shared_ptr<Texture2D> diffuseTexture; // 解码后的贴图；空 = 无贴图或加载失败
    std::string opacityTexturePath;
    std::shared_ptr<Texture2D> opacityTexture;
};
