#include "Color/Color.h"
#include <algorithm>
const Color Color::Black(0, 0, 0, 255);
const Color Color::White(255, 255, 255, 255);
const Color Color::Red(255, 0, 0, 255);
const Color Color::Green(0, 255, 0, 255);
const Color Color::Blue(0, 0, 255, 255);

Color::Color(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    color = glm::u8vec3(r, g, b);
    alpha = a;
}

Color::Color(glm::u8vec3 color, uint8_t a)
{
    this->color = color;
    this->alpha = a;
}

Color::Color(glm::u8vec4 pixelColor)
{
    color = glm::u8vec3(pixelColor.r, pixelColor.g, pixelColor.b);
    alpha = pixelColor.a;
}

Color::Color()
{
    color = glm::u8vec3(0, 0, 0);
    alpha = 255;
}

Color Color::operator*(float scale) const
{
    Color result;
    result.color = glm::u8vec3(
        static_cast<uint8_t>(std::clamp(static_cast<int>(color.r * scale), 0, 255)),
        static_cast<uint8_t>(std::clamp(static_cast<int>(color.g * scale), 0, 255)),
        static_cast<uint8_t>(std::clamp(static_cast<int>(color.b * scale), 0, 255))
    );
    result.alpha = this->alpha; // 保持 alpha 不变
    return result;
}

glm::u8vec4 Color::getPixelColor(ColorFormat format) const
{
    switch (format)
    {
    case ColorFormat::RGBA8888:
        return glm::u8vec4(color.r, color.g, color.b, alpha);
    case ColorFormat::ARGB8888:
        return glm::u8vec4(alpha, color.r, color.g, color.b);
    case ColorFormat::RGB888:
        return glm::u8vec4(color.r, color.g, color.b, 255);
    case ColorFormat::BGR888:
        return glm::u8vec4(color.b, color.g, color.r, 255);
    case ColorFormat::RGB565:
        // 16 位格式：各通道按自身位宽（R:5、G:6、B:5）量化，
        // 结果放进 8 位通道，由调用方负责移位打包成 16 位字。
        return glm::u8vec4(color.r >> 3, color.g >> 2, color.b >> 3, 255);
    case ColorFormat::BGR565:
        return glm::u8vec4(color.b >> 3, color.g >> 2, color.r >> 3, 255);
    }
    return glm::u8vec4(0, 0, 0, 255); // 不可达：switch 已覆盖全部格式。
}

