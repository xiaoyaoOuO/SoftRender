#include "Rasterizer/Rasterizer.h"
#include "Material/Material.h"
#include "Texture/Texture.h"
#include "Utility/PthreadPool.h"
#include "Utility/RenderCommon.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

using RenderCommon::Rasterizer::RowsPerBand;

namespace
{
std::array<float, 3> BarycentricAt(const std::array<glm::vec2, 3>& positions, float invArea, int x, int y)
{
    const glm::vec2 sample(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
    return {
        RasterizerUtils::EdgeFunction(positions[1], positions[2], sample) * invArea,
        RasterizerUtils::EdgeFunction(positions[2], positions[0], sample) * invArea,
        RasterizerUtils::EdgeFunction(positions[0], positions[1], sample) * invArea,
    };
}
}

struct Rasterizer::PreparedTriangle
{
    const std::array<VertexOut, 3>* triangle = nullptr;
    std::array<glm::vec2, 3> screenPositions;
    int minX, maxX, minY, maxY;
    float invArea;
    double depthOrigin, depthDx, depthDy;
    float dAdx, dAdy;
    float dNudx, dNudy, dNvdx, dNvdy;
    AlphaMode alphaMode;
    const Texture2D* diffuseTexture;
    const Texture2D* alphaTexture;

    double DepthAtRow(int y) const
    {
        return depthOrigin + (y + 0.5) * depthDy;
    }

    float DepthAtPixel(int x, double rowDepth) const
    {
        return static_cast<float>(rowDepth + (x + 0.5) * depthDx);
    }

    glm::vec2 InterpolateUv(float p0, float p1, float p2, float invSum) const
    {
        return ((*triangle)[0].uv * p0 + (*triangle)[1].uv * p1 + (*triangle)[2].uv * p2) * invSum;
    }

    float ComputeLod(const Texture2D& texture, const glm::vec2& uv, float a) const
    {
        if (std::abs(a) <= RasterizerUtils::EPSILON)
        {
            return 0.0f;
        }
        const glm::vec2 uvDx((dNudx - uv.x * dAdx) / a, (dNvdx - uv.y * dAdx) / a);
        const glm::vec2 uvDy((dNudy - uv.x * dAdy) / a, (dNvdy - uv.y * dAdy) / a);
        return texture.ComputeLod(uvDx, uvDy);
    }

    float SampleAlpha(const std::array<float, 3>& barycentric) const
    {
        const Material& material = *(*triangle)[0].material;
        if (!alphaTexture)
        {
            return material.GetOpacity();
        }
        const float p0 = barycentric[0] * (*triangle)[0].inv_w;
        const float p1 = barycentric[1] * (*triangle)[1].inv_w;
        const float p2 = barycentric[2] * (*triangle)[2].inv_w;
        const float a = p0 + p1 + p2;
        const glm::vec2 uv = InterpolateUv(p0, p1, p2, 1.0f / a);
        return material.ComputeAlpha(uv, ComputeLod(*alphaTexture, uv, a));
    }
};

Rasterizer::Rasterizer() : Rasterizer(1, 1)
{
}

Rasterizer::Rasterizer(int width, int height)
{
    Resize(width, height);
}

Rasterizer::~Rasterizer()
{
}

void Rasterizer::Resize(int newWidth, int newHeight)
{
    // 尺寸为零的帧缓冲无法渲染。
    width = std::max(newWidth, 1);
    height = std::max(newHeight, 1);

    const std::size_t pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    depthBuffer.assign(pixelCount, RasterizerUtils::MAX_DEPTH);
    surfaceBuffer.clear();
    bands.clear();
    bands.resize(1 + (height - 1) / RowsPerBand);
    winningTriangle.assign(pixelCount, RasterizerUtils::NO_TRIANGLE);

    ResetDirtyBounds();
}

void Rasterizer::ResetDirtyBounds()
{
    dirtyMinX = width;
    dirtyMaxX = -1;
    dirtyMinY = height;
    dirtyMaxY = -1;
}

void Rasterizer::Rasterize(const std::vector<std::array<VertexOut, 3>>& triangles, PthreadPool& workers,
                           bool trackSurfaces)
{
    surfaceBuffer.resize(trackSurfaces ? depthBuffer.size() : 0);
    preparedTriangles.resize(triangles.size());
    workers.RunRanges(triangles.size(), 4096, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i)
        {
            PrepareTriangle(triangles[i], preparedTriangles[i]);
        }
    });

    for (Band& band : bands)
    {
        band.triangles.clear();
        band.blendTriangles.clear();
    }
    hasBlendTriangles = false;
    hasMaskTriangles = false;
    // 按输入顺序分桶，保留同一像素上等深度的先后关系。
    for (std::size_t i = 0; i < preparedTriangles.size(); ++i)
    {
        const PreparedTriangle& prepared = preparedTriangles[i];
        if (prepared.triangle == nullptr)
        {
            continue;
        }
        const int firstBand = prepared.minY / RowsPerBand;
        const int lastBand = prepared.maxY / RowsPerBand;
        if (prepared.alphaMode == AlphaMode::Blend)
        {
            hasBlendTriangles = true;
            for (int band = firstBand; band <= lastBand; ++band)
            {
                bands[band].blendTriangles.push_back(static_cast<std::uint32_t>(i));
            }
        }
        else
        {
            hasMaskTriangles |= prepared.alphaMode == AlphaMode::Mask;
            for (int band = firstBand; band <= lastBand; ++band)
            {
                bands[band].triangles.push_back(i);
            }
        }
    }

    workers.Run(bands.size(), [&](std::size_t band) { RasterizeBand(band); });

    ResetDirtyBounds();
    for (const Band& band : bands)
    {
        dirtyMinX = std::min(dirtyMinX, band.minX);
        dirtyMaxX = std::max(dirtyMaxX, band.maxX);
        dirtyMinY = std::min(dirtyMinY, band.minY);
        dirtyMaxY = std::max(dirtyMaxY, band.maxY);
    }
}

