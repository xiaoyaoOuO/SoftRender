#pragma once
#include "Object.h"

class Triangle : public Object{
    Triangle(Vertex v1, Vertex v2, Vertex v3);
    virtual ~Triangle();
    virtual std::vector<std::array<Vertex, 3>> getVertices() override;
private:
    Vertex v1, v2, v3;
};