#pragma once

#include <glm/glm.hpp>
#include <memory>
#include <span>

class Object;
struct SceneObject;

struct PickHit
{
    std::shared_ptr<Object> object;
    glm::vec3 point{};
};

// 两端为鼠标在近、远裁剪面上的世界坐标。未命中时 object 为空。
PickHit PickObject(std::span<const SceneObject> objects, const glm::vec3& nearPoint, const glm::vec3& farPoint);
