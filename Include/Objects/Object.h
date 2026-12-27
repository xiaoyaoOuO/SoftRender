#pragma once

#include "Vertex/Vertex.h"
#include <array>
#include <cstdint>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <span>

class Material;

// 网格归场景对象所有，变换和材质调整不改变局部三角形的存储。
struct MeshView
{
    std::span<const std::array<Vertex, 3>> triangles;
    std::span<const std::shared_ptr<Material>> materials{};
    std::span<const std::uint32_t> materialIndices{};
};

class Object
{
public:
    virtual ~Object() = default;
    virtual MeshView GetLocalMesh() const { return {}; }
    virtual bool CastsShadow() const { return true; }
    glm::mat4 GetModelMatrix() const;

    void SetPosition(const glm::vec4& value) { position = value; }
    const glm::vec4& GetPosition() const { return position; }
    void SetOrientation(const glm::quat& value);
    const glm::quat& GetOrientation() const { return orientation; }
    void SetRotation(const glm::vec3& degrees);
    const glm::vec3& GetRotation() const { return inspectorDegrees; }
    void SetScale(const glm::vec3& value);
    const glm::vec3& GetScale() const { return scale; }

private:
    glm::vec4 position{0, 0, 0, 1};
    glm::quat orientation{1, 0, 0, 0};
    glm::vec3 inspectorDegrees{0}; // 保留面板输入的角度，避免拖过 90° 时数值跳回另一组等价角。
    glm::vec3 scale{1};
};
