#include "Rasterizer/Rasterizer.h"
#include "Material/Material.h"
#include "Texture/Texture.h"
#include "Utility/PthreadPool.h"
#include "Utility/RenderCommon.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

using RenderCommon::Rasterizer::RowsPerBand;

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
    bands.clear();
    bands.resize(1 + (height - 1) / RowsPerBand);
    fragmentSlot.assign(pixelCount, RasterizerUtils::NO_FRAGMENT);

    ResetDirtyBounds();
}

void Rasterizer::ResetDirtyBounds()
{
    dirtyMinX = width;
    dirtyMaxX = -1;
    dirtyMinY = height;
    dirtyMaxY = -1;
}

void Rasterizer::Rasterize(const std::vector<std::array<VertexOut, 3>>& triangles, PthreadPool& workers)
{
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

    // ---- 纹理 LOD 需要的逐三角形常量 -------------------------------------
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

    const float dAdx = db0dx * iw0 + db1dx * iw1 + db2dx * iw2;
    const float dAdy = db0dy * iw0 + db1dy * iw1 + db2dy * iw2;
    const float dNudx = db0dx * uv0.x * iw0 + db1dx * uv1.x * iw1 + db2dx * uv2.x * iw2;
    const float dNudy = db0dy * uv0.x * iw0 + db1dy * uv1.x * iw1 + db2dy * uv2.x * iw2;
    const float dNvdx = db0dx * uv0.y * iw0 + db1dx * uv1.y * iw1 + db2dx * uv2.y * iw2;
    const float dNvdy = db0dy * uv0.y * iw0 + db1dy * uv1.y * iw1 + db2dy * uv2.y * iw2;

    // 只有带贴图的三角形才需要算 LOD；没有贴图时 lod 恒为 0（不采样）。
    const Texture2D* diffuseTexture = (triangle[0].material != nullptr)
                                          ? triangle[0].material->GetDiffuseTexture()
                                          : nullptr;
    const float textureWidth =
        (diffuseTexture != nullptr) ? static_cast<float>(diffuseTexture->GetWidth()) : 1.0f;
    const float textureHeight =
        (diffuseTexture != nullptr) ? static_cast<float>(diffuseTexture->GetHeight()) : 1.0f;
    prepared.triangle = &triangle;
    prepared.minX = minX;
    prepared.maxX = maxX;
    prepared.minY = minY;
    prepared.maxY = maxY;
    prepared.invArea = invArea;
    prepared.dAdx = dAdx;
    prepared.dAdy = dAdy;
    prepared.dNudx = dNudx;
    prepared.dNudy = dNudy;
    prepared.dNvdx = dNvdx;
    prepared.dNvdy = dNvdy;
    prepared.diffuseTexture = diffuseTexture;
    prepared.textureWidth = textureWidth;
    prepared.textureHeight = textureHeight;
}

