#pragma once
#include "Objects/Object.h"

// 水平的地面平面（XZ 平面内，法线 +Y）。
// 单位尺寸是 1x1 的矩形，用 Object::SetScale 把它放大成需要的地面大小
// （例如 SetScale(24, 1, 24) 得到 24x24 的地面）。
// 只由两个三角形组成；超出相机的部分由渲染管线的视锥裁剪处理。
class Plane : public Object
{
public:
    Plane();
    explicit Plane(const Color& planeColor);
    virtual ~Plane();

    std::vector<std::array<Vertex, 3>> getVertices() const override;

    // 地面在这个场景里只接收阴影（它是最低的几何，没有东西会被它挡住），
    // 因此不参与阴影贴图的投射，显著降低深度通道的光栅化开销。
    bool CastsShadow() const override { return false; }

private:
    Color color; // 顶点色（没有材质 / 贴图时直接作为漫反射基色 albedo）
};
