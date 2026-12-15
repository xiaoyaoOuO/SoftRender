#pragma once
#include <glm/glm.hpp>
#include <span>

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
// N and V are unit world-space vectors. Returns unclamped linear radiance.
glm::vec3 Evaluate(std::span<const Rectangle> lights, glm::vec3 position, glm::vec3 normal,
                   glm::vec3 view, glm::vec3 albedo, float roughness, float metallic);
}
