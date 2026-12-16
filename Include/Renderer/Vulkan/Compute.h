#pragma once

#include "Renderer/Vulkan/Buffer.h"
#include <array>
#include <glm/glm.hpp>

namespace Compute
{
// 各阶段共用同一套 std430 绑定，顺序与 Shaders 中的 binding 对应。
enum Binding : uint32_t
{
    Frame, Mesh, Materials, Textures, EnvironmentMap, Lights, Geometry, Tiles,
    ShadowMaps, Depths, Scene, Output, PreviousHistory, NextHistory, BindingCount
};
enum class Pass { Clip, Allocate, Fill, Visibility, Fit, Cast, Resolve, Taa, Fxaa, Count };

struct ShadowPass
{
    glm::vec4 direction;
    uint32_t light, offset;
};

class Kernels
{
public:
    explicit Kernels(Device& gpu);
    ~Kernels();
    Kernels(const Kernels&) = delete;
    Kernels& operator=(const Kernels&) = delete;

    void Initialize();
    void Bind(VkCommandBuffer cmd, const std::array<Buffer,BindingCount>& buffers, bool swapHistory);
    void Dispatch(Pass pass, uint32_t x, uint32_t y = 1) const;
    void SetShadow(const ShadowPass& shadow) const;
    void Barrier(bool toTransfer = false) const;

    VkPhysicalDeviceLimits limits{};
private:
    VkCommandBuffer command{};
    VkDevice device;
    VkDescriptorSetLayout bindings{};
    VkDescriptorPool pool{};
    VkDescriptorSet descriptors{};
    VkPipelineLayout layout{};
    std::array<VkPipeline,static_cast<size_t>(Pass::Count)> pipelines{};
};
}
