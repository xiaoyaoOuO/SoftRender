#include "Objects/Triangle.h"

std::vector<std::array<Vertex, 3>> Triangle::getVertices() const
{
    std::vector<std::array<Vertex, 3>> vertices;

    const glm::mat4 modelMatrix = GetModelMatrix();

    Vertex transformedV1 = v1 * modelMatrix;
    Vertex transformedV2 = v2 * modelMatrix;
    Vertex transformedV3 = v3 * modelMatrix;

    vertices.push_back({ transformedV1, transformedV2, transformedV3 });
    return vertices;
}

Triangle::Triangle(Vertex v1, Vertex v2, Vertex v3) : v1(v1), v2(v2), v3(v3)
{
}

Triangle::~Triangle()
{
}