void Rasterizer::PrepareTriangle(const std::array<VertexOut, 3>& triangle, PreparedTriangle& prepared) const
{
    prepared.triangle = nullptr;
    const Material* material = triangle[0].material;
    const AlphaMode mode = material ? material->GetAlphaMode() : AlphaMode::Opaque;
    if ((mode == AlphaMode::Blend && material->GetOpacity() == 0.0f) ||
        (mode == AlphaMode::Mask && material->GetOpacity() < material->GetAlphaCutoff()))
    {
        return;
    }
    if (IsOutsideScreen(triangle))
    {
        return;
    }

    const float halfWidth = static_cast<float>(width) * 0.5f;
    const float halfHeight = static_cast<float>(height) * 0.5f;
    auto& screenPositions = prepared.screenPositions;
    for (int i = 0; i < 3; ++i)
    {
        const glm::vec4& ndc = triangle[i].clipSpacePosition;
        screenPositions[i] = glm::vec2((ndc.x + 1.0f) * halfWidth, (1.0f - ndc.y) * halfHeight);
    }

    // 计算屏幕空间包围盒并钳制到帧缓冲范围内
    const int minX = RasterizerUtils::ClampMin(std::min({ screenPositions[0].x, screenPositions[1].x, screenPositions[2].x }));
    const int maxX = RasterizerUtils::ClampMax(std::max({ screenPositions[0].x, screenPositions[1].x, screenPositions[2].x }), width);
    const int minY = RasterizerUtils::ClampMin(std::min({ screenPositions[0].y, screenPositions[1].y, screenPositions[2].y }));
    const int maxY = RasterizerUtils::ClampMax(std::max({ screenPositions[0].y, screenPositions[1].y, screenPositions[2].y }), height);
    if (minX > maxX || minY > maxY)
    {
        return;
    }

    const float area = RasterizerUtils::EdgeFunction(screenPositions[0], screenPositions[1], screenPositions[2]);
    if (std::abs(area) < RasterizerUtils::EPSILON)
    {
        return; // 退化（面积为零）的三角形。
    }
    const float invArea = 1.0f / area;

    prepared.minX = minX;
    prepared.maxX = maxX;
    prepared.minY = minY;
    prepared.maxY = maxY;
    prepared.invArea = invArea;

    // 透明或镂空与不透明共面时用相同的深度平面比较，避免覆盖规则的舍入差异。
    const glm::dvec2 origin(screenPositions[0]);
    const glm::dvec2 edge1 = glm::dvec2(screenPositions[1]) - origin;
    const glm::dvec2 edge2 = glm::dvec2(screenPositions[2]) - origin;
    const double depth0 = triangle[0].clipSpacePosition.z;
    const double depth1 = triangle[1].clipSpacePosition.z - depth0;
    const double depth2 = triangle[2].clipSpacePosition.z - depth0;
    const double depthArea = edge1.x * edge2.y - edge1.y * edge2.x;
    if (std::abs(depthArea) < RasterizerUtils::EPSILON)
    {
        return;
    }
    const double inverseDepthArea = 1.0 / depthArea;
    prepared.depthDx = (depth1 * edge2.y - depth2 * edge1.y) * inverseDepthArea;
    prepared.depthDy = (edge1.x * depth2 - edge2.x * depth1) * inverseDepthArea;
    prepared.depthOrigin = depth0 - prepared.depthDx * origin.x - prepared.depthDy * origin.y;
    prepared.triangle = &triangle;

    prepared.alphaMode = mode;
    prepared.diffuseTexture = material && material->HasDiffuseTexture() ? material->GetDiffuseTexture() : nullptr;
    prepared.alphaTexture = mode != AlphaMode::Opaque ? material->GetAlphaTexture() : nullptr;
    if (prepared.diffuseTexture || prepared.alphaTexture)
    {
        // 透视校正属性 attr = N / A，其中 A = Σ b_i * inv_w_i、N = Σ b_i * attr_i * inv_w_i，
        // b_i 是屏幕空间重心坐标。
        const float iw0 = triangle[0].inv_w;
        const float iw1 = triangle[1].inv_w;
        const float iw2 = triangle[2].inv_w;
        const glm::vec2 uv0 = triangle[0].uv;
        const glm::vec2 uv1 = triangle[1].uv;
        const glm::vec2 uv2 = triangle[2].uv;

        const float db0dx = -(screenPositions[2].y - screenPositions[1].y) * invArea;
        const float db0dy = (screenPositions[2].x - screenPositions[1].x) * invArea;
        const float db1dx = -(screenPositions[0].y - screenPositions[2].y) * invArea;
        const float db1dy = (screenPositions[0].x - screenPositions[2].x) * invArea;
        const float db2dx = -(screenPositions[1].y - screenPositions[0].y) * invArea;
        const float db2dy = (screenPositions[1].x - screenPositions[0].x) * invArea;

        prepared.dAdx = db0dx * iw0 + db1dx * iw1 + db2dx * iw2;
        prepared.dAdy = db0dy * iw0 + db1dy * iw1 + db2dy * iw2;
        prepared.dNudx = db0dx * uv0.x * iw0 + db1dx * uv1.x * iw1 + db2dx * uv2.x * iw2;
        prepared.dNudy = db0dy * uv0.x * iw0 + db1dy * uv1.x * iw1 + db2dy * uv2.x * iw2;
        prepared.dNvdx = db0dx * uv0.y * iw0 + db1dx * uv1.y * iw1 + db2dx * uv2.y * iw2;
        prepared.dNvdy = db0dy * uv0.y * iw0 + db1dy * uv1.y * iw1 + db2dy * uv2.y * iw2;

    }
}

