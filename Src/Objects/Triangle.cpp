#include "Objects/Triangle.h"
#include <glm/gtc/matrix_transform.hpp>

std::vector<std::array<Vertex, 3>> Triangle::getVertices() const
{
    std::vector<std::array<Vertex, 3>> vertices;

    // 模型矩阵：平移 -> 旋转（X、Y、Z）-> 缩放。按此顺序构建，
    // 意味着旋转是绕物体自身的原点进行的。
    glm::mat4 modelMatrix = glm::mat4(1.0f);
    modelMatrix = glm::translate(modelMatrix, glm::vec3(position));
    modelMatrix = glm::rotate(modelMatrix, glm::radians(rotation.x), glm::vec3(1.0f, 0.0f, 0.0f));
    modelMatrix = glm::rotate(modelMatrix, glm::radians(rotation.y), glm::vec3(0.0f, 1.0f, 0.0f));
    modelMatrix = glm::rotate(modelMatrix, glm::radians(rotation.z), glm::vec3(0.0f, 0.0f, 1.0f));
    modelMatrix = glm::scale(modelMatrix, scale);

    Vertex transformedV1 = v1 * modelMatrix;
    Vertex transformedV2 = v2 * modelMatrix;
    Vertex transformedV3 = v3 * modelMatrix;

    transformedV1.setWorldPosition(transformedV1.getPosition());
    transformedV2.setWorldPosition(transformedV2.getPosition());
    transformedV3.setWorldPosition(transformedV3.getPosition());

    vertices.push_back({ transformedV1, transformedV2, transformedV3 });
    return vertices;
}

Triangle::Triangle(Vertex v1, Vertex v2, Vertex v3) : v1(v1), v2(v2), v3(v3)
{
}

Triangle::~Triangle()
{
}