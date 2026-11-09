#pragma once
#include "Vertex/Vertex.h"
#include <vector>
#include <array>
#include <glm/glm.hpp>


// World 可绘制对象的基类。物体拥有自己的模型变换，
// 并向外提供世界空间中的三角形供光栅化器使用。
class Object{
public:
    Object();
    virtual ~Object();

    virtual std::vector<std::array<Vertex, 3>> getVertices() const = 0;

    void SetPosition(const glm::vec4& newPosition);
    const glm::vec4& GetPosition() const;

    void SetRotation(const glm::vec3& newRotation);
    const glm::vec3& GetRotation() const;

    void SetScale(const glm::vec3& newScale);
    const glm::vec3& GetScale() const;

protected:
    glm::vec4 position;
    glm::vec3 rotation; //欧拉角，单位为度。
    glm::vec3 scale;
};