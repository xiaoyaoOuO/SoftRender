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
    // 从 SPIR-V 字节码创建着色器模块，供创建管线时指定该阶段要运行的程序。
    CheckVulkan(vkCreateShaderModule(device, &info, nullptr, &stage.module), "Load shader");
}

ShaderModule::~ShaderModule()
{
    // 释放临时着色器模块，已创建的管线可以独立运行。
    vkDestroyShaderModule(device, stage.module, nullptr);
}

Pipelines::Pipelines(Device& gpu) : device(gpu.device)
{
    VkPhysicalDeviceProperties properties{};
    // 查询物理设备的硬件限制，用于检查图像尺寸、缓冲区大小和计算工作组数量。
    vkGetPhysicalDeviceProperties(gpu.physical, &properties);
    limits = properties.limits;
}

Pipelines::~Pipelines()
{
    for (auto pipeline : pipelines)
    {
        // 逐个销毁用于画面合成和抗锯齿的计算管线，释放设备资源。
        vkDestroyPipeline(device, pipeline, nullptr);
    }
    // 销毁图形和计算管线共用的布局，回收描述资源绑定和推送常量范围的对象。
    vkDestroyPipelineLayout(device, layout, nullptr);
    // 销毁描述符池，一并释放从这个池中分配的场景描述符集。
    vkDestroyDescriptorPool(device, pool, nullptr);
    // 销毁描述符集布局，释放定义各个资源槽位的对象。
    vkDestroyDescriptorSetLayout(device, bindings, nullptr);
    // 销毁读取场景图像时共用的采样器，释放其占用的资源。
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
        const auto stage = i == RsmFlux || i == RsmNormal ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_COMPUTE_BIT;
        entries[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, stage, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo setInfo{};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setInfo.bindingCount = BindingCount;
    setInfo.pBindings = entries.data();
    // 创建描述符集布局，规定每个绑定位置接收哪种资源、哪些着色器阶段能访问它。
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
    // 创建描述符池，为一套场景缓冲区和图像采样器的描述符预留空间。
    CheckVulkan(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool), "Create scene pool");
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = pool;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &bindings;
    // 按布局从池中分配一个描述符集，用它记录着色器各个绑定位置对应的实际资源。
    CheckVulkan(vkAllocateDescriptorSets(device, &allocate, &descriptors), "Allocate scene descriptors");

    VkSamplerCreateInfo sample{};
    sample.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sample.magFilter = sample.minFilter = VK_FILTER_NEAREST;
    // 创建最近邻采样器，供主相机读取反射阴影图及合成阶段读取场景附件时共用。
    CheckVulkan(vkCreateSampler(device, &sample, nullptr, &sampler), "Create scene sampler");

    const VkPushConstantRange range{pushStages, 0, sizeof(ShadowPass)};
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &bindings;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;
    // 创建共用的管线布局，约定图形和计算着色器如何接收描述符集和推送常量。
    CheckVulkan(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout), "Create scene layout");

    const std::span<const uint32_t> shaders[] = {
        Shader::Ssdo, Shader::SsdoFilter, Shader::Resolve, Shader::Taa, Shader::Fxaa
    };
    static_assert(std::size(shaders) == static_cast<size_t>(Pass::Count));
    for (size_t i = 0; i < pipelines.size(); ++i)
    {
        ShaderModule module(device, shaders[i], VK_SHADER_STAGE_COMPUTE_BIT);
        VkComputePipelineCreateInfo pipeline{};
        pipeline.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        pipeline.layout = layout;
        pipeline.stage = module.stage;
        // 为当前计算着色器创建管线，便于按需调度画面合成或抗锯齿任务。
        CheckVulkan(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &pipelines[i]),
                    "Create compute pipeline");
    }
}

void Pipelines::Update(const std::array<Buffer,BufferCount>& buffers, bool swapHistory,
                       VkImageView radianceDepth, VkImageView surfaceChange, VkImageView rsmFlux, VkImageView rsmNormal,
                       VkImageView diffuseIbl)
{
    std::array<VkDescriptorBufferInfo,BufferCount> infos{};
    const VkDescriptorImageInfo images[] = {
        {sampler, radianceDepth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {sampler, surfaceChange, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {sampler, rsmFlux, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {sampler, rsmNormal, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {sampler, diffuseIbl, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}
    };
    static_assert(std::size(images) == BindingCount - BufferCount);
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
            const auto& buffer = buffers[swapHistory && (i == PreviousHistory || i == NextHistory) ? i^1u : i];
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
    // 将本帧的缓冲区和图像视图写入描述符集，让着色器使用正确的资源和历史帧数据。
    vkUpdateDescriptorSets(device, BindingCount, writes.data(), 0, nullptr);
}

void Pipelines::Bind(VkCommandBuffer cmd) const
{
    // 为图形管线绑定场景描述符集，让顶点和片元着色器能访问网格、材质等数据。
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &descriptors, 0, nullptr);
    // 为计算管线单独绑定同一描述符集，让计算着色器也能访问场景资源。
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &descriptors, 0, nullptr);
}

void Pipelines::SetShadow(VkCommandBuffer cmd, const ShadowPass& shadow) const
{
    // 传入光源方向或位置以及投影视图槽。
    vkCmdPushConstants(cmd, layout, pushStages, 0, sizeof(shadow), &shadow);
}

void Pipelines::Resolve(VkCommandBuffer cmd, VkRect2D region) const
{
    const auto [width, height] = region.extent;
    const glm::uvec4 rect(region.offset.x, region.offset.y, width, height);
    // 通过推送常量传入当前区域的起点和尺寸，让合成着色器只处理这块画面。
    vkCmdPushConstants(cmd, layout, pushStages, 0, sizeof(rect), &rect);
    Dispatch(cmd, Pass::Resolve, (width + PIXEL_GROUP - 1) / PIXEL_GROUP, (height + PIXEL_GROUP - 1) / PIXEL_GROUP);
}

void Pipelines::Dispatch(VkCommandBuffer cmd, Pass pass, uint32_t x, uint32_t y) const
{
    if (x > limits.maxComputeWorkGroupCount[0] || y > limits.maxComputeWorkGroupCount[1])
    {
        throw std::length_error("Compute dispatch exceeds device workgroup count");
    }
    // 绑定当前任务对应的计算管线，选定下一条调度命令要运行的着色器。
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines[static_cast<size_t>(pass)]);
    // 录制计算调度命令，让 GPU 用 x × y × 1 个工作组并行执行当前任务。
    vkCmdDispatch(cmd, x, y, 1);
}
}
