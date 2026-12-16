#include "Light/Ltc.h"
#include "Objects/Light.h"
#include <algorithm>

namespace Ltc
{
Rectangle Prepare(const Light& light)
{
    Rectangle rect{};
    if (light.getType() != LightType::RectArea ||
        !light.enabled || light.getIntensity() == 0)
    {
        return rect;
    }

    const glm::mat4 model = light.GetModelMatrix();
    // 模型矩阵的平移列给出灯心。沿局部 X、Y 轴取半宽和半高，得到世界空间半边向量。
    // 按固定绕序组合 ±u 和 ±w，四角的顺序与法线 u×w 一致。
    rect.center = glm::dvec3(model[3]);
    rect.u = glm::dvec3(model[0]) * (0.5 * light.width);
    rect.w = glm::dvec3(model[1]) * (0.5 * light.height);
    rect.normal = glm::normalize(glm::cross(rect.u, rect.w));
    rect.corners[0] = rect.center - rect.u - rect.w;
    rect.corners[1] = rect.center + rect.u - rect.w;
    rect.corners[2] = rect.center + rect.u + rect.w;
    rect.corners[3] = rect.center - rect.u + rect.w;
    rect.radiance = light.getColor().getLinearColor() * light.getIntensity();
    rect.epsilon = 1e-6 * std::max(light.width, light.height);
    rect.twoSided = light.twoSided;
    rect.active = true;
    return rect;
}

}
