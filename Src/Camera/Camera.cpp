#include "Camera.h"
#include <glm/gtc/matrix_transform.hpp>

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
    glm::mat4 viewModel = glm::lookAt(position, position + glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    return viewModel;
}

glm::mat4 Camera::getProjectionMatrix() const
{
    return glm::perspective(glm::radians(fov), aspectRatio, nearPlane, farPlane);
}