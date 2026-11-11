#pragma once
#include "glm/glm.hpp"
#include "Vertex/Vertex.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

class RasterizerUtils
{
public:
    // 边函数/内部判定使用的容差，也用于拒绝退化三角形。
    static inline const float EPSILON = 1e-5f;
    // 深度缓冲的“无穷远”初始值（值越小表示越近）。
    static inline const float MAX_DEPTH = std::numeric_limits<float>::max();

    // 屏幕空间中三角形 (a, b, p) 的有符号面积（面积的两倍）。
    // 其符号表示三角形的绕序。
    static float EdgeFunction(const glm::vec2& a, const glm::vec2& b, const glm::vec2& p)
    {
        return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
    }

    // 将包围盒边界取整，并钳制到 [0, size - 1] 范围内。
    static int ClampMin(float value)
    {
        return std::max(0, static_cast<int>(std::floor(value)));
    }

    static int ClampMax(float value, int size)
    {
        return std::min(size - 1, static_cast<int>(std::ceil(value)));
    }
};

// CPU 光栅化器。它接收已经处于归一化设备坐标（NDC）中的三角形
// （已完成透视除法），把着色后的像素写入颜色缓冲和深度缓冲。
class Rasterizer
{
public:
    Rasterizer();
    Rasterizer(int width, int height);
    ~Rasterizer();

    // 为新的帧缓冲尺寸分配颜色/深度缓冲（尺寸至少为 1x1）。
    void Resize(int width, int height);

    // 用单一颜色填充颜色缓冲，并重置深度缓冲。
    void Clear(const Color& color);

    // 光栅化 NDC 空间中的三角形：position.xyz 应位于 [-1, 1]^3 内，
    // color 为需要插值的逐顶点颜色。
    void Rasterize(const std::vector<std::array<Vertex, 3>>& triangles);

    int GetWidth() const;
    int GetHeight() const;

    // 行主序的 RGBA 颜色缓冲，第 0 行是图像顶部那一行。
    const std::vector<glm::u8vec4>& GetColorBuffer() const;

private:
    std::vector<glm::u8vec4> colorBuffer; // 存储像素颜色的帧缓冲
    std::vector<float> depthBuffer; // 存储 NDC 深度值的深度缓冲

    int width;  // 帧缓冲宽度
    int height; // 帧缓冲高度
};