template<bool TopLeft, class Visit>
void Rasterizer::VisitVisibleSamples(const PreparedTriangle& prepared, int firstRow, int rowCount, Visit visit) const
{
    const int minY = std::max(prepared.minY, firstRow);
    const int maxY = std::min(prepared.maxY, firstRow + rowCount - 1);
    std::array<RasterizerUtils::TopLeftEdge, 3> edges;
    double inverseArea = 0.0;
    if constexpr (TopLeft)
    {
        edges = RasterizerUtils::TopLeftEdges(prepared.screenPositions, prepared.invArea);
        const auto& origin = prepared.screenPositions[0];
        inverseArea = 1.0 / edges[0].Evaluate(origin.x, origin.y);
    }
    for (int y = minY; y <= maxY; ++y)
    {
        // 逐像素比较深度，避免覆盖规则的舍入差异。
        const std::size_t row = static_cast<std::size_t>(y) * width;
        const double rowDepth = TopLeft || hasMaskTriangles ? prepared.DepthAtRow(y) : 0.0;
        for (int x = prepared.minX; x <= prepared.maxX; ++x)
        {
            std::array<float, 3> barycentric;
            const std::size_t index = row + x;
            float depth;
            float comparisonDepth;
            float occluderDepth = depthBuffer[index];
            if constexpr (TopLeft)
            {
                const double e0 = edges[0].Evaluate(x + 0.5, y + 0.5);
                const double e1 = edges[1].Evaluate(x + 0.5, y + 0.5);
                const double e2 = edges[2].Evaluate(x + 0.5, y + 0.5);
                if (!edges[0].Contains(e0) || !edges[1].Contains(e1) || !edges[2].Contains(e2))
                {
                    continue;
                }
                barycentric = {static_cast<float>(e0 * inverseArea), static_cast<float>(e1 * inverseArea),
                               static_cast<float>(e2 * inverseArea)};
                depth = comparisonDepth = prepared.DepthAtPixel(x, rowDepth);
                const std::size_t winner = winningTriangle[index];
                if (winner != RasterizerUtils::NO_TRIANGLE)
                {
                    const PreparedTriangle& occluder = preparedTriangles[winner];
                    if (occluder.alphaMode == AlphaMode::Opaque)
                    {
                        occluderDepth = occluder.DepthAtPixel(x, occluder.DepthAtRow(y));
                    }
                }
            }
            else
            {
                barycentric = BarycentricAt(prepared.screenPositions, prepared.invArea, x, y);
                if (barycentric[0] < -RasterizerUtils::EPSILON || barycentric[1] < -RasterizerUtils::EPSILON ||
                    barycentric[2] < -RasterizerUtils::EPSILON)
                {
                    continue;
                }
                const auto& triangle = *prepared.triangle;
                depth = barycentric[0] * triangle[0].clipSpacePosition.z +
                        barycentric[1] * triangle[1].clipSpacePosition.z +
                        barycentric[2] * triangle[2].clipSpacePosition.z;
                comparisonDepth = depth;
                if (hasMaskTriangles && winningTriangle[index] != RasterizerUtils::NO_TRIANGLE &&
                    preparedTriangles[winningTriangle[index]].alphaMode == AlphaMode::Mask)
                {
                    comparisonDepth = prepared.DepthAtPixel(x, rowDepth);
                }
            }

            // 不透明缓冲仍保留原插值深度，重投影沿用该表面的深度。
            if (comparisonDepth < occluderDepth)
            {
                visit(x, y, index, depth, barycentric);
            }
        }
    }
}

