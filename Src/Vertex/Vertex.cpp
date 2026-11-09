#include "Vertex/Vertex.h"

Vertex::Vertex(glm::vec4 position, glm::vec3 normal, glm::vec2 uv, glm::vec4 color) : position(position), normal(normal), uv(uv), color(color)
{

}

Vertex::Vertex() : position(glm::vec4(0.0f, 0.0f, 0.0f,1.0f)), normal(glm::vec3(0.0f, 0.0f, 1.0f)), uv(glm::vec2(0.0f, 0.0f)), color(glm::vec4(1.0f, 1.0f, 1.0f, 1.0f))
{

}

Vertex::~Vertex()
{
}

Vertex Vertex::operator*(const glm::mat4 &matrix) const
{
    glm::vec4 newPosition = matrix * position;

    return Vertex(newPosition, normal, uv, color);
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
