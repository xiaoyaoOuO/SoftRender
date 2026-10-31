#pragma once
#include <glm/glm.hpp>

class Camera
{

private:
    glm::vec3 position;
    glm::vec3 rotation;
    float fov;
    float aspectRatio;
    float nearPlane;
    float farPlane;
public:
    Camera();
    Camera(glm::vec3 position, glm::vec3 rotation, float fov, float aspectRatio, float nearPlane, float farPlane);
    ~Camera();

    glm::mat4 getViewMatrix() const;
    glm::mat4 getProjectionMatrix() const;
};