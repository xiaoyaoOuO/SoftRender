#include "Color/Color.h"

namespace
{
float NormalizeChannel(float value)
{
    return value > 1.0f ? value / 255.0f : value;
}
}

const Color Color::Black(0, 0, 0);
const Color Color::White(1, 1, 1);
const Color Color::Red(1, 0, 0);
const Color Color::Green(0, 1, 0);
const Color Color::Blue(0, 0, 1);

Color::Color(float r, float g, float b, float a)
    : Color(glm::vec3(NormalizeChannel(r), NormalizeChannel(g), NormalizeChannel(b)), a)
{
}

// 向量构造接收线性 RGB，保留大于 1 的通道。
Color::Color(glm::vec3 linearColor, float alpha)
    : color(linearColor), alpha(NormalizeChannel(alpha))
{
}

