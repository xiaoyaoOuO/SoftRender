#include "Objects/Object.h"

#include "Material/Material.h"
#include <glm/gtc/matrix_transform.hpp>

Object::Object() : position(glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)), rotation(glm::vec3(0.0f, 0.0f, 0.0f)), scale(glm::vec3(1.0f, 1.0f, 1.0f))
{

}

Object::~Object()
{
}

void Object::GetWorldTriangles(std::vector<std::array<Vertex, 3>>& triangles, PthreadPool*) const
{
    triangles = getVertices();
}

glm::mat4 Object::GetModelMatrix() const
{
    // 顶点先缩放，再绕物体原点旋转，最后平移到世界空间。
    glm::mat4 matrix = glm::translate(glm::mat4(1.0f), glm::vec3(position));
    matrix = glm::rotate(matrix, glm::radians(rotation.x), glm::vec3(1.0f, 0.0f, 0.0f));
    matrix = glm::rotate(matrix, glm::radians(rotation.y), glm::vec3(0.0f, 1.0f, 0.0f));
    matrix = glm::rotate(matrix, glm::radians(rotation.z), glm::vec3(0.0f, 0.0f, 1.0f));
    return glm::scale(matrix, scale);
}

const Texture2D* Object::GetTriangleDiffuseTexture(std::size_t triangleIndex) const
{
    // 默认实现（基类虚函数）返回 nullptr，因此无材质的物体走顶点色路径。
    const Material* material = GetTriangleMaterial(triangleIndex);
    return (material != nullptr) ? material->GetDiffuseTexture() : nullptr;
}

void Object::SetPosition(const glm::vec4& newPosition)
{
    position = newPosition;
}

const glm::vec4& Object::GetPosition() const
{
    return position;
}

void Object::SetRotation(const glm::vec3& newRotation)
{
    rotation = newRotation;
}

const glm::vec3& Object::GetRotation() const
{
    return rotation;
}

void Object::SetScale(const glm::vec3& newScale)
{
    scale = newScale;
}

const glm::vec3& Object::GetScale() const
{
    return scale;
}
