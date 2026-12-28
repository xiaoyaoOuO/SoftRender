#include "Objects/Light.h"
#include <cmath>

Light::Light()
    : type(LightType::Point), direction(0.0f, -1.0f, 0.0f), color(Color::White), intensity(1.0f)
{
}

void Light::setType(LightType newType)
{
    if (type != newType)
    {
        type = newType;
        shadowSize = type == LightType::Point ? 512 : 1024;
    }
}

glm::vec3 Light::getDirection() const
{
    if (type == LightType::Directional || type == LightType::Spot)
    {
        const float length2 = glm::dot(direction, direction);
        if (std::isfinite(length2) && length2 > 1e-8f)
        {
            return glm::normalize(direction);
        }
    }
    return glm::vec3(0);
}

bool Light::IsValid() const
{
    const auto rgb = color.getLinearColor() * intensity;
    const glm::vec3 p(GetPosition());
    if (!std::isfinite(intensity) || intensity < 0 ||
        !std::isfinite(rgb.x) || !std::isfinite(rgb.y) || !std::isfinite(rgb.z) ||
        !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
    {
        return false;
    }
    if ((type == LightType::Spot || type == LightType::Directional) && getDirection() == glm::vec3(0))
    {
        return false;
    }
    if (IsLocal() && !(shadowNear > 0 && shadowNear < range && std::isfinite(range)))
    {
        return false;
    }
    // 余弦在 float 下也必须可区分，避免 smoothstep 的两个边界重合。
    return type != LightType::Spot ||
        (innerDegrees >= 0 && innerDegrees < outerDegrees && outerDegrees < 90 &&
         std::cos(glm::radians(innerDegrees)) > std::cos(glm::radians(outerDegrees)));
}
