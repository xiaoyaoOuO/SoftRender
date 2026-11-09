// glm 1.1.0 通过实验性的 gtx 扩展提供 yawPitchRoll。
#define GLM_ENABLE_EXPERIMENTAL

#include "Camera/Camera.h"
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
    const glm::mat4 orientation = glm::yawPitchRoll(
        glm::radians(rotation.y), // 绕 Y 轴的偏航角
        glm::radians(rotation.x), // 绕 X 轴的俯仰角
        glm::radians(rotation.z)); // 绕 Z 轴的滚转角
    const glm::vec3 forward = glm::vec3(orientation * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
    const glm::vec3 up = glm::vec3(orientation * glm::vec4(0.0f, 1.0f, 0.0f, 0.0f));
    return glm::lookAt(position, position + forward, up);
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

void Camera::SetAspectRatio(float newAspectRatio)
{
    // 非正的宽高比会使投影矩阵退化。
    aspectRatio = (newAspectRatio > 0.0f) ? newAspectRatio : 1.0f;
}

float Camera::GetAspectRatio() const
{
    return aspectRatio;
}
