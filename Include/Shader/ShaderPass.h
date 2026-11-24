#pragma once
#include "Light/LightConfig.h"
#include "Objects/Light.h"
#include "Fragment/Fragment.h"


/// @brief ShaderPass 类表示一个着色器渲染通道，负责处理特定的渲染阶段或效果。
class ShaderPass
{
private:
    std::vector<glm::u8vec4> colorBuffer; ///< 存储颜色缓冲区的向量，用于保存渲染结果。
    int width;
    int height;

    // 本帧已写片元的像素包围盒（用于把裂缝修补/抗锯齿限制在模型覆盖区域，
    // 避免对整屏 92 万像素做全量后处理）。空包围盒时 max < min。
    int dirtyMinX = 0;
    int dirtyMaxX = -1;
    int dirtyMinY = 0;
    int dirtyMaxY = -1;
    // 后处理复用的缓冲（在 Resize 里分配，避免每帧堆分配）。
    std::vector<float> aaSamples;          // 亮度
    std::vector<glm::u8vec4> aaResult;     // 抗锯齿输出副本
    std::vector<std::vector<float>> LightDepthBuffer; // 光照深度缓冲，用于存储每个光源的深度信息
public:
    void HandleLight(const std::vector<std::pair<std::size_t, Fragment>>& fragments,
         const std::vector<Light>& lights, const glm::vec3& cameraPosition, const WorldLightConfig& lightConfig);
    void ApplyAntiAliasing();
    void SetFXAAParameters(int width, int height,
        int dirtyMinX, int dirtyMaxX, int dirtyMinY, int dirtyMaxY);

    const std::vector<glm::u8vec4>& GetColorBuffer() const { return colorBuffer; }

    // 生成阴影贴图,每个light生成一个深度贴图,用于后续的光照计算
    void GenerateShadowMaps(const std::vector<Light>& lights, const std::vector<std::array<Vertex, 3>>& allTriangles);

    void HandleShadow(const std::vector<std::pair<std::size_t, Fragment>>& fragments,
        const std::vector<Light>& lights, const glm::vec3& cameraPosition);

    void RasterizeShadowDepth(const std::vector<std::array<Vertex, 3>>& triangles, const glm::mat4& lightSpaceMatrix, std::vector<float>& depthMap);

    bool IsOutsideScreen(const std::array<glm::vec4, 3>& triangle) const;
};