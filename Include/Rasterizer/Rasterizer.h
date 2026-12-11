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

class PthreadPool;

class RasterizerUtils
{
public:
    // 边函数/内部判定使用的容差，也用于拒绝退化三角形。
    static inline const float EPSILON = 1e-6f;
    // 深度缓冲的“无穷远”初始值（值越小表示越近）。
    static inline const float MAX_DEPTH = std::numeric_limits<float>::max();
    // 获胜三角形索引表的哨兵：该像素没有通过深度测试的三角形。
    static constexpr std::size_t NO_TRIANGLE = std::numeric_limits<std::size_t>::max();

    // 屏幕空间中三角形 (a, b, p) 的有符号面积（面积的两倍）。
    // 其符号表示三角形的绕序。
    static float EdgeFunction(const glm::vec2& a, const glm::vec2& b, const glm::vec2& p)
    {
        return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
    }

    // 将边规范到正面积绕序。反向共享边的系数恰好互为相反数。
    struct TopLeftEdge
    {
        double x = 0.0, y = 0.0, constant = 0.0;
        bool ownsBoundary = false;

        TopLeftEdge() = default;
        TopLeftEdge(glm::dvec2 from, glm::dvec2 to, bool reverse)
        {
            if (reverse)
            {
                std::swap(from, to);
            }
            // 计算边函数的系数：f(p) = x * p.x + y * p.y + constant
            x = from.y - to.y;
            y = to.x - from.x;
            constant = from.x * to.y - from.y * to.x; // from cross to
            ownsBoundary = x > 0.0 || (x == 0.0 && y > 0.0);
        }

        // 计算sample点到边的有符号距离（正值表示在边的左侧，负值表示在右侧）。
        double Evaluate(double sampleX, double sampleY) const { return x * sampleX + y * sampleY + constant; }
        bool Contains(double value) const { return value > 0.0 || (value == 0.0 && ownsBoundary); }
    };

    static std::array<TopLeftEdge, 3> TopLeftEdges(const std::array<glm::vec2, 3>& positions, float area)
    {
        return {{
            {positions[1], positions[2], area < 0.0f},
            {positions[2], positions[0], area < 0.0f},
            {positions[0], positions[1], area < 0.0f},
        }};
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

// CPU 光栅化器。它接收已经处于归一化设备坐标（NDC）中的三角形，为通过深度测试的像素生成待着色片元。
class Rasterizer
{
public:
    Rasterizer();
    Rasterizer(int width, int height);
    ~Rasterizer();

    // 为新的帧缓冲尺寸分配深度和片元相关缓冲（尺寸至少为 1x1）。
    void Resize(int width, int height);

    // 光栅化 NDC 空间中的三角形：position.xyz 应位于 [-1, 1]^3 内，
    // color 为需要插值的逐顶点颜色。各行带独立重置并写入深度与片元。
    // trackSurfaces 开启后保留每个像素胜出的三角形的物体标记。
    void Rasterize(const std::vector<std::array<VertexOut, 3>>& triangles, PthreadPool& workers,
                   bool trackSurfaces = false);

    int GetWidth() const;
    int GetHeight() const;

    bool IsOutsideScreen(const std::array<VertexOut, 3>& triangle) const;

    using FragmentList = std::vector<std::pair<std::size_t, Fragment>>;
    std::size_t GetFragmentBandCount() const { return bands.size(); }
    const FragmentList& GetFragments(std::size_t band) const { return bands[band].fragments; }
    // 片元链表节点，记录一个像素的透明片元。
    struct BlendHit 
    {
        std::uint32_t triangle;
        std::uint32_t next;
        float depth;
        float alpha;
    };
    static constexpr std::uint32_t NO_BLEND_HIT = std::numeric_limits<std::uint32_t>::max();
    bool HasBlendTriangles() const { return hasBlendTriangles; }
    bool BandHasBlendTriangles(std::size_t band) const { return !bands[band].blendTriangles.empty(); }
    void CollectBlendHits(std::size_t band, std::vector<std::uint32_t>& heads, std::vector<BlendHit>& hits) const;
    Fragment GetBlendFragment(std::uint32_t triangle, int x, int y) const;

    // 光栅化完成后供 TAA 读出可见表面。两个缓冲使用与颜色缓冲相同的像素下标。
    const std::vector<float>& GetDepthBuffer() const { return depthBuffer; }
    // 背景像素为 0。关闭 trackSurfaces 时返回空缓冲。
    const std::vector<std::uint32_t>& GetSurfaceBuffer() const { return surfaceBuffer; }

private:
    struct PreparedTriangle;
    struct Band
    {
        std::vector<std::size_t> triangles;
        std::vector<std::uint32_t> blendTriangles;
        FragmentList fragments;
        int minX = 0;
        int maxX = -1;
        int minY = 0;
        int maxY = -1;
    };

    void PrepareTriangle(const std::array<VertexOut, 3>& triangle, PreparedTriangle& prepared) const;
    void RasterizeBand(std::size_t bandIndex);
    void GenerateFragments(Band& band);
    // 遍历可见的像素样本，记录深度
    template<bool TopLeft, class Visit>
    void VisitVisibleSamples(const PreparedTriangle& prepared, int firstRow, int rowCount, Visit visit) const;
    Fragment InterpolateFragment(const PreparedTriangle& prepared, int x, int y) const;

    std::vector<PreparedTriangle> preparedTriangles;
    std::vector<Band> bands;
    std::vector<float> depthBuffer; // 存储 NDC 深度值的深度缓冲
    std::vector<std::uint32_t> surfaceBuffer; // 可选，记录每个获胜片元的物体标记。
    // 每个像素记录本帧通过深度测试的 preparedTriangles 索引。
    std::vector<std::size_t> winningTriangle;
    bool hasBlendTriangles = false;
    bool hasMaskTriangles = false;

public:
    // 本帧已写片元的像素包围盒（用于把裂缝修补/抗锯齿限制在模型覆盖区域，
    // 避免对整屏 92 万像素做全量后处理）。空包围盒时 max < min。
    int dirtyMinX = 0;
    int dirtyMaxX = -1;
    int dirtyMinY = 0;
    int dirtyMaxY = -1;

private:
    void ResetDirtyBounds();

    int width;  // 帧缓冲宽度
    int height; // 帧缓冲高度
};