void Rasterizer::RasterizeBand(std::size_t bandIndex)
{
    Band& band = bands[bandIndex];
    const int firstRow = static_cast<int>(bandIndex) * RowsPerBand;
    const int rowCount = std::min(RowsPerBand, height - firstRow);
    const std::size_t firstPixel = static_cast<std::size_t>(firstRow) * width;
    const std::size_t pixelCount = static_cast<std::size_t>(rowCount) * width;
    std::fill_n(depthBuffer.data() + firstPixel, pixelCount, RasterizerUtils::MAX_DEPTH);
    std::fill_n(fragmentSlot.data() + firstPixel, pixelCount, RasterizerUtils::NO_FRAGMENT);
    auto& fragments = band.fragments;
    fragments.clear();
    band.minX = width;
    band.maxX = -1;
    band.minY = height;
    band.maxY = -1;

    for (const std::size_t triangleIndex : band.triangles)
    {
        const PreparedTriangle& prepared = preparedTriangles[triangleIndex];
        const auto& triangle = *prepared.triangle;
        const auto& screenPositions = prepared.screenPositions;
        const auto& depths = prepared.depths;
        const std::array<Color, 3> colors{triangle[0].color, triangle[1].color, triangle[2].color};
        const int minX = prepared.minX;
        const int maxX = prepared.maxX;
        const int minY = std::max(prepared.minY, firstRow);
        const int maxY = std::min(prepared.maxY, firstRow + rowCount - 1);
        const float invArea = prepared.invArea;
        const float iw0 = triangle[0].inv_w;
        const float iw1 = triangle[1].inv_w;
        const float iw2 = triangle[2].inv_w;

        for (int y = minY; y <= maxY; ++y)
        {
            for (int x = minX; x <= maxX; ++x)
            {
                // 在像素中心采样，而不是在像素角上。
                const glm::vec2 sample(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);

                // 与三角形顶点 0、1、2 对应的重心坐标权重。
                const float w0 = RasterizerUtils::EdgeFunction(screenPositions[1], screenPositions[2], sample) * invArea;
                const float w1 = RasterizerUtils::EdgeFunction(screenPositions[2], screenPositions[0], sample) * invArea;
                const float w2 = RasterizerUtils::EdgeFunction(screenPositions[0], screenPositions[1], sample) * invArea;

                // 容差让恰好落在边上的像素归属于三角形，
                // 而不是因为浮点舍入误差被丢弃。
                if (w0 < -RasterizerUtils::EPSILON || w1 < -RasterizerUtils::EPSILON || w2 < -RasterizerUtils::EPSILON)
                {
                    continue;
                }

                // 对 NDC 深度和颜色做线性插值（未做透视校正：
                // 这是一个使用平面三角形、面向学习的渲染器）。
                const float pixelDepth = w0 * depths[0] + w1 * depths[1] + w2 * depths[2];
                const std::size_t index = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);

                // 深度测试：在 NDC 中 z 越小表示越近。
                if (pixelDepth < depthBuffer[index])
                {
                    depthBuffer[index] = pixelDepth;
                    // 记录已写片元的包围盒（后处理只在这个范围内工作）。
                    band.minX = std::min(band.minX, x);
                    band.maxX = std::max(band.maxX, x);
                    band.minY = std::min(band.minY, y);
                    band.maxY = std::max(band.maxY, y);
                    // 逐通道线性插值：三个顶点的颜色分别乘以自己的重心坐标
                    Color color1 = colors[0] * w0;
                    Color color2 = colors[1] * w1;
                    Color color3 = colors[2] * w2;
                    Color pixel = color1 + color2 + color3;

                    glm::vec4 worldPosition = GetVertexWorldPosition(triangle, {w0, w1, w2});

                    // 透视校正插值世界空间法线
                    glm::vec3 worldNormal = GetVertexWorldNormal(triangle, {w0, w1, w2});

                    // 透视校正插值纹理坐标；材质是面级属性，三个顶点相同，直接取第 0 个。
                    const glm::vec2 uv = GetVertexUv(triangle, {w0, w1, w2});

                    // 三线性 mip LOD：把一个像素在 uv 空间移动一格对应的纹素数取最大值，
                    // lod = log2(texel/像素)。放大（比值 < 1）时为 0，即采样原图；
                    // 退化 UV（导数为 0）也自然落到 0，不会出现除零或巨大 lod。
                    float uvLod = 0.0f;
                    if (prepared.diffuseTexture != nullptr)
                    {
                        const float a = w0 * iw0 + w1 * iw1 + w2 * iw2;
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

                    const Fragment fragment(worldPosition, worldNormal, uv, uvLod, triangle[0].material, pixel);
                    const std::uint32_t slot = fragmentSlot[index];
                    if (slot == RasterizerUtils::NO_FRAGMENT)
                    {
                        // 新片元：追加到紧凑数组，并记录像素 -> 槽位。
                        fragmentSlot[index] = static_cast<std::uint32_t>(fragments.size());
                        fragments.emplace_back(index, fragment);
                    }
                    else
                    {
                        // 同一像素被更近的三角形覆盖：原地替换（槽位不变）。
                        fragments[slot].second = fragment;
                    }
                }
            }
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

glm::vec4 Rasterizer::GetVertexWorldPosition(const std::array<VertexOut, 3> &triangle, const std::array<float, 3> &ScreenSpaceweights) const
{
    float w0 = ScreenSpaceweights[0] * triangle[0].inv_w;
    float w1 = ScreenSpaceweights[1] * triangle[1].inv_w;
    float w2 = ScreenSpaceweights[2] * triangle[2].inv_w;
    float inv_sum = 1.f / (w0 + w1 + w2);
    return (triangle[0].worldPosition * w0 + triangle[1].worldPosition * w1 + triangle[2].worldPosition * w2) * inv_sum;
}

glm::vec3 Rasterizer::GetVertexWorldNormal(const std::array<VertexOut, 3> &triangle, const std::array<float, 3> &ScreenSpaceweights) const
{
    float w0 = ScreenSpaceweights[0] * triangle[0].inv_w;
    float w1 = ScreenSpaceweights[1] * triangle[1].inv_w;
    float w2 = ScreenSpaceweights[2] * triangle[2].inv_w;
    float inv_sum = 1.f / (w0 + w1 + w2);
    return glm::normalize((triangle[0].worldNormal * w0 + triangle[1].worldNormal * w1 + triangle[2].worldNormal * w2) * inv_sum);
}

glm::vec2 Rasterizer::GetVertexUv(const std::array<VertexOut, 3> &triangle, const std::array<float, 3> &ScreenSpaceweights) const
{
    // 与 GetVertexWorldPosition 完全一致的透视校正：屏幕空间重心坐标先乘各顶点的 inv_w，
    // 再除以权重和。照抄现有写法而不是重构公共辅助函数，以降低改坏素模路径的风险。
    float w0 = ScreenSpaceweights[0] * triangle[0].inv_w;
    float w1 = ScreenSpaceweights[1] * triangle[1].inv_w;
    float w2 = ScreenSpaceweights[2] * triangle[2].inv_w;
    float inv_sum = 1.f / (w0 + w1 + w2);
    return (triangle[0].uv * w0 + triangle[1].uv * w1 + triangle[2].uv * w2) * inv_sum;
}
