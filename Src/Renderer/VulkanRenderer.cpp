#include "Renderer/VulkanRenderer.h"

#include "Material/Material.h"
#include "Renderer/FrameData.h"
#include "Renderer/LightingData.h"
#include "Renderer/Vulkan/Graphics.h"
#include "Renderer/Vulkan/Pipelines.h"
#include "Common/Constants.h"

#include <algorithm>
#include <stdexcept>
#include <string>

using namespace Render;

namespace
{
constexpr VkDeviceSize LayerBytes = sizeof(uint32_t) * LAYER_WORDS;
constexpr VkDeviceSize CounterOffset = 4 * sizeof(uint32_t);
constexpr auto shaderStages = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                              VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
constexpr auto shaderAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;

void Barrier(VkCommandBuffer cmd, VkPipelineStageFlags src, VkAccessFlags writes,
             VkPipelineStageFlags dst, VkAccessFlags reads)
{
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = writes;
    barrier.dstAccessMask = reads;
    // 插入内存屏障，让后续阶段能读到之前写入的数据。
    vkCmdPipelineBarrier(cmd, src, dst, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

// 只在网格或材质变化时检查。没有材质的面沿用顶点色，纯金属仍可在混合场景中挡光。
bool HasDiffuseSurface(const FrameInput& frame)
{
    for (const auto& mesh : frame.instances)
    {
        for (size_t i = 0; i < mesh.triangles.size(); ++i)
        {
            const auto index = i < mesh.materialIndices.size() ? mesh.materialIndices[i] : UINT32_MAX;
            if (index >= mesh.materials.size() || !mesh.materials[index])
            {
                return true;
            }
            const auto& m = *mesh.materials[index];
            if (m.GetMetallic() < 1 && m.GetAlphaMode() != AlphaMode::Blend &&
                (m.GetAlphaMode() != AlphaMode::Mask || m.GetOpacity() >= m.GetAlphaCutoff()))
            {
                return true;
            }
        }
    }
    return false;
}
}

struct VulkanRenderer::State
{
    Device& gpu;
    Pipelines pipelines;
    Graphics graphics;
    FrameData data;
    LightingData lighting;
    bool hasDiffuseSurface = false;
    std::array<bool, 2> directionalValid{};
    bool rsmValid = false;
    std::array<Buffer,BufferCount> buffers;
    std::array<Buffer,Lights+1> staging;
    Buffer counter;

    explicit State(Device& device) : gpu(device), pipelines(device), graphics(device)
    {
        pipelines.Initialize();
        graphics.Initialize(pipelines.layout);
    }

    void Resize(Binding binding, VkDeviceSize bytes)
    {
        if (bytes > pipelines.limits.maxStorageBufferRange)
        {
            throw std::length_error("Storage buffer " + std::to_string(binding) + " requires " +
                std::to_string(bytes) + " bytes, device limit " + std::to_string(pipelines.limits.maxStorageBufferRange));
        }
        buffers[binding].Resize(gpu,bytes);
    }

    void Upload(VkCommandBuffer cmd, Binding binding, std::span<const std::byte> bytes,
                std::span<const std::byte> tail = {})
    {
        const auto size = bytes.size() + tail.size();
        Resize(binding,size);
        if (size == 0)
        {
            return;
        }
        auto& upload = staging[binding];
        upload.Resize(gpu,size,true);
        upload.Write(bytes);
        upload.Write(tail,bytes.size());
        const VkBufferCopy copy{0,0,size};
        // 录制复制命令，把 CPU 写入暂存缓冲区的数据传到着色器使用的缓冲区。
        vkCmdCopyBuffer(cmd,upload.handle,buffers[binding].handle,1,&copy);
    }

    void SyncResources(VkCommandBuffer cmd, const FrameInput& frame, bool lightsChanged)
    {
        // Begin 已等待上一帧，静态上传的暂存内存可以回收。小型帧缓冲单独复用。
        for (size_t i = Mesh; i < staging.size(); ++i)
        {
            staging[i].Release();
        }

        const bool meshDirty = frame.meshChanged || !buffers[Mesh].handle;
        if (meshDirty)
        {
            const auto faces = PackMesh(frame);
            data.header.faceCount = static_cast<uint32_t>(faces.size());
            Upload(cmd,Mesh,std::as_bytes(std::span(faces)));
        }
        if (meshDirty || frame.resetHistory)
        {
            lighting.Build(CollectMaterials(frame), frame.environment);
            if (lighting.environmentChanged)
            {
                data.header.refreshSky = 1;
            }
            for (size_t i = 0; i < lighting.buffers.size(); ++i)
            {
                auto binding = static_cast<Binding>(Materials+i);
                if ((binding == Textures && !lighting.textureChanged) ||
                    (binding == EnvironmentMap && !lighting.environmentChanged))
                {
                    continue;
                }
                auto& words = lighting.buffers[i];
                Upload(cmd,binding,std::as_bytes(std::span(words)));
                if (binding == Textures || binding == EnvironmentMap)
                {
                    std::vector<uint32_t>().swap(words);
                }
            }
        }
        if (lightsChanged)
        {
            Upload(cmd, Lights, std::as_bytes(std::span(lighting.lightBuffer)));
        }
    }

    void Prepare(VkCommandBuffer cmd, const FrameInput& frame)
    {
        const auto& limits = pipelines.limits;
        const VkDeviceSize pixels = VkDeviceSize(frame.width) * frame.height;
        const auto maxWidth = std::min({limits.maxImageDimension2D, limits.maxFramebufferWidth, limits.maxViewportDimensions[0]});
        const auto maxHeight = std::min({limits.maxImageDimension2D, limits.maxFramebufferHeight, limits.maxViewportDimensions[1]});
        if (!pixels || pixels > limits.maxStorageBufferRange / 16 || frame.width > maxWidth || frame.height > maxHeight)
        {
            throw std::length_error("Invalid framebuffer size or Vulkan device limit exceeded");
        }
        const bool lightsChanged = lighting.UpdateLights(frame.lights, frame.iblIntensity,
            limits.maxStorageBufferRange, std::min(maxWidth, maxHeight));
        if (lightsChanged)
        {
            // 即使灯数相同，换序、换类型或重新分配视图也不能继续使用旧的深度。
            data.valid = false;
        }
        if (frame.meshChanged || frame.resetHistory || !buffers[Mesh].handle)
        {
            hasDiffuseSurface = HasDiffuseSurface(frame);
        }
        const bool useRsm = frame.gi == GiMode::Rsm && hasDiffuseSurface && lighting.mainDirectional != UINT32_MAX;
        const bool useSsdo = frame.gi == GiMode::Ssdo;
        const auto giLight = useRsm ? lighting.mainDirectional : UINT32_MAX;
        const bool giChanged = data.header.giLight != giLight;
        data.Update(frame, giLight);
        // 框内外都不跟随相机。变换也可能在不重置 TAA 历史的情况下更新。
        if (lightsChanged || giChanged || frame.meshChanged || frame.resetHistory || data.instancesChanged)
        {
            directionalValid.fill(false);
            rsmValid = false;
        }
        SyncResources(cmd, frame, lightsChanged);
        auto& h = data.header;
        // 两帧直接阴影按视图数排列，末尾的 RSM 投影只属于当前帧，不参与历史交换。
        const auto stride = static_cast<uint32_t>(lighting.views.size());
        h.rsmView = useRsm ? 2 * stride : UINT32_MAX;
        h.hasBlend = lighting.hasBlend && h.faceCount != 0;
        Upload(cmd, Frame, std::as_bytes(std::span(&h, 1)), std::as_bytes(std::span(data.instances)));
        // 延迟光照先写线性 RGB 与材质标记，Resolve 原位替换为 AA 所需的 Pixel。
        Resize(Scene, 16 * pixels);
        Resize(GiSources, useSsdo ? 16 * pixels : useRsm ? 8 * pixels : 0);
        Resize(Output, 8 * pixels); // 前半为输出，后半缓存无抖动天空。
        const auto historyBytes = frame.aa == AntiAliasingMode::Taa ? 32 * pixels : 0;
        Resize(PreviousHistory, historyBytes);
        Resize(NextHistory, historyBytes);
        // 半分辨率结果包括引导数据，透明分区重绘时无需再读取分区外的主相机附件。
        const VkDeviceSize halfPixels = VkDeviceSize((h.width + 1) / 2) * ((h.height + 1) / 2);
        Resize(SsdoResults, useSsdo ? 2 * halfPixels * SSDO_WORDS * sizeof(uint32_t) : 0);

        // 链表容量是每次绘制的预算。至少能容纳一个像素上所有源三角形的片元。
        const auto capacity = std::min<VkDeviceSize>(limits.maxStorageBufferRange / LayerBytes,
            std::max<VkDeviceSize>({2 * pixels, h.faceCount, 65536}));
        Resize(Fragments, h.hasBlend ? capacity * LayerBytes : 0);
        Resize(Coverage, CounterOffset + (h.hasBlend ? 4 * (pixels + 1) : 0));
        if (h.useFxaa)
        {
            // 将 minX、minY 填成无符号整数最大值，合成时再取最小值，确定 FXAA 范围的左边界和上边界。
            vkCmdFillBuffer(cmd, buffers[Coverage].handle, 0, 8, UINT32_MAX);
            // 将 maxX、maxY 清零，合成时再取最大值，确定 FXAA 范围的右边界和下边界。
            vkCmdFillBuffer(cmd, buffers[Coverage].handle, 8, 8, 0);
        }

        Resize(ShadowMaps, (2ull * stride + useRsm) * sizeof(ShadowMapData));
        Resize(Depths, 2ull * lighting.shadowPixels * sizeof(uint16_t));
        const auto writeMap = [&](size_t index, const ShadowMapData& map) {
            // 写入当前帧的投影参数，保留历史槽供 TAA 比较前后两帧的阴影。
            vkCmdUpdateBuffer(cmd, buffers[ShadowMaps].handle, index * sizeof(map), sizeof(map), &map);
        };
        uint32_t maxSide = 0;
        for (size_t i = 0; i < stride; ++i)
        {
            auto map = lighting.views[i].map;
            maxSide = std::max(maxSide, map.size);
            map.offset += h.shadowSlot * lighting.shadowPixels;
            writeMap(h.shadowSlot * stride + i, map);
        }
        if (useRsm && !rsmValid)
        {
            writeMap(h.rsmView, lighting.rsmMap);
        }
        graphics.Resize(cmd, {h.width, h.height}, maxSide, useRsm);
        pipelines.Update(buffers, h.shadowSlot != 0, graphics.Surface(),
                         graphics.RsmFlux(), graphics.RsmNormal(), graphics.SampledColor());
        pipelines.Bind(cmd);
        Barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, shaderStages, shaderAccess);
    }

    void DrawShadows(VkCommandBuffer cmd, const FrameInput& frame)
    {
        const auto& h = data.header;
        const auto stride = static_cast<uint32_t>(lighting.views.size());
        for (uint32_t i = 0; i < stride; ++i)
        {
            const auto& view = lighting.views[i];
            const auto& light = frame.lights[view.light];
            if (!light.IsLocal() && directionalValid[h.shadowSlot])
            {
                continue;
            }
            const auto offset = h.shadowSlot * lighting.shadowPixels + view.map.offset;
            const auto source = light.IsLocal() ? glm::vec4(glm::vec3(light.GetPosition()), 1) :
                                                  glm::vec4(light.getDirection(), 0);
            pipelines.SetShadow(cmd, {source, h.shadowSlot * stride + i});
            graphics.DrawShadow(cmd, 3 * h.faceCount, buffers[Depths].handle, offset * sizeof(uint16_t), view.map.size);
        }
        directionalValid[h.shadowSlot] = true;
    }

    void DrawRsm(VkCommandBuffer cmd, const FrameInput& frame)
    {
        const auto& h = data.header;
        if (h.giLight != UINT32_MAX && !rsmValid)
        {
            pipelines.SetShadow(cmd, {glm::vec4(frame.lights[h.giLight].getDirection(), 0), h.rsmView});
            graphics.DrawRsm(cmd, 3 * h.faceCount);
            rsmValid = true;
        }
    }

    bool Overflowed(VkCommandBuffer& cmd, VkExtent2D size)
    {
        const auto capacity = buffers[Fragments].size / LayerBytes;
        if (VkDeviceSize(size.width) * size.height * data.header.faceCount <= capacity)
        {
            return false;
        }
        // 只读回一个计数。等待结束后重新绑定描述符，矩阵、历史和天空仍属于同一帧。
        counter.Resize(gpu, sizeof(uint32_t), true);
        const VkBufferCopy copy{CounterOffset, 0, sizeof(uint32_t)};
        // 把 4 字节的透明片元计数复制到 CPU 可读的缓冲区，用来判断是否需要分区重绘。
        vkCmdCopyBuffer(cmd, buffers[Coverage].handle, counter.handle, 1, &copy);
        Barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
        gpu.Submit();
        cmd = gpu.Begin();
        pipelines.Bind(cmd);
        return counter.ReadCounter() > capacity;
    }

    void DrawRegion(VkCommandBuffer& cmd, VkRect2D region)
    {
        const auto& h = data.header;
        if (h.hasBlend)
        {
            // 保留已合成区域的 FXAA 边界，只重置计数和链表头。
            Barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | shaderStages,
                    VK_ACCESS_TRANSFER_WRITE_BIT | shaderAccess);
            // 从计数器所在位置开始填零，让本次绘制从空的透明片元链表开始。
            vkCmdFillBuffer(cmd, buffers[Coverage].handle, CounterOffset, VK_WHOLE_SIZE, 0);
        }
        Barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, shaderAccess);
        graphics.DrawScene(cmd, 3 * h.faceCount, h.hasBlend, h.giLight != UINT32_MAX, region);
        // 首次绘制覆盖全屏。透明链表溢出时，子区重绘几何与透明片元，复用主光照和 GI 样本。
        const bool full = region.extent.width == h.width && region.extent.height == h.height;
        if (full)
        {
            pipelines.Dispatch(cmd, Pass::Deferred, (h.width + PIXEL_GROUP - 1) / PIXEL_GROUP,
                               (h.height + PIXEL_GROUP - 1) / PIXEL_GROUP);
            Barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, shaderAccess);
        }
        if (full && h.giMode == static_cast<uint32_t>(GiMode::Ssdo))
        {
            for (Pass pass : {Pass::Ssdo, Pass::SsdoFilter})
            {
                pipelines.Dispatch(cmd, pass, ((h.width + 1) / 2 + PIXEL_GROUP - 1) / PIXEL_GROUP,
                                   ((h.height + 1) / 2 + PIXEL_GROUP - 1) / PIXEL_GROUP);
                Barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, shaderAccess);
            }
        }
        if (h.hasBlend)
        {
            Barrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                    shaderAccess | VK_ACCESS_TRANSFER_READ_BIT);
            if (Overflowed(cmd, region.extent))
            {
                // 视口和投影保持不变，沿长边二分剪刀矩形。只有完整的片元链才参与合成。
                VkRect2D second = region;
                const bool splitX = region.extent.width >= region.extent.height;
                auto& firstSize = splitX ? region.extent.width : region.extent.height;
                auto& secondSize = splitX ? second.extent.width : second.extent.height;
                auto& secondStart = splitX ? second.offset.x : second.offset.y;
                firstSize /= 2;
                secondSize -= firstSize;
                secondStart += static_cast<int32_t>(firstSize);
                DrawRegion(cmd, region);
                DrawRegion(cmd, second);
                return;
            }
        }
        pipelines.Resolve(cmd, region);
    }

    RecordedFrame Record(const FrameInput& frame)
    {
        VkCommandBuffer cmd = gpu.Begin();
        Prepare(cmd, frame);
        DrawShadows(cmd, frame);
        DrawRsm(cmd, frame);
        DrawRegion(cmd, {{0, 0}, {frame.width, frame.height}});
        if (frame.aa != AntiAliasingMode::Off)
        {
            Barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, shaderAccess);
            pipelines.Dispatch(cmd, frame.aa == AntiAliasingMode::Taa ? Pass::Taa : Pass::Fxaa,
                               (frame.width + PIXEL_GROUP - 1) / PIXEL_GROUP,
                               (frame.height + PIXEL_GROUP - 1) / PIXEL_GROUP);
        }
        Barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        return {cmd, buffers[Output].handle};
    }
};

VulkanRenderer::VulkanRenderer(Device& device) : state(std::make_unique<State>(device)) {}
VulkanRenderer::~VulkanRenderer() = default;

VulkanRenderer::RecordedFrame VulkanRenderer::Record(const FrameInput& frame)
{
    return state->Record(frame);
}

void VulkanRenderer::ResetHistory()
{
    state->data.valid = false;
}
