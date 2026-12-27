#define GLM_ENABLE_EXPERIMENTAL
#include "Objects/Object.h"

#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/euler_angles.hpp>

void Object::SetRotation(const glm::vec3& degrees)
{
    // 兼容原来的 Rx * Ry * Rz，作用到列向量时先绕 Z 转。
    inspectorDegrees = degrees;
    const auto angles = glm::radians(degrees);
    const auto qx = glm::angleAxis(angles.x, glm::vec3(1, 0, 0));
    const auto qy = glm::angleAxis(angles.y, glm::vec3(0, 1, 0));
    const auto qz = glm::angleAxis(angles.z, glm::vec3(0, 0, 1));
    orientation = glm::normalize(qx * qy * qz);
}

void Object::SetOrientation(const glm::quat& value)
{
    orientation = glm::normalize(value);
    // 欧拉角仅供 Inspector 显示，后续拖动直接从四元数开始。
    glm::vec3 angles;
    glm::extractEulerAngleXYZ(glm::mat4_cast(orientation), angles.x, angles.y, angles.z);
    inspectorDegrees = glm::degrees(angles);
}

glm::mat4 Object::GetModelMatrix() const
{
    // 顶点先缩放，再绕物体原点旋转，最后平移到世界空间。
    const auto translation = glm::translate(glm::mat4(1.0f), glm::vec3(position));
    return glm::scale(translation * glm::mat4_cast(orientation), scale);
}

void Object::SetScale(const glm::vec3& value)
{
    // 法线的逆转置和 TAA 重投影都需要可逆变换。过零时保留原来的符号。
    for (int axis = 0; axis < 3; ++axis)
    {
        scale[axis] = value[axis] == 0.0f ? std::copysign(0.0001f, scale[axis]) : value[axis];
    }
}
