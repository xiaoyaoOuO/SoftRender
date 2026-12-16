#pragma once
#include "Objects/Object.h"

class Triangle : public Object
{
public:
    Triangle(const Vertex& a, const Vertex& b, const Vertex& c);
    MeshView GetLocalMesh() const override { return {{&vertices, 1}}; }

private:
    std::array<Vertex, 3> vertices;
};
