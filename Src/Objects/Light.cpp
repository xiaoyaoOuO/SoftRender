#include "Objects/Light.h"

Light::Light() : type(LightType::Point), color(Color::White), intensity(1.0f)
{
}

std::vector<std::array<Vertex, 3>> Light::getVertices() const
{
    return std::vector<std::array<Vertex, 3>>();
}
