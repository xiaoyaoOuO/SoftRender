// glm 1.1.0 通过实验性的 gtx 扩展提供 yawPitchRoll。
#define GLM_ENABLE_EXPERIMENTAL

#include "Camera/Camera.h"
#include "Utility/RenderCommon.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/euler_angles.hpp>

Camera::Camera(): position(glm::vec3(0.0f, 0.0f, 0.0f)), rotation(glm::vec3(0.0f, 0.0f, 0.0f)), fov(45.0f), aspectRatio(4.0f / 3.0f), nearPlane(0.1f), farPlane(100.0f)
{
}
Camera::Camera(glm::vec3 position, glm::vec3 rotation, float fov, float aspectRatio, float nearPlane, float farPlane)
    : position(position), rotation(rotation), fov(fov), aspectRatio(aspectRatio), nearPlane(nearPlane), farPlane(farPlane)
{
}
Camera::~Camera()
{
}

glm::mat4 Camera::getViewMatrix() const
{
    // 根据欧拉角（单位为度）构造相机的朝向，并沿得到的前向轴观察。
    // 当旋转为 (0, 0, 0) 时，这等价于一个朝向 -Z 的普通 lookAt。
    // 前向轴由旋转矩阵变换 (0, 0, -1) 得到，上方向由 (0, 1, 0) 得到。
    const glm::mat3 orientation = GetViewToWorldRotation();
    return glm::lookAt(position, position - orientation[2], orientation[1]);
}

glm::mat3 Camera::GetViewToWorldRotation() const
{
    return glm::mat3(glm::yawPitchRoll(glm::radians(rotation.y), glm::radians(rotation.x),
                                      glm::radians(rotation.z)));
}

glm::mat4 Camera::getProjectionMatrix() const
{
    return glm::perspective(glm::radians(fov), aspectRatio, nearPlane, farPlane);
}

void Camera::SetPosition(const glm::vec3& newPosition)
{
    position = newPosition;
}

const glm::vec3& Camera::GetPosition() const
{
    return position;
}

void Camera::SetRotation(const glm::vec3& newRotation)
{
    rotation = newRotation;
}

const glm::vec3& Camera::GetRotation() const
{
    return rotation;
}

void Camera::Move(float forwardInput, float rightInput, float upInput, float distance)
{
    if (distance == 0.0f)
    {
        return;
    }
    const glm::mat3 orientation = GetViewToWorldRotation();
    const glm::vec3 forward = -orientation[2];
    const glm::vec3 right = orientation[0];
    constexpr glm::vec3 worldUp(0.0f, 1.0f, 0.0f);

    const glm::vec3 direction = forward * forwardInput + right * rightInput + worldUp * upInput;
    const float lengthSquared = glm::dot(direction, direction);
    if (lengthSquared > 1e-8f)
    {
        position += (direction / std::sqrt(lengthSquared)) * distance;
    }
}

void Camera::Rotate(float yawDeltaDegrees, float pitchDeltaDegrees)
{
    rotation.y = std::remainder(rotation.y + yawDeltaDegrees, 360.0f);
    rotation.x = std::clamp(rotation.x + pitchDeltaDegrees,
                            -RenderCommon::Editor::CameraMaxPitchDegrees,
                            RenderCommon::Editor::CameraMaxPitchDegrees);
}

void Camera::SetAspectRatio(float newAspectRatio)
{
    // 非正的宽高比会使投影矩阵退化。
    aspectRatio = (newAspectRatio > 0.0f) ? newAspectRatio : 1.0f;
}

float Camera::GetAspectRatio() const
{
    return aspectRatio;
}
