#include "Objects/Object.h"

#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

glm::mat4 Object::GetModelMatrix() const
{
    // 顶点先缩放，再绕物体原点旋转，最后平移到世界空间。
    glm::mat4 matrix = glm::translate(glm::mat4(1.0f), glm::vec3(position));
    matrix = glm::rotate(matrix, glm::radians(rotation.x), glm::vec3(1.0f, 0.0f, 0.0f));
    matrix = glm::rotate(matrix, glm::radians(rotation.y), glm::vec3(0.0f, 1.0f, 0.0f));
    matrix = glm::rotate(matrix, glm::radians(rotation.z), glm::vec3(0.0f, 0.0f, 1.0f));
    return glm::scale(matrix, scale);
}

void Object::SetScale(const glm::vec3& value)
{
    // 法线的逆转置和 TAA 重投影都需要可逆变换。过零时保留原来的符号。
    for (int axis = 0; axis < 3; ++axis)
    {
        scale[axis] = value[axis] == 0.0f ? std::copysign(0.0001f, scale[axis]) : value[axis];
    }
}
