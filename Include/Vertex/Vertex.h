#pragma once
#include "Color/Color.h"
#include <glm/glm.hpp>

class Vertex
{
public:
    Vertex() = default;
    Vertex(glm::vec4 position, glm::vec3 normal, glm::vec2 uv, Color color);

    const glm::vec4& getPosition() const { return position; }
    const glm::vec3& getNormal() const { return normal; }
    const glm::vec2& getUv() const { return uv; }
    const Color& getColor() const { return color; }

private:
    glm::vec4 position{0, 0, 0, 1};
    glm::vec3 normal{0, 0, 1};
    glm::vec2 uv{0};
    Color color{1, 1, 1};
};
