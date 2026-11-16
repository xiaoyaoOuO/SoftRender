#pragma once
#include <glm/glm.hpp>
#include <algorithm>
#include <cstdint>

enum class ColorFormat
{
    RGBA8888, // 32 位 RGBA，每个分量 8 位。
    ARGB8888, // 32 位 ARGB，每个分量 8 位。
    RGB888,   // 24 位 RGB，每个分量 8 位。
    BGR888,   // 24 位 BGR，每个分量 8 位。
    RGB565,   // 16 位 RGB，每个分量分别为 R:5 G:6 B:5。
    BGR565,   // 16 位 BGR，每个分量分别为 B:5 G:6 R:5。
};

class Color{
private:
    glm::vec3 color;     //线性空间颜色用于计算
    float alpha;
public:
    Color(float r, float g, float b, float a = 1.0f);
    Color(glm::vec3 linearColor, float alpha = 1.0f);
    Color();

    Color operator *(float scale) const;
    Color& operator *=(float scale)
    {
        *this = *this * scale;
        return *this;
    }

    Color operator +(const Color& other) const
    {
        Color result;
        result.color = glm::vec3(
            std::clamp(color.r + other.color.r, 0.f, 1.f),
            std::clamp(color.g + other.color.g, 0.f, 1.f),
            std::clamp(color.b + other.color.b, 0.f, 1.f)
        );
        result.alpha = std::min(static_cast<float>(alpha) + static_cast<float>(other.alpha), 1.0f);
        return result;
    }

    Color& operator +=(const Color& other)
    {
        *this = *this + other;
        return *this;
    }

    glm::u8vec4 getPixelColor(ColorFormat format) const;
    const glm::vec3& getLinearColor() const { return color; }
    float getAlpha() const { return alpha; }   
    
    static const Color Black;
    static const Color White;
    static const Color Red;
    static const Color Green;
    static const Color Blue;
};