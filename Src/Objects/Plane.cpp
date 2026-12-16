#include "Objects/Plane.h"
#include "Utility/RenderCommon.h"

Plane::Plane() : Plane(Color(RenderCommon::World::PLANE_COLOR))
{
}

Plane::Plane(const Color& color)
{
    constexpr glm::vec3 normal(0, 1, 0);
    const Vertex a({-0.5f, 0, -0.5f, 1}, normal, {0, 1}, color);
    const Vertex b({ 0.5f, 0, -0.5f, 1}, normal, {1, 1}, color);
    const Vertex c({ 0.5f, 0,  0.5f, 1}, normal, {1, 0}, color);
    const Vertex d({-0.5f, 0,  0.5f, 1}, normal, {0, 0}, color);
    triangles = {{{a, c, b}, {a, d, c}}};
}
