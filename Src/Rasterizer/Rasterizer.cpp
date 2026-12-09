#include "Rasterizer/Rasterizer.h"
#include "Material/Material.h"
#include "Texture/Texture.h"
#include "Utility/PthreadPool.h"
#include "Utility/RenderCommon.h"
#include <algorithm>
#include <chrono>
#include <cmath>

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
    std::array<float, 3> depths;
    int minX, maxX, minY, maxY;
    float invArea;
    float dAdx, dAdy;
    float dNudx, dNudy, dNvdx, dNvdy;
    const Texture2D* diffuseTexture;
    float textureWidth, textureHeight;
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
    }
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
        for (int band = firstBand; band <= lastBand; ++band)
        {
            bands[band].triangles.push_back(i);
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
        prepared.depths[i] = ndc.z;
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

    prepared.triangle = &triangle;
    prepared.minX = minX;
    prepared.maxX = maxX;
    prepared.minY = minY;
    prepared.maxY = maxY;
    prepared.invArea = invArea;

    const Material* material = triangle[0].material;
    prepared.diffuseTexture = material && material->HasDiffuseTexture() ? material->GetDiffuseTexture() : nullptr;
    if (prepared.diffuseTexture)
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

        prepared.textureWidth = static_cast<float>(prepared.diffuseTexture->GetWidth());
        prepared.textureHeight = static_cast<float>(prepared.diffuseTexture->GetHeight());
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

    for (const std::size_t triangleIndex : band.triangles)
    {
        const PreparedTriangle& prepared = preparedTriangles[triangleIndex];
        const int minX = prepared.minX;
        const int maxX = prepared.maxX;
        const int minY = std::max(prepared.minY, firstRow);
        const int maxY = std::min(prepared.maxY, firstRow + rowCount - 1);

        for (int y = minY; y <= maxY; ++y)
        {
            const std::size_t row = static_cast<std::size_t>(y) * width;
            for (int x = minX; x <= maxX; ++x)
            {
                const auto [w0, w1, w2] = BarycentricAt(prepared.screenPositions, prepared.invArea, x, y);
                if (w0 < -RasterizerUtils::EPSILON || w1 < -RasterizerUtils::EPSILON || w2 < -RasterizerUtils::EPSILON)
                {
                    continue;
                }

                const auto& depths = prepared.depths;
                const float pixelDepth = w0 * depths[0] + w1 * depths[1] + w2 * depths[2];
                const std::size_t index = row + x;
                // 严格小于使等深度的像素保留先提交的三角形。
                if (pixelDepth < depthBuffer[index])
                {
                    depthBuffer[index] = pixelDepth;
                    winningTriangle[index] = triangleIndex;
                    band.minX = std::min(band.minX, x);
                    band.maxX = std::max(band.maxX, x);
                    band.minY = std::min(band.minY, y);
                    band.maxY = std::max(band.maxY, y);
                }
            }
        }
    }

    GenerateFragments(band);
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
            const auto& triangle = *prepared.triangle;
            if (!surfaceBuffer.empty())
            {
                // 三个顶点共享同一个物体标记，取其中一个即可。
                surfaceBuffer[index] = triangle[0].surfaceId;
            }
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
                uv = (triangle[0].uv * p0 + triangle[1].uv * p1 + triangle[2].uv * p2) * invSum;
                // 取每个像素在 UV 空间两个方向中较大的纹素跨度。
                if (std::abs(a) > RasterizerUtils::EPSILON)
                {
                    const float dudx = (prepared.dNudx - uv.x * prepared.dAdx) / a;
                    const float dudy = (prepared.dNudy - uv.x * prepared.dAdy) / a;
                    const float dvdx = (prepared.dNvdx - uv.y * prepared.dAdx) / a;
                    const float dvdy = (prepared.dNvdy - uv.y * prepared.dAdy) / a;
                    const float texelsPerPixelX =
                        std::sqrt((dudx * prepared.textureWidth) * (dudx * prepared.textureWidth) +
                                  (dvdx * prepared.textureHeight) * (dvdx * prepared.textureHeight));
                    const float texelsPerPixelY =
                        std::sqrt((dudy * prepared.textureWidth) * (dudy * prepared.textureWidth) +
                                  (dvdy * prepared.textureHeight) * (dvdy * prepared.textureHeight));
                    const float texelsPerPixel = std::max(texelsPerPixelX, texelsPerPixelY);
                    if (texelsPerPixel > 1.0f)
                    {
                        uvLod = std::log2(texelsPerPixel);
                    }
                }
            }

            band.fragments.emplace_back(index,
                Fragment(worldPosition, worldNormal, uv, uvLod, triangle[0].material, pixel));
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
