#include "Objects/Plane.h"
#include "Utility/RenderCommon.h"

Plane::Plane() : Plane(Color(RenderCommon::World::PLANE_COLOR))
{
}

Plane::Plane(const Color& planeColor) : color(planeColor)
{
}

Plane::~Plane() = default;

std::vector<std::array<Vertex, 3>> Plane::getVertices() const
{
    const glm::mat4 modelMatrix = GetModelMatrix();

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
