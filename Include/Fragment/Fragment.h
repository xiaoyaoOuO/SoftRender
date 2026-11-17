#pragma once
#include "glm/glm.hpp"
#include "Color/Color.h"
#include <memory>

class Material; //前向声明：Fragment 只保存非拥有指针，不延长材质/贴图的生命周期。

class Fragment{
private:
    glm::vec4 worldPosition = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f); //世界坐标
    glm::vec3 worldNormal = glm::vec3(0.0f, 0.0f, 1.0f);
    glm::vec2 uv = glm::vec2(0.0f); //透视校正后的纹理坐标
    float uvLod = 0.0f; //三线性采样用的 mip 级别（由屏幕空间 UV 导数算出）
    std::shared_ptr<const Material> material = nullptr; //该片元所属三角形的材质；nullptr = 走顶点色路径
    Color color = Color(255, 255, 255, 255);

public:
    // 默认构造：光照阶段可能需要在容器的 operator[] 等场景下默认构造片段。
    Fragment() = default;

    Fragment(glm::vec4 worldPosition, glm::vec3 worldNormal, glm::vec2 uv, float uvLod,
             std::shared_ptr<const Material> material, Color color)
        : worldPosition(worldPosition)
        , worldNormal(worldNormal)
        , uv(uv)
        , uvLod(uvLod)
        , material(material)
        , color(color)
    {
    }

    const glm::vec4& getWorldPosition() const { return worldPosition; }
    const glm::vec3& getWorldNormal() const { return worldNormal; }
    const glm::vec2& getUv() const { return uv; }
    float getUvLod() const { return uvLod; }
    const Material* getMaterial() const { return material.get(); }
    const Color& getColor() const { return color; }
};
