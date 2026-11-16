#include "Color/Color.h"
#include <algorithm>
const Color Color::Black(0, 0, 0, 1.0f);
const Color Color::White(1.0f, 1.0f, 1.0f, 1.0f);
const Color Color::Red(1.0f, 0, 0, 1.0f);
const Color Color::Green(0, 1.0f, 0, 1.0f);
const Color Color::Blue(0, 0, 1.0f, 1.0f);

Color::Color(float r, float g, float b, float a)
{
    r = r>1.f ? r / 255.f : r;
    g = g>1.f ? g / 255.f : g;
    b = b>1.f ? b / 255.f : b;
    a = a>1.f ? a / 255.f : a;

    color = glm::vec3(r, g, b);
    alpha = a;
}

Color::Color(glm::vec3 linearColor, float alpha)
    : color(linearColor)
{
    if(alpha >1.f){
        alpha /= 255.f;
    }
    this->alpha = alpha;
}

Color::Color()
{
    color = glm::vec3(0, 0, 0);
    alpha = 1.0f;
}

Color Color::operator*(float scale) const
{
    Color result;
    result.color = glm::vec3(
        static_cast<float>(std::clamp(static_cast<float>(color.r) * scale, 0.f, 1.f)),
        static_cast<float>(std::clamp(static_cast<float>(color.g) * scale, 0.f, 1.f)),
        static_cast<float>(std::clamp(static_cast<float>(color.b) * scale, 0.f, 1.f))
    );
    result.alpha = this->alpha; // 保持 alpha 不变
    return result;
}

glm::u8vec4 Color::getPixelColor(ColorFormat format) const
{
    return glm::u8vec4(static_cast<uint8_t>(std::clamp(static_cast<int>(color.r * 255), 0, 255)),
                       static_cast<uint8_t>(std::clamp(static_cast<int>(color.g * 255), 0, 255)),
                       static_cast<uint8_t>(std::clamp(static_cast<int>(color.b * 255), 0, 255)),
                       static_cast<uint8_t>(std::clamp(static_cast<int>(alpha * 255), 0, 255)));
}

