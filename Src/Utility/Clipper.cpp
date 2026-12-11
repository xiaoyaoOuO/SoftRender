#include "Utility/Clipper.h"
#include "Material/Material.h"

#include <cstddef>
#include <utility>

namespace
{
// 6 个裁剪平面：0/1 = x +-w，2/3 = y +-w，4/5 = z +-w。
// 距离 >= 0 表示顶点位于该半空间内。
float PlaneDistance(int plane, const glm::vec4& clipPosition)
{
    switch (plane)
    {
    case 0:
        return clipPosition.x + clipPosition.w;
    case 1:
        return clipPosition.w - clipPosition.x;
    case 2:
        return clipPosition.y + clipPosition.w;
    case 3:
        return clipPosition.w - clipPosition.y;
    case 4:
        return clipPosition.z + clipPosition.w;
    default:
        return clipPosition.w - clipPosition.z;
    }
}

// 在裁剪边上按参数 t 插值出一个新顶点（两个相邻顶点，一个在内一个在外）。
ClipVertex LerpClipVertex(const ClipVertex& from, const ClipVertex& to, float t)
{
    ClipVertex result;
    result.clipPosition = from.clipPosition + (to.clipPosition - from.clipPosition) * t;
    result.worldPosition = from.worldPosition + (to.worldPosition - from.worldPosition) * t;
    result.worldNormal = from.worldNormal + (to.worldNormal - from.worldNormal) * t;
    result.uv = from.uv + (to.uv - from.uv) * t;
    // Color 的乘法/加法会把每个通道钳制在 [0, 1]；顶点色本来就在这个区间内，
    // 因此这里的线性插值与逐通道 lerp 等价。
    result.color = from.color * (1.0f - t) + to.color * t;
    result.material = from.material;
    return result;
}
} // 命名空间

int ClipTriangleAgainstFrustum(const std::array<ClipVertex, 3>& triangle,
                               std::array<ClipVertex, kMaxClipPolygonVertices>& out)
{
    // 两个缓冲区交替使用：每个平面裁剪后多边形顶点数最多 +1。
    std::array<ClipVertex, kMaxClipPolygonVertices> bufferA;
    std::array<ClipVertex, kMaxClipPolygonVertices> bufferB;
    bufferA[0] = triangle[0];
    bufferA[1] = triangle[1];
    bufferA[2] = triangle[2];

    std::array<ClipVertex, kMaxClipPolygonVertices>* currentPolygon = &bufferA;
    std::array<ClipVertex, kMaxClipPolygonVertices>* nextPolygon = &bufferB;
    int vertexCount = 3;
    const Material* material = triangle[0].material;
    const bool sharedCoverage = material && material->GetAlphaMode() != AlphaMode::Opaque;

    for (int plane = 0; plane < RenderCommon::Clipper::PlaneCount && vertexCount > 0; ++plane)
    {
        int nextVertexCount = 0;
        for (int i = 0; i < vertexCount; ++i)
        {
            const ClipVertex& currentVertex = (*currentPolygon)[i];
            const ClipVertex& followingVertex = (*currentPolygon)[(i + 1) % vertexCount];
            const float currentDistance = PlaneDistance(plane, currentVertex.clipPosition);
            const float followingDistance = PlaneDistance(plane, followingVertex.clipPosition);

            if (currentDistance >= 0.0f)
            {
                (*nextPolygon)[nextVertexCount++] = currentVertex;
            }
            // 这条边穿过裁剪平面：在交点处生成新顶点。
            if ((currentDistance >= 0.0f) != (followingDistance >= 0.0f))
            {
                // 有覆盖规则的材质从边内端点开始插值，让反向共享边生成相同的交点。
                if (sharedCoverage && currentDistance < 0.0f)
                {
                    const float t = followingDistance / (followingDistance - currentDistance);
                    (*nextPolygon)[nextVertexCount++] = LerpClipVertex(followingVertex, currentVertex, t);
                }
                else
                {
                    const float t = currentDistance / (currentDistance - followingDistance);
                    (*nextPolygon)[nextVertexCount++] = LerpClipVertex(currentVertex, followingVertex, t);
                }
            }
        }

        std::swap(currentPolygon, nextPolygon);
        vertexCount = nextVertexCount;
    }

    for (int i = 0; i < vertexCount; ++i)
    {
        out[static_cast<std::size_t>(i)] = (*currentPolygon)[static_cast<std::size_t>(i)];
    }
    return vertexCount;
}
