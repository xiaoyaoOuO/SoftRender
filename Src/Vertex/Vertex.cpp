#include "Vertex/Vertex.h"

Vertex::Vertex(glm::vec4 position, glm::vec3 normal, glm::vec2 uv, Color color) : position(position), normal(normal), uv(uv), color(color)
{

}

Vertex::Vertex() : position(glm::vec4(0.0f, 0.0f, 0.0f,1.0f)), normal(glm::vec3(0.0f, 0.0f, 1.0f)), uv(glm::vec2(0.0f, 0.0f)), color(255, 255, 255, 255)
{

}

Vertex::~Vertex()
{
}

Vertex Vertex::operator*(const glm::mat4 &matrix) const
{
    // 位置保持齐次坐标（不在这里做透视除法）。
    const glm::vec4 newPosition = matrix * position;

    // 法线使用法线矩阵变换：mat3(transpose(inverse(matrix)))，
    // 这样非均匀缩放时法线仍然垂直于变换后的表面。
    const glm::mat3 normalMatrix = glm::mat3(glm::transpose(glm::inverse(matrix)));
    const glm::vec3 newNormal = glm::normalize(normalMatrix * normal);

    return Vertex(newPosition, newNormal, uv, color);
}

Vertex Vertex::operator*(float scalar) const
{
    return Vertex(position * scalar, normal, uv, color);
}

Vertex& Vertex::operator*=(float scalar)
{
    position *= scalar;
    return *this;
}
