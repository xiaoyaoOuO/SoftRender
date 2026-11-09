#pragma once
#include "glm/glm.hpp"
#include "Vertex/Vertex.h"
#include <array>
#include <vector>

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
    void Clear(const glm::vec4& color);

    // 光栅化 NDC 空间中的三角形：position.xyz 应位于 [-1, 1]^3 内，
    // color 为需要插值的逐顶点颜色。
    void Rasterize(const std::vector<std::array<Vertex, 3>>& triangles);

    int GetWidth() const;
    int GetHeight() const;

    // 行主序的 RGBA 颜色缓冲，第 0 行是图像顶部那一行。
    const std::vector<glm::vec4>& GetColorBuffer() const;

private:
    std::vector<glm::vec4> colorBuffer; // 存储像素颜色的帧缓冲
    std::vector<float> depthBuffer; // 存储 NDC 深度值的深度缓冲

    int width;  // 帧缓冲宽度
    int height; // 帧缓冲高度
};
