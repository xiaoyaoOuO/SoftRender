#pragma once
#include "glm/glm.hpp"
#include "Color/Color.h"
class Fragment{
private:
    glm::vec4 worldPosition; //世界坐标
    glm::vec3 worldNormal;
    Color color;

public:
    Fragment(glm::vec4 worldPosition, glm::vec3 worldNormal, Color color)
        : worldPosition(worldPosition), worldNormal(worldNormal), color(color) {}

    Fragment(glm::vec4 worldPosition, glm::vec3 worldNormal, glm::u8vec4 pixelColor)
        : worldPosition(worldPosition), worldNormal(worldNormal), color(pixelColor) {}

    const glm::vec4& getWorldPosition() const { return worldPosition; }
    const glm::vec3& getWorldNormal() const { return worldNormal; }
    const Color& getColor() const { return color; }
};