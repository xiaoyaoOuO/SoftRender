#include "Objects/Plane.h"
#include "Utility/RenderCommon.h"

#include <glm/gtc/matrix_transform.hpp>

Plane::Plane() : Plane(Color(RenderCommon::World::PLANE_COLOR))
{
}

Plane::Plane(const Color& planeColor) : color(planeColor)
{
}

Plane::~Plane() = default;

std::vector<std::array<Vertex, 3>> Plane::getVertices() const
{
    // 模型矩阵：平移 -> 旋转（X、Y、Z）-> 缩放。与 Triangle / Model 保持一致，
    // 因此旋转是绕物体自身原点（平面中心）进行的。
    glm::mat4 modelMatrix = glm::mat4(1.0f);
    modelMatrix = glm::translate(modelMatrix, glm::vec3(position));
    modelMatrix = glm::rotate(modelMatrix, glm::radians(rotation.x), glm::vec3(1.0f, 0.0f, 0.0f));
    modelMatrix = glm::rotate(modelMatrix, glm::radians(rotation.y), glm::vec3(0.0f, 1.0f, 0.0f));
    modelMatrix = glm::rotate(modelMatrix, glm::radians(rotation.z), glm::vec3(0.0f, 0.0f, 1.0f));
    modelMatrix = glm::scale(modelMatrix, scale);

    // 法线矩阵：逆转置的 3x3 部分；整帧只算一次。
    const glm::mat3 normalMatrix = glm::mat3(glm::transpose(glm::inverse(modelMatrix)));
    const glm::vec3 worldNormal = glm::normalize(normalMatrix * glm::vec3(0.0f, 1.0f, 0.0f));

    const auto makeVertex = [&](const glm::vec4& localPosition, const glm::vec2& uv) {
        return Vertex(modelMatrix * localPosition, worldNormal, uv, color);
    };

    // 单位矩形（[-0.5, 0.5]^2）的四个角；三角形绕序保证法线朝 +Y。
    const Vertex v0 = makeVertex(glm::vec4(-0.5f, 0.0f, -0.5f, 1.0f), glm::vec2(0.0f, 1.0f));
    const Vertex v1 = makeVertex(glm::vec4(0.5f, 0.0f, -0.5f, 1.0f), glm::vec2(1.0f, 1.0f));
    const Vertex v2 = makeVertex(glm::vec4(0.5f, 0.0f, 0.5f, 1.0f), glm::vec2(1.0f, 0.0f));
    const Vertex v3 = makeVertex(glm::vec4(-0.5f, 0.0f, 0.5f, 1.0f), glm::vec2(0.0f, 0.0f));

    return {
        std::array<Vertex, 3>{v0, v2, v1},
        std::array<Vertex, 3>{v0, v3, v2},
    };
}
