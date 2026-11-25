#include "Objects/Light.h"

Light::Light()
    : type(LightType::Point), direction(0.0f, -1.0f, 0.0f), color(Color::White), intensity(1.0f)
{
}

std::vector<std::array<Vertex, 3>> Light::getVertices() const
{
    return std::vector<std::array<Vertex, 3>>();
}

glm::vec3 Light::getDirection() const
{
    switch (type)
    {
    case LightType::Directional:
        return glm::normalize(direction);
    case LightType::Point:
        return glm::vec3(0.0f, 0.0f, 0.0f); // 点光源没有固定方向
    case LightType::Spot:
        return glm::normalize(direction);
    default:
        return glm::vec3(0.0f, 0.0f, 0.0f);
    }
}
