#pragma once
#include "Vertex/Vertex.h"
#include <iostream>
#include <vector>
#include <array>
#include <glm/glm.hpp>


class Object{
public:
    Object();
    virtual ~Object();
    virtual std::vector<std::array<Vertex, 3>> getVertices() = 0;

protected:
    glm::vec4 position;
    glm::vec3 rotation;
    glm::vec3 scale;
};