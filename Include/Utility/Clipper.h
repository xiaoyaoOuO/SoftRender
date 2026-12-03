#pragma once
#include <array>

#include "Color/Color.h"
#include "Utility/RenderCommon.h"
#include "Vertex/Vertex.h"
#include "glm/glm.hpp"

class Material;

// 裁剪空间的顶点（还没有做透视除法）。世界位置 / 法线 / UV / 顶点色 / 材质
// 都随裁剪结果一起在齐次裁剪空间里线性插值，之后再交给光栅化器做透视校正插值。
struct ClipVertex
{
    glm::vec4 clipPosition;
    glm::vec4 worldPosition;
    glm::vec3 worldNormal;
    glm::vec2 uv;
    Color color;
    const Material* material = nullptr;
};

// 一个三角形依次被 6 个裁剪平面裁剪后，顶点数最多增加 6 个（3 + 6 = 9）。
inline constexpr int kMaxClipPolygonVertices = RenderCommon::Clipper::MaxPolygonVertices;

// 用 Sutherland-Hodgman 算法把三角形裁剪到 6 个 NDC 半空间之内
// （x/y/z 各一对，均在齐次裁剪空间里判断，w 尚未除）。
// 输入必须是 3 个裁剪空间顶点；输出多边形写进 out，返回顶点数（0 = 三角形完全不可见）。
// 返回的多边形按扇形三角化即可得到完全位于视锥内的三角形。
int ClipTriangleAgainstFrustum(const std::array<ClipVertex, 3>& triangle,
                               std::array<ClipVertex, kMaxClipPolygonVertices>& out);