void Rasterizer::RasterizeBand(std::size_t bandIndex)
{
    Band& band = bands[bandIndex];
    const int firstRow = static_cast<int>(bandIndex) * RowsPerBand;
    const int rowCount = std::min(RowsPerBand, height - firstRow);
    const std::size_t firstPixel = static_cast<std::size_t>(firstRow) * width;
    const std::size_t pixelCount = static_cast<std::size_t>(rowCount) * width;
    std::fill_n(depthBuffer.data() + firstPixel, pixelCount, RasterizerUtils::MAX_DEPTH);
    std::fill_n(winningTriangle.data() + firstPixel, pixelCount, RasterizerUtils::NO_TRIANGLE);
    if (!surfaceBuffer.empty())
    {
        std::fill_n(surfaceBuffer.data() + firstPixel, pixelCount, 0u);
    }
    band.fragments.clear();
    band.minX = width;
    band.maxX = -1;
    band.minY = height;
    band.maxY = -1;

    // 光栅化不透明和镂空三角形，保留每个像素的获胜三角形索引。
    for (const std::size_t triangleIndex : band.triangles)
    {
        const PreparedTriangle& prepared = preparedTriangles[triangleIndex];
        const auto writeDepth = [&](int x, int y, std::size_t index, float depth, const auto&) {
            depthBuffer[index] = depth;
            winningTriangle[index] = triangleIndex;
            band.minX = std::min(band.minX, x);
            band.maxX = std::max(band.maxX, x);
            band.minY = std::min(band.minY, y);
            band.maxY = std::max(band.maxY, y);
        };
        if (prepared.alphaMode == AlphaMode::Mask)
        {
            const float cutoff = (*prepared.triangle)[0].material->GetAlphaCutoff();
            VisitVisibleSamples<true>(prepared, firstRow, rowCount,
                [&](int x, int y, std::size_t index, float depth, const auto& barycentric) {
                    if (prepared.SampleAlpha(barycentric) >= cutoff)
                    {
                        writeDepth(x, y, index, depth, barycentric);
                    }
                });
        }
        else
        {
            VisitVisibleSamples<false>(prepared, firstRow, rowCount, writeDepth);
        }
    }

    GenerateFragments(band);
}

