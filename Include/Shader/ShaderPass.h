#pragma once
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

#include "Fragment/Fragment.h"
#include "Light/LightConfig.h"
#include "Objects/Light.h"
#include "glm/glm.hpp"

/// @brief ShaderPass 类表示一个着色器渲染通道，负责处理特定的渲染阶段或效果。
class ShaderPass
{
public:
    // 阴影贴图分辨率和屏幕保持一致
    int SHADOW_MAP_SIZE = 2048;

    void HandleLight(const std::vector<std::pair<std::size_t, Fragment>>& fragments,
         const std::vector<Light>& lights, const glm::vec3& cameraPosition, const WorldLightConfig& lightConfig);
    void ApplyAntiAliasing();
    void SetFXAAParameters(int width, int height,
        int dirtyMinX, int dirtyMaxX, int dirtyMinY, int dirtyMaxY);

    const std::vector<glm::u8vec4>& GetColorBuffer() const { return colorBuffer; }

    // 为所有平行光生成（每帧重建）阴影贴图。必须在 HandleLight 之前调用。
    //   sceneTriangles  - 场景全部几何，用于拟合光源的正交视锥（阴影贴图要覆盖接收者）；
    //   casterTriangles - 只包含投射者（Object::CastsShadow() 为 true 的物体），
    //                     用于深度通道的光栅化，省掉纯接收者（如地面）的开销。
    // 点光源 / 聚光灯需要 cube shadow map，目前不生成阴影（它们的阴影贴图保持无效）。
    void GenerateShadowMaps(const std::vector<Light>& lights,
        const std::vector<std::array<Vertex, 3>>& sceneTriangles,
        const std::vector<std::array<Vertex, 3>>& casterTriangles);

private:
    // 一个平行光的阴影贴图。正交投影按整个场景（所有三角形的世界空间 AABB）拟合，
    // 深度存的是「沿光线传播方向的世界距离」：数值越小越靠近光源，便于直接用
    // 世界单位做偏移（bias）。
    struct ShadowMap
    {
        bool valid = false;
        int size = 0;
        glm::mat4 lightSpaceMatrix{1.0f};           // 世界空间 -> 光源裁剪空间
        glm::vec3 lightDirection{0.0f, -1.0f, 0.0f}; // 光的传播方向（单位向量）
        float texelWorldSize = 0.0f;                 // 一个纹素覆盖的世界尺寸（用于计算 bias）
        std::vector<float> depth;                    // 行主序深度缓冲
    };

    // 在光源空间里把三角形光栅化成深度贴图（正交投影，直接取最小深度）。
    void RasterizeShadowMap(const std::vector<std::array<Vertex, 3>>& triangles, ShadowMap& shadowMap) const;

    // 返回 0..1 的可见度：1 = 完全受光，0 = 完全在阴影里。用 3x3 PCF 柔化阴影边缘。
    float ComputeShadowFactor(const ShadowMap& shadowMap, const glm::vec3& worldPosition,
        const glm::vec3& worldNormal) const;

    std::vector<glm::u8vec4> colorBuffer; ///< 存储颜色缓冲区的向量，用于保存渲染结果。
    int width = 0;
    int height = 0;

    // 本帧已写片元的像素包围盒（用于把裂缝修补/抗锯齿限制在模型覆盖区域，
    // 避免对整屏 92 万像素做全量后处理）。空包围盒时 max < min。
    int dirtyMinX = 0;
    int dirtyMaxX = -1;
    int dirtyMinY = 0;
    int dirtyMaxY = -1;
    // 后处理复用的缓冲（在 Resize 里分配，避免每帧堆分配）。
    std::vector<float> aaSamples;          // 亮度
    std::vector<glm::u8vec4> aaResult;     // 抗锯齿输出副本
    std::vector<ShadowMap> shadowMaps;     // 与 lights 一一对应（下标相同）
};
