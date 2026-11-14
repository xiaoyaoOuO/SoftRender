#pragma once
#include <glm/glm.hpp>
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
    glm::u8vec3 color;
    uint8_t alpha;
public:
    Color(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255);
    Color(glm::u8vec3 color, uint8_t a = 255);
    Color(glm::u8vec4 pixelColor);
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
        result.color = glm::u8vec3(
            static_cast<uint8_t>(std::clamp(static_cast<int>(color.r) + static_cast<int>(other.color.r), 0, 255)),
            static_cast<uint8_t>(std::clamp(static_cast<int>(color.g) + static_cast<int>(other.color.g), 0, 255)),
            static_cast<uint8_t>(std::clamp(static_cast<int>(color.b) + static_cast<int>(other.color.b), 0, 255))
        );
        result.alpha = std::min(static_cast<int>(alpha) + static_cast<int>(other.alpha), 255);
        return result;
    }

    Color& operator +=(const Color& other)
    {
        *this = *this + other;
        return *this;
    }

    glm::u8vec4 getPixelColor(ColorFormat format) const;
    uint8_t getAlpha() const { return alpha; }   
    
    static const Color Black;
    static const Color White;
    static const Color Red;
    static const Color Green;
    static const Color Blue;
};