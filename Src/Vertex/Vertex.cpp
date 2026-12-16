#include "Vertex/Vertex.h"

Vertex::Vertex(glm::vec4 position, glm::vec3 normal, glm::vec2 uv, Color color)
    : position(position), normal(normal), uv(uv), color(color)
{
}
