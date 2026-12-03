#pragma once
#include <glm/glm.hpp>

// 透视相机。旋转使用欧拉角表示，单位为度：
// rotation.x = 俯仰（pitch），rotation.y = 偏航（yaw），rotation.z = 滚转（roll）。
// 默认旋转 (0, 0, 0) 朝向 -Z 方向。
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
    glm::mat3 GetViewToWorldRotation() const;

    void SetPosition(const glm::vec3& newPosition);
    const glm::vec3& GetPosition() const;

    void SetRotation(const glm::vec3& newRotation);
    const glm::vec3& GetRotation() const;

    void SetAspectRatio(float newAspectRatio);
    float GetAspectRatio() const;
};
