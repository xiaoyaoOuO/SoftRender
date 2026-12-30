#pragma once

#include "Renderer/Vulkan/Buffer.h"
#include <array>
#include <cstddef>
#include <glm/glm.hpp>

namespace Render
{
// 图形与计算管线共用 std430 缓冲，后面依次绑定主相机和反射阴影图的颜色附件。
enum Binding : uint32_t
{
    Frame, Mesh, Materials, Textures, EnvironmentMap, Lights, Fragments, Coverage,
    ShadowMaps, Depths, Scene, Output, PreviousHistory, NextHistory, SsdoResults, BufferCount,
    RadianceDepth = BufferCount, SurfaceChange, RsmFlux, RsmNormal, DiffuseIbl, BindingCount
};
enum class Pass { Ssdo, SsdoFilter, Resolve, Taa, Fxaa, Count };

struct ShadowPass
{
    glm::vec4 source; // 平行光为传播方向 (w=0)，透视视图为灯位 (w=1)
    uint32_t view; // 已加帧槽基址
};

static_assert(sizeof(ShadowPass) == 20 && offsetof(ShadowPass, view) == 16);

class Pipelines
{
public:
    explicit Pipelines(Device& gpu);
    ~Pipelines();
    Pipelines(const Pipelines&) = delete;
    Pipelines& operator=(const Pipelines&) = delete;

    void Initialize();
    void Update(const std::array<Buffer,BufferCount>& buffers, bool swapHistory,
                VkImageView radianceDepth, VkImageView surfaceChange, VkImageView rsmFlux, VkImageView rsmNormal,
                VkImageView diffuseIbl);
    void Bind(VkCommandBuffer cmd) const;
    void Dispatch(VkCommandBuffer cmd, Pass pass, uint32_t x, uint32_t y = 1) const;
    void SetShadow(VkCommandBuffer cmd, const ShadowPass& shadow) const;
    void Resolve(VkCommandBuffer cmd, VkRect2D region) const;

    VkPhysicalDeviceLimits limits{};
    VkPipelineLayout layout{};

private:
    VkDevice device;
    VkDescriptorSetLayout bindings{};
    VkDescriptorPool pool{};
    VkDescriptorSet descriptors{};
    VkSampler sampler{};
    std::array<VkPipeline,static_cast<size_t>(Pass::Count)> pipelines{};
};

class ShaderModule
{
public:
    ShaderModule(VkDevice device, std::span<const uint32_t> code, VkShaderStageFlagBits type);
    ~ShaderModule();
    ShaderModule(const ShaderModule&) = delete;
    ShaderModule& operator=(const ShaderModule&) = delete;

    VkPipelineShaderStageCreateInfo stage{};

private:
    VkDevice device;
};
}
