#pragma once
#include "Objects/Object.h"

class Triangle : public Object{
public:
    Triangle(Vertex v1, Vertex v2, Vertex v3);
    virtual ~Triangle();

    std::vector<std::array<Vertex, 3>> getVertices() const override;

private:
    Vertex v1, v2, v3;
};