void Rasterizer::CollectBlendHits(std::size_t band, std::vector<std::uint32_t>& heads,
                                  std::vector<BlendHit>& hits) const
{
    const int firstRow = static_cast<int>(band) * RowsPerBand;
    const int rowCount = std::min(RowsPerBand, height - firstRow);
    const std::size_t firstPixel = static_cast<std::size_t>(firstRow) * width;
    heads.assign(static_cast<std::size_t>(rowCount) * width, NO_BLEND_HIT);
    hits.clear();

    for (const std::uint32_t triangle : bands[band].blendTriangles)
    {
        const PreparedTriangle& prepared = preparedTriangles[triangle];
        // 将该分桶的blend三角形串成一个链表
        std::function<void(int, int, std::size_t, float, const std::array<float, 3>&)> visit = [&](int, int, std::size_t index, float depth, const std::array<float, 3>& barycentric) {
            const float alpha = prepared.SampleAlpha(barycentric);
            if (alpha > 0.0f)
            {
                std::uint32_t& head = heads[index - firstPixel];
                const auto hitIndex = static_cast<std::uint32_t>(hits.size());
                hits.push_back({triangle, head, depth, alpha});
                head = hitIndex;
            }
        };
        VisitVisibleSamples<true>(prepared, firstRow, rowCount, visit);
    }
}

Fragment Rasterizer::GetBlendFragment(std::uint32_t triangle, int x, int y) const
{
    return InterpolateFragment(preparedTriangles[triangle], x, y);
}

Fragment Rasterizer::InterpolateFragment(const PreparedTriangle& prepared, int x, int y) const
{
    const auto& triangle = *prepared.triangle;
    const auto [w0, w1, w2] = BarycentricAt(prepared.screenPositions, prepared.invArea, x, y);
    const Color pixel = triangle[0].color * w0 + triangle[1].color * w1 + triangle[2].color * w2;
    const float p0 = w0 * triangle[0].inv_w;
    const float p1 = w1 * triangle[1].inv_w;
    const float p2 = w2 * triangle[2].inv_w;
    const float a = p0 + p1 + p2;
    const float invSum = 1.0f / a;
    const glm::vec4 worldPosition = (triangle[0].worldPosition * p0 + triangle[1].worldPosition * p1 +
                                     triangle[2].worldPosition * p2) * invSum;
    const glm::vec3 worldNormal = glm::normalize(
        (triangle[0].worldNormal * p0 + triangle[1].worldNormal * p1 + triangle[2].worldNormal * p2) * invSum);

    glm::vec2 uv(0.0f);
    float uvLod = 0.0f;
    if (prepared.diffuseTexture)
    {
        uv = prepared.InterpolateUv(p0, p1, p2, invSum);
        uvLod = prepared.ComputeLod(*prepared.diffuseTexture, uv, a);
    }
    return Fragment(worldPosition, worldNormal, uv, uvLod, triangle[0].material, pixel);
}

void Rasterizer::GenerateFragments(Band& band)
{
    for (int y = band.minY; y <= band.maxY; ++y)
    {
        const std::size_t row = static_cast<std::size_t>(y) * width;
        for (int x = band.minX; x <= band.maxX; ++x)
        {
            const std::size_t index = row + x;
            const std::size_t winner = winningTriangle[index];
            if (winner == RasterizerUtils::NO_TRIANGLE)
            {
                continue;
            }
            const PreparedTriangle& prepared = preparedTriangles[winner];
            if (!surfaceBuffer.empty())
            {
                // 三个顶点共享同一个物体标记，取其中一个即可。
                surfaceBuffer[index] = (*prepared.triangle)[0].surfaceId;
            }
            band.fragments.emplace_back(index, InterpolateFragment(prepared, x, y));
        }
    }
}

int Rasterizer::GetWidth() const
{
    return width;
}

int Rasterizer::GetHeight() const
{
    return height;
}

bool Rasterizer::IsOutsideScreen(const std::array<VertexOut, 3> &triangle) const
{
    // 三角形在 World 里已经用 Sutherland-Hodgman 裁剪到 6 个视锥平面内，
    // 这里的检查只是对浮点误差的防御，因此留一点容差（其余情况不应再触发）。
    using RenderCommon::Rasterizer::NdcTolerance;
    for (int i = 0; i < 3; ++i)
    {
        const glm::vec4& ndc = triangle[i].clipSpacePosition;
        if (ndc.x < -1.0f - NdcTolerance || ndc.x > 1.0f + NdcTolerance ||
            ndc.y < -1.0f - NdcTolerance || ndc.y > 1.0f + NdcTolerance ||
            ndc.z < -1.0f - NdcTolerance || ndc.z > 1.0f + NdcTolerance)
        {
            return true; // 顶点在屏幕外
        }
    }
    return false; // 所有顶点都在屏幕内
}
