#pragma once
#include <glm/glm.hpp>

class Light;

namespace Ltc
{
struct Rectangle
{
    glm::dvec3 center, u, w, normal, corners[4];
    glm::vec3 radiance;
    double epsilon;
    bool twoSided;
    bool active = false;
};

Rectangle Prepare(const Light& light);
}
