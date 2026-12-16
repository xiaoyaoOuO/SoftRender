#include "Renderer/Vulkan/Compute.h"
#include "Shaders.h"

#include <stdexcept>

namespace Compute
{
Kernels::Kernels(Device& gpu) : device(gpu.device)
{
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu.physical, &properties);
    limits = properties.limits;
}

Kernels::~Kernels()
{
    for (auto pipeline : pipelines)
    {
        vkDestroyPipeline(device, pipeline, nullptr);
    }
    vkDestroyPipelineLayout(device, layout, nullptr);
    vkDestroyDescriptorPool(device, pool, nullptr);
    vkDestroyDescriptorSetLayout(device, bindings, nullptr);
}

void Kernels::Initialize()
{
    std::array<VkDescriptorSetLayoutBinding,BindingCount> entries{};
    for (uint32_t i = 0; i < entries.size(); ++i)
    {
        entries[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo setInfo{};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setInfo.bindingCount = BindingCount;
    setInfo.pBindings = entries.data();
    CheckVulkan(vkCreateDescriptorSetLayout(device,&setInfo,nullptr,&bindings), "Create compute bindings");

    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, BindingCount};
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &size;
    CheckVulkan(vkCreateDescriptorPool(device,&poolInfo,nullptr,&pool), "Create compute pool");
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = pool;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &bindings;
    CheckVulkan(vkAllocateDescriptorSets(device,&allocate,&descriptors), "Allocate compute descriptors");

    const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(ShadowPass)};
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &bindings;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;
    CheckVulkan(vkCreatePipelineLayout(device,&layoutInfo,nullptr,&layout), "Create compute layout");

    const std::span<const uint32_t> shaders[] = {
        Shader::Clip, Shader::Allocate, Shader::Fill, Shader::Visibility, Shader::Fit,
        Shader::Cast, Shader::Resolve, Shader::Taa, Shader::Fxaa
    };
    static_assert(std::size(shaders) == static_cast<size_t>(Pass::Count));
    for (size_t i = 0; i < pipelines.size(); ++i)
    {
        VkShaderModuleCreateInfo module{};
        module.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module.codeSize = shaders[i].size_bytes();
        module.pCode = shaders[i].data();
        VkComputePipelineCreateInfo pipeline{};
        pipeline.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        pipeline.layout = layout;
        pipeline.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        pipeline.stage.pName = "main";
        CheckVulkan(vkCreateShaderModule(device,&module,nullptr,&pipeline.stage.module), "Load compute shader");
        const auto result = vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&pipeline,nullptr,&pipelines[i]);
        vkDestroyShaderModule(device,pipeline.stage.module,nullptr);
        CheckVulkan(result, "Create compute pipeline");
    }
}

void Kernels::Bind(VkCommandBuffer cmd, const std::array<Buffer,BindingCount>& buffers, bool swapHistory)
{
    command = cmd;
    std::array<VkDescriptorBufferInfo,BindingCount> infos{};
    std::array<VkWriteDescriptorSet,BindingCount> writes{};
    for (uint32_t i = 0; i < BindingCount; ++i)
    {
        const auto& buffer = buffers[swapHistory && i >= PreviousHistory ? i^1u : i];
        infos[i] = {buffer.handle, 0, buffer.size};
        auto& write = writes[i];
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = descriptors;
        write.dstBinding = i;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.descriptorCount = 1;
        write.pBufferInfo = &infos[i];
    }
    vkUpdateDescriptorSets(device,BindingCount,writes.data(),0,nullptr);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&descriptors,0,nullptr);
}

void Kernels::SetShadow(const ShadowPass& shadow) const
{
    vkCmdPushConstants(command,layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(shadow),&shadow);
}

void Kernels::Dispatch(Pass pass, uint32_t x, uint32_t y) const
{
    if (!x || !y)
    {
        return;
    }
    if (x > limits.maxComputeWorkGroupCount[0] || y > limits.maxComputeWorkGroupCount[1])
    {
        throw std::length_error("Compute dispatch exceeds device workgroup count");
    }
    vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,pipelines[static_cast<size_t>(pass)]);
    vkCmdDispatch(command,x,y,1);
}

void Kernels::Barrier(bool toTransfer) const
{
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = toTransfer ? VK_ACCESS_TRANSFER_READ_BIT :
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         toTransfer ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0,1,&barrier,0,nullptr,0,nullptr);
}
}
