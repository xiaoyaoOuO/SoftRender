#pragma once
#include "glm/glm.hpp"
#include "Color/Color.h"
class Fragment{
private:
    glm::vec4 worldPosition = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f); //世界坐标
    glm::vec3 worldNormal = glm::vec3(0.0f, 0.0f, 1.0f);
    Color color = Color(255, 255, 255, 255);

public:
    // 默认构造：光照阶段可能需要在容器的 operator[] 等场景下默认构造片段。
    Fragment() = default;

    Fragment(glm::vec4 worldPosition, glm::vec3 worldNormal, Color color)
        : worldPosition(worldPosition), worldNormal(worldNormal), color(color) {}

    const glm::vec4& getWorldPosition() const { return worldPosition; }
    const glm::vec3& getWorldNormal() const { return worldNormal; }
    const Color& getColor() const { return color; }
};
