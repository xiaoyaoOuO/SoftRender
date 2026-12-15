#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "Fragment/Fragment.h"
#include "Light/LightConfig.h"
#include "Light/Ltc.h"
#include "Objects/Light.h"
#include "Rasterizer/Rasterizer.h"
#include "Utility/RenderCommon.h"
#include "glm/glm.hpp"

class PthreadPool;
class Environment;

struct ShadowCasterTriangle
{
    std::array<Vertex, 3> vertices;
    const Material* maskMaterial;
};

struct ShadingDiagnostics
{
    std::size_t texturedFragments = 0;
    std::size_t textureSamples = 0;
};

/// @brief ShaderPass 类表示一个着色器渲染通道，负责处理特定的渲染阶段或效果。
class ShaderPass
{
public:
    // 阴影贴图边长。固定常量，不再随 framebuffer 尺寸变化
    static constexpr int SHADOW_MAP_SIZE = RenderCommon::Shadow::MapSize;

    void Shade(const Rasterizer& rasterizer, const std::vector<Light>& lights,
        const glm::vec3& cameraPosition, const WorldLightConfig& lightConfig, PthreadPool& workers,
        const Environment* environment = nullptr);
    void BeginFrame(int width, int height, std::span<const glm::u8vec4> background = {});
    void ApplyFxaa(const Rasterizer& rasterizer, PthreadPool& workers);

    const std::vector<glm::u8vec4>& GetColorBuffer() const { return colorBuffer; }
    std::span<const std::uint8_t> GetShadowChanges() const { return shadowChanges; }
    std::span<const std::uint8_t> GetBlendCoverage() const { return blendCoverage; }

    ///@brief 为所有平行光生成阴影贴图。必须在 Shade 之前调用。
    ///@param lights - 场景中的光源列表。
    ///@param casterTriangles - 只包含投射者（Object::CastsShadow() 为 true 的物体），用于拟合包围球和深度通道的光栅化。
    ///@param comparePrevious - 保留上一帧的阴影贴图，用于 TAA 判断遮挡变化。
    ///@note 点光源 / 聚光灯需要 cube shadow map，目前不生成阴影（它们的阴影贴图保持无效）。
    void GenerateShadowMaps(const std::vector<Light>& lights,
        const std::vector<ShadowCasterTriangle>& casterTriangles, bool comparePrevious);

private:
    template<bool UseIbl>
    void ShadeBand(const Rasterizer& rasterizer, std::size_t band,
        const std::vector<Light>& lights, const glm::vec3& cameraPosition,
        const WorldLightConfig& lightConfig, const Environment* environment, const PthreadPool& workers);

    template<bool UseIbl>
    glm::vec3 ShadeFragment(const Fragment& fragment, const std::vector<Light>& lights,
        const glm::vec3& cameraPosition, const WorldLightConfig& lightConfig,
        const Environment* environment, const glm::vec3& environmentTerm, std::uint8_t* shadowChange) const;

    // PCF 采样核规模：每个像素 8 个 Vogel 盘采样点 + 16 种预旋转角度。
    static constexpr int PCF_TAP_COUNT = RenderCommon::Shadow::PcfTapCount;
    static constexpr int PCF_ROTATION_COUNT = RenderCommon::Shadow::PcfRotationCount;

    // 一个平行光的阴影贴图。
    // 与世界空间的关系全部写成仿射系数（几个 dot 就能算出贴图坐标），这样片元侧
    // 不需要做任何 mat4 乘法：
    //     texelX = dot(texelAxisX, p) + texelOffset.x      （p 为世界位置）
    //     depth  = dot(lightDirection, p)                  （沿光传播方向的世界距离）
    // 深度量化成 uint16 存放：0xFFFF 表示「这个纹素没有遮挡物」。
    struct ShadowMap
    {
        bool valid = false;
        int size = 0;                                ///< 贴图边长（当前恒为 SHADOW_MAP_SIZE）
        glm::vec3 lightDirection{0.0f, -1.0f, 0.0f}; ///< 光的传播方向（单位向量）
        glm::vec3 texelAxisX{0.0f};                  ///< 世界位置 -> 贴图 x 的仿射系数
        glm::vec3 texelAxisY{0.0f};                  ///< 世界位置 -> 贴图 y 的仿射系数
        glm::vec2 texelOffset{0.0f};                 ///< 上述仿射变换的常数项（纹素单位）
        float texelWorldSize = 0.0f;                 ///< 一个纹素覆盖的世界尺寸（bias 全部按它换算）
        float depthQuantScale = 1.0f;                ///< 世界深度 -> uint16 的缩放
        float depthQuantOffset = 0.0f;               ///< 世界深度 -> uint16 的偏移
        std::vector<std::uint16_t> depth;            ///< 行主序量化深度，size*size

        bool operator==(const ShadowMap&) const = default;
    };

    // 在光源空间里把三角形光栅化成量化深度贴图（正交投影，取最小深度）。
    void RasterizeShadowMap(const std::vector<ShadowCasterTriangle>& triangles, ShadowMap& shadowMap) const;

    // 返回 0..1 的可见度：1 = 完全受光，0 = 完全在阴影里。
    // nDotL 由调用方算好传入（它已经算过 dot(normal, lightDir)，避免重复计算）。
    // 阴影本体（自阴影）走 1 tap 快速路径，其余用 8 tap 的旋转 Vogel 盘 PCF 得到平滑半影。
    float ComputeShadowFactor(const ShadowMap& shadowMap, const glm::vec3& worldPosition,
        const glm::vec3& worldNormal, float nDotL) const;

    std::vector<glm::u8vec4> colorBuffer; ///< 存储颜色缓冲区的向量，用于保存渲染结果。
    std::vector<std::uint8_t> shadowChanges; // 同一世界位置的直接光可见度变化，255 表示完全改变。
    std::vector<std::uint8_t> blendCoverage;
    std::vector<glm::ivec4> blendBandBounds; // minX, maxX, minY, maxY
    struct BlendScratch
    {
        std::vector<std::uint32_t> heads;
        std::vector<Rasterizer::BlendHit> hits;
        std::vector<std::uint32_t> sorted;
    };
    std::vector<BlendScratch> blendScratch;
    // 后处理缓冲随帧缓冲尺寸分配，供各帧复用。
    std::vector<float> aaSamples;          // 亮度
    std::vector<glm::u8vec4> aaResult;     // 抗锯齿输出副本
    std::vector<Ltc::Rectangle> rectangles;// 预计算的 LTC 矩形光源数据，供片元着色器使用。
    std::vector<ShadowMap> shadowMaps;     // 与 lights 一一对应（下标相同）
    std::vector<ShadowMap> previousShadowMaps;
    std::vector<std::uint8_t> shadowMapChanged;

    // 预旋转的 PCF 采样核：[rotation * PCF_TAP_COUNT + tap]，单位是纹素（半径已乘进去）。
    // 每个像素按自己的纹素坐标挑一个角度，把 8 个采样点的 9 级量化打散成细抖动，
    // 避免边缘出现等值线状的条带；用纹素坐标做哈希（而不是屏幕坐标）可以让抖动
    // 图案跟着贴图走，相机移动时不会“爬”。
    std::array<glm::vec2, PCF_ROTATION_COUNT * PCF_TAP_COUNT> shadowKernel{};
    bool shadowKernelReady = false;
};
