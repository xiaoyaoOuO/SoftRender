#pragma once

#include <glm/glm.hpp>

class Color
{
public:
    Color() = default;
    Color(float r, float g, float b, float a = 1.0f);
    Color(glm::vec3 linearColor, float alpha = 1.0f);

    const glm::vec3& getLinearColor() const { return color; }
    float getAlpha() const { return alpha; }

    static const Color Black;
    static const Color White;
    static const Color Red;
    static const Color Green;
    static const Color Blue;

private:
    glm::vec3 color{0.0f};
    float alpha = 1.0f;
};
