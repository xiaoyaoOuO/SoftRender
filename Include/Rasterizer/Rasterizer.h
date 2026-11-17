#pragma once
#include "glm/glm.hpp"
#include "Vertex/Vertex.h"
#include "Fragment/Fragment.h"
#include "Objects/Light.h"
#include "Light/LightConfig.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

class RasterizerUtils
{
public:
    // 边函数/内部判定使用的容差，也用于拒绝退化三角形。
    static inline const float EPSILON = 1e-5f;
    // 深度缓冲的“无穷远”初始值（值越小表示越近）。
    static inline const float MAX_DEPTH = std::numeric_limits<float>::max();
    // 片元索引表里的哨兵：该像素没有片元。
    static inline const std::uint32_t NO_FRAGMENT = std::numeric_limits<std::uint32_t>::max();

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
    void Rasterize(const std::vector<std::array<VertexOut, 3>>& triangles);

    // debugUv 为 true 时直接把 UV 当成颜色输出并跳过光照（--debug-uv 调试用）。
    void HandleLight(std::vector<Light>& lights,const glm::vec3& cameraPosition, const WorldLightConfig& lightConfig);

    int GetWidth() const;
    int GetHeight() const;

    // 行主序的 RGBA 颜色缓冲，第 0 行是图像顶部那一行。
    const std::vector<glm::u8vec4>& GetColorBuffer() const;

    bool IsOutsideScreen(const std::array<VertexOut, 3>& triangle) const;


    /// @brief 将三角形的屏幕空间重心坐标转换为世界空间位置。
    /// @param triangle 三角形的三个顶点，包含世界空间位置。
    /// @param ScreenSpaceweights 屏幕空间的重心坐标。
    /// @param inv_w 透视除法的倒数，用于从 NDC 空间恢复到世界空间。
    /// @return 
    glm::vec4 GetVertexWorldPosition(const std::array<VertexOut, 3>& triangle, const std::array<float,3>& ScreenSpaceweights) const;

    //基本同上
    glm::vec3 GetVertexWorldNormal(const std::array<VertexOut, 3>& triangle, const std::array<float, 3>& ScreenSpaceweights) const;

    // 与 GetVertexWorldPosition 相同的 inv_w 透视校正，用于纹理坐标插值；
    glm::vec2 GetVertexUv(const std::array<VertexOut, 3>& triangle, const std::array<float, 3>& ScreenSpaceweights) const;

private:
    // 后处理抗锯齿（FXAA 简化版）：按亮度检测边缘方向，沿边缘做 5 抽头加权平均，
    void ApplyAntiAliasing();

    std::vector<glm::u8vec4> colorBuffer; // 存储像素颜色的帧缓冲
    std::vector<float> depthBuffer; // 存储 NDC 深度值的深度缓冲
    // 片元按光栅化顺序紧凑存放，像素 -> 槽位用一张索引表（RasterizerUtils::NO_FRAGMENT表示无片元）。
    std::vector<std::pair<std::size_t, Fragment>> fragments;
    std::vector<std::uint32_t> fragmentSlot;

    // 本帧已写片元的像素包围盒（用于把裂缝修补/抗锯齿限制在模型覆盖区域，
    // 避免对整屏 92 万像素做全量后处理）。空包围盒时 max < min。
    int dirtyMinX = 0;
    int dirtyMaxX = -1;
    int dirtyMinY = 0;
    int dirtyMaxY = -1;
    // 后处理复用的缓冲（在 Resize 里分配，避免每帧堆分配）。
    std::vector<float> aaSamples;          // 亮度
    std::vector<glm::u8vec4> aaResult;     // 抗锯齿输出副本

    void ResetDirtyBounds();

    int width;  // 帧缓冲宽度
    int height; // 帧缓冲高度
};
