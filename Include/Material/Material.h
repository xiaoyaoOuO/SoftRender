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

// 渲染材质：基色 Kd（可叠加贴图 map_Kd）、环境色 Ka、自发光 Ke，以及 PBR 的粗糙度与金属度。
// 贴图按“材质”绑定（不是按物体）：同一次模型加载里，不同材质可以各自持有不同贴图，
// 也可以共享同一张（多个材质引用同一个 shared_ptr）。
class Material
{
public:
    static constexpr float DefaultRoughness = RenderCommon::Material::DefaultRoughness;
    static constexpr float DefaultMetallic = RenderCommon::Material::DefaultMetallic;

    Material() = default;
    explicit Material(const std::string& name);

    const std::string& GetName() const { return name; }
    void SetName(const std::string& newName) { name = newName; }

    const glm::vec3& GetAmbient() const { return ambient; }   // Ka
    const glm::vec3& GetDiffuse() const { return diffuse; }   // Kd
    const glm::vec3& GetEmissive() const { return emissive; } // Ke
    float GetRoughness() const { return Roughness; }
    float GetMetallic()  const { return Metallic; }
    AlphaMode GetAlphaMode() const { return alphaMode; }
    float GetOpacity() const { return opacity; }
    float GetAlphaCutoff() const { return alphaCutoff; }

    void SetAmbient(const glm::vec3& newAmbient) { ambient = newAmbient; }
    void SetDiffuse(const glm::vec3& newDiffuse) { diffuse = newDiffuse; }
    void SetEmissive(const glm::vec3& newEmissive) { emissive = newEmissive; }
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
    const Texture2D* GetDiffuseTexture() const { return diffuseTexture.get(); }
    bool HasDiffuseTexture() const;
    bool RepeatsUv() const { return repeatUv; }
    void SetRepeatUv(bool repeat) { repeatUv = repeat; }

    const std::string& GetOpacityTexturePath() const { return opacityTexturePath; }
    void SetOpacityTexturePath(const std::string& path) { opacityTexturePath = path; }
    const Texture2D* GetOpacityTexture() const { return opacityTexture.get(); }
    void SetOpacityTexture(std::shared_ptr<Texture2D> texture);
    const Texture2D* GetAlphaTexture() const;

    // Kd -> 顶点色，量级是 [0, 1]。
    Color ToVertexColor() const;

private:
    std::string name;
    glm::vec3 ambient{1.0f, 1.0f, 1.0f};  // Ka
    glm::vec3 diffuse{1.0f, 1.0f, 1.0f};  // Kd
    glm::vec3 emissive{0.0f, 0.0f, 0.0f}; // Ke
    float Roughness = DefaultRoughness;   // 粗糙度
    float Metallic  = DefaultMetallic;    // 金属度
    AlphaMode alphaMode = AlphaMode::Opaque;
    bool repeatUv = false;
    float opacity = 1.0f;
    float alphaCutoff = 0.5f;
    std::string diffuseTexturePath;       // map_Kd 原始声明
    std::shared_ptr<Texture2D> diffuseTexture; // 解码后的贴图；空 = 无贴图或加载失败
    std::string opacityTexturePath;
    std::shared_ptr<Texture2D> opacityTexture;
};
