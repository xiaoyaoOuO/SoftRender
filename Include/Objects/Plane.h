#pragma once
#include "Objects/Object.h"

// 单位 XZ 地面，法线 +Y，只接收阴影。
class Plane : public Object
{
public:
    Plane();
    explicit Plane(const Color& color);
    MeshView GetLocalMesh() const override { return {triangles}; }
    bool CastsShadow() const override { return false; }

private:
    std::array<std::array<Vertex, 3>, 2> triangles;
};
