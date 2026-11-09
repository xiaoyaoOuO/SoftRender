#include "Rasterizer/Rasterizer.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
// 边函数/内部判定使用的容差，也用于拒绝退化三角形。
constexpr float EPSILON = 1e-5f;
// 深度缓冲的“无穷远”初始值（值越小表示越近）。
constexpr float MAX_DEPTH = std::numeric_limits<float>::max();

// 屏幕空间中三角形 (a, b, p) 的有符号面积（面积的两倍）。
// 其符号表示三角形的绕序。
float EdgeFunction(const glm::vec2& a, const glm::vec2& b, const glm::vec2& p)
{
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

// 将包围盒边界取整，并钳制到 [0, size - 1] 范围内。
int ClampMin(float value)
{
    return std::max(0, static_cast<int>(std::floor(value)));
}

int ClampMax(float value, int size)
{
    return std::min(size - 1, static_cast<int>(std::ceil(value)));
}
} // 匿名命名空间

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
    colorBuffer.assign(pixelCount, glm::vec4(0.0f));
    depthBuffer.assign(pixelCount, MAX_DEPTH);
}

void Rasterizer::Clear(const glm::vec4& color)
{
    const std::size_t pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (colorBuffer.size() != pixelCount || depthBuffer.size() != pixelCount)
    {
        Resize(width, height);
    }

    std::fill(colorBuffer.begin(), colorBuffer.end(), color);
    std::fill(depthBuffer.begin(), depthBuffer.end(), MAX_DEPTH);
}

void Rasterizer::Rasterize(const std::vector<std::array<Vertex, 3>> &triangles)
{
    const float halfWidth = static_cast<float>(width) * 0.5f;
    const float halfHeight = static_cast<float>(height) * 0.5f;

    for (const auto& triangle : triangles)
    {
        // 屏幕空间坐标 (x, y)、用于插值的 NDC 深度以及顶点颜色。
        std::array<glm::vec2, 3> screenPositions;
        std::array<float, 3> depths;
        std::array<glm::vec4, 3> colors;

        // 简单的裁剪替代方案：只要有一个顶点位于 NDC 立方体之外，整个三角形就被丢弃
        bool isOutside = false;
        for (int i = 0; i < 3; ++i)
        {
            const glm::vec4& ndc = triangle[i].getPosition();
            if (ndc.x < -1.0f || ndc.x > 1.0f || ndc.y < -1.0f || ndc.y > 1.0f || ndc.z < -1.0f || ndc.z > 1.0f)
            {
                isOutside = true;
                break;
            }
        }
        if (isOutside)
        {
            continue;
        }

        // 视口变换：NDC [-1, 1] -> 像素坐标 [0, width) x [0, height)。
        // NDC 的 +Y 向上，而帧缓冲的行向下，因此需要翻转 Y。
        for (int i = 0; i < 3; ++i)
        {
            const glm::vec4& ndc = triangle[i].getPosition();
            screenPositions[i] = glm::vec2(
                (ndc.x + 1.0f) * halfWidth,
                (1.0f - ndc.y) * halfHeight);
            depths[i] = ndc.z;
            colors[i] = triangle[i].getColor();
        }

        // 计算屏幕空间包围盒并钳制到帧缓冲范围内
        const int minX = ClampMin(std::min({ screenPositions[0].x, screenPositions[1].x, screenPositions[2].x }));
        const int maxX = ClampMax(std::max({ screenPositions[0].x, screenPositions[1].x, screenPositions[2].x }), width);
        const int minY = ClampMin(std::min({ screenPositions[0].y, screenPositions[1].y, screenPositions[2].y }));
        const int maxY = ClampMax(std::max({ screenPositions[0].y, screenPositions[1].y, screenPositions[2].y }), height);
        if (minX > maxX || minY > maxY)
        {
            continue;
        }

        const float area = EdgeFunction(screenPositions[0], screenPositions[1], screenPositions[2]);
        if (std::abs(area) < EPSILON)
        {
            continue; // 退化（面积为零）的三角形。
        }
        const float invArea = 1.0f / area;

        for (int y = minY; y <= maxY; ++y)
        {
            for (int x = minX; x <= maxX; ++x)
            {
                // 在像素中心采样，而不是在像素角上。
                const glm::vec2 sample(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);

                // 与三角形顶点 0、1、2 对应的重心坐标权重。
                const float w0 = EdgeFunction(screenPositions[1], screenPositions[2], sample) * invArea;
                const float w1 = EdgeFunction(screenPositions[2], screenPositions[0], sample) * invArea;
                const float w2 = EdgeFunction(screenPositions[0], screenPositions[1], sample) * invArea;

                // 容差让恰好落在边上的像素归属于三角形，
                // 而不是因为浮点舍入误差被丢弃。
                if (w0 < -EPSILON || w1 < -EPSILON || w2 < -EPSILON)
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
                    colorBuffer[index] = w0 * colors[0] + w1 * colors[1] + w2 * colors[2];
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

const std::vector<glm::vec4>& Rasterizer::GetColorBuffer() const
{
    return colorBuffer;
}
