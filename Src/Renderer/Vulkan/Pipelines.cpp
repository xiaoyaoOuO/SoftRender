#include "Renderer/Vulkan/Pipelines.h"
#include "Common/Constants.h"
#include "Shaders.h"

#include <stdexcept>

namespace Render
{
namespace
{
constexpr VkShaderStageFlags pushStages = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT;
}

ShaderModule::ShaderModule(VkDevice device, std::span<const uint32_t> code, VkShaderStageFlagBits type)
    : device(device)
{
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = code.size_bytes();
    info.pCode = code.data();
    stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stage.stage = type;
    stage.pName = "main";
    CheckVulkan(vkCreateShaderModule(device, &info, nullptr, &stage.module), "Load shader");
}

ShaderModule::~ShaderModule()
{
    vkDestroyShaderModule(device, stage.module, nullptr);
}

Pipelines::Pipelines(Device& gpu) : device(gpu.device)
{
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu.physical, &properties);
    limits = properties.limits;
}

Pipelines::~Pipelines()
{
    for (auto pipeline : pipelines)
    {
        vkDestroyPipeline(device, pipeline, nullptr);
    }
    vkDestroyPipelineLayout(device, layout, nullptr);
    vkDestroyDescriptorPool(device, pool, nullptr);
    vkDestroyDescriptorSetLayout(device, bindings, nullptr);
    vkDestroySampler(device, sampler, nullptr);
}

void Pipelines::Initialize()
{
    std::array<VkDescriptorSetLayoutBinding,BindingCount> entries{};
    for (uint32_t i = 0; i < BufferCount; ++i)
    {
        VkShaderStageFlags stages = VK_SHADER_STAGE_COMPUTE_BIT;
        if (i == Frame || i == Mesh || i == Materials || i == ShadowMaps)
        {
            stages |= VK_SHADER_STAGE_VERTEX_BIT;
        }
        if (i <= Depths && i != Mesh)
        {
            stages |= VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        entries[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, stages, nullptr};
    }
    for (uint32_t i = BufferCount; i < BindingCount; ++i)
    {
        entries[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo setInfo{};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setInfo.bindingCount = BindingCount;
    setInfo.pBindings = entries.data();
    CheckVulkan(vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &bindings), "Create scene bindings");

    const VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, BufferCount},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, BindingCount - BufferCount}
    };
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = std::size(sizes);
    poolInfo.pPoolSizes = sizes;
    CheckVulkan(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool), "Create scene pool");
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = pool;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &bindings;
    CheckVulkan(vkAllocateDescriptorSets(device, &allocate, &descriptors), "Allocate scene descriptors");

    VkSamplerCreateInfo sample{};
    sample.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sample.magFilter = sample.minFilter = VK_FILTER_NEAREST;
    CheckVulkan(vkCreateSampler(device, &sample, nullptr, &sampler), "Create scene sampler");

    const VkPushConstantRange range{pushStages, 0, sizeof(ShadowPass)};
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &bindings;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;
    CheckVulkan(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout), "Create scene layout");

    const std::span<const uint32_t> shaders[] = {Shader::Fit, Shader::Resolve, Shader::Taa, Shader::Fxaa};
    static_assert(std::size(shaders) == static_cast<size_t>(Pass::Count));
    for (size_t i = 0; i < pipelines.size(); ++i)
    {
        ShaderModule module(device, shaders[i], VK_SHADER_STAGE_COMPUTE_BIT);
        VkComputePipelineCreateInfo pipeline{};
        pipeline.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        pipeline.layout = layout;
        pipeline.stage = module.stage;
        CheckVulkan(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &pipelines[i]),
                    "Create compute pipeline");
    }
}

void Pipelines::Update(const std::array<Buffer,BufferCount>& buffers, bool swapHistory,
                       VkImageView radianceDepth, VkImageView surfaceChange)
{
    std::array<VkDescriptorBufferInfo,BufferCount> infos{};
    const VkDescriptorImageInfo images[] = {
        {sampler, radianceDepth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {sampler, surfaceChange, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}
    };
    std::array<VkWriteDescriptorSet,BindingCount> writes{};
    for (uint32_t i = 0; i < BindingCount; ++i)
    {
        auto& write = writes[i];
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = descriptors;
        write.dstBinding = i;
        write.descriptorCount = 1;
        if (i < BufferCount)
        {
            const auto& buffer = buffers[swapHistory && i >= PreviousHistory ? i^1u : i];
            infos[i] = {buffer.handle, 0, buffer.size};
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = &infos[i];
        }
        else
        {
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &images[i - BufferCount];
        }
    }
    vkUpdateDescriptorSets(device, BindingCount, writes.data(), 0, nullptr);
}

void Pipelines::Bind(VkCommandBuffer cmd) const
{
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &descriptors, 0, nullptr);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &descriptors, 0, nullptr);
}

void Pipelines::SetShadow(VkCommandBuffer cmd, const ShadowPass& shadow) const
{
    vkCmdPushConstants(cmd, layout, pushStages, 0, sizeof(shadow), &shadow);
}

void Pipelines::Resolve(VkCommandBuffer cmd, VkRect2D region) const
{
    const auto [width, height] = region.extent;
    const glm::uvec4 rect(region.offset.x, region.offset.y, width, height);
    vkCmdPushConstants(cmd, layout, pushStages, 0, sizeof(rect), &rect);
    Dispatch(cmd, Pass::Resolve, (width + PIXEL_GROUP - 1) / PIXEL_GROUP, (height + PIXEL_GROUP - 1) / PIXEL_GROUP);
}

void Pipelines::Dispatch(VkCommandBuffer cmd, Pass pass, uint32_t x, uint32_t y) const
{
    if (x > limits.maxComputeWorkGroupCount[0] || y > limits.maxComputeWorkGroupCount[1])
    {
        throw std::length_error("Compute dispatch exceeds device workgroup count");
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines[static_cast<size_t>(pass)]);
    vkCmdDispatch(cmd, x, y, 1);
}
}
