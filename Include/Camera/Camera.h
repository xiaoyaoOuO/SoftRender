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

    // 按相机局部前后/左右与世界竖直方向移动（合并后的方向会归一化）。
    void Move(float forwardInput, float rightInput, float upInput, float distance);
    // 增量调整偏航（yaw）与俯仰（pitch），单位为度；俯仰会被钳制在 [-89°, 89°]。
    void Rotate(float yawDeltaDegrees, float pitchDeltaDegrees);

    void SetAspectRatio(float newAspectRatio);
    float GetAspectRatio() const;
};
