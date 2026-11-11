#include "Rasterizer/Rasterizer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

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
    colorBuffer.assign(pixelCount, glm::u8vec4(0, 0, 0, 255));
    depthBuffer.assign(pixelCount, RasterizerUtils::MAX_DEPTH);
}

void Rasterizer::Clear(const Color& color)
{
    const std::size_t pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (colorBuffer.size() != pixelCount || depthBuffer.size() != pixelCount)
    {
        Resize(width, height);
    }

    std::fill(colorBuffer.begin(), colorBuffer.end(), color.getPixelColor(ColorFormat::RGBA8888));
    std::fill(depthBuffer.begin(), depthBuffer.end(), RasterizerUtils::MAX_DEPTH);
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
        std::array<Color, 3> colors;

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
        const int minX = RasterizerUtils::ClampMin(std::min({ screenPositions[0].x, screenPositions[1].x, screenPositions[2].x }));
        const int maxX = RasterizerUtils::ClampMax(std::max({ screenPositions[0].x, screenPositions[1].x, screenPositions[2].x }), width);
        const int minY = RasterizerUtils::ClampMin(std::min({ screenPositions[0].y, screenPositions[1].y, screenPositions[2].y }));
        const int maxY = RasterizerUtils::ClampMax(std::max({ screenPositions[0].y, screenPositions[1].y, screenPositions[2].y }), height);
        if (minX > maxX || minY > maxY)
        {
            continue;
        }

        const float area = RasterizerUtils::EdgeFunction(screenPositions[0], screenPositions[1], screenPositions[2]);
        if (std::abs(area) < RasterizerUtils::EPSILON)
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
                    // 逐通道线性插值：三个顶点的颜色分别乘以自己的重心坐标
                    // 权重后相加（三个权重之和为 1）。
                    Color color1 = colors[0] * w0;
                    Color color2 = colors[1] * w1;
                    Color color3 = colors[2] * w2;
                    glm::u8vec4 pixel = color1.getPixelColor(ColorFormat::RGBA8888) +
                                        color2.getPixelColor(ColorFormat::RGBA8888) +
                                        color3.getPixelColor(ColorFormat::RGBA8888);
                    pixel.a = 255;
                    colorBuffer[index] = pixel;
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

const std::vector<glm::u8vec4>& Rasterizer::GetColorBuffer() const
{
    return colorBuffer;
}
