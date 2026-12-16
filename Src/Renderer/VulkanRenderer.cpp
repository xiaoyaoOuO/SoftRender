#include "Renderer/VulkanRenderer.h"

#include "Renderer/FrameData.h"
#include "Renderer/LightingData.h"
#include "Renderer/Vulkan/Compute.h"
#include "Common/Constants.h"

#include <algorithm>
#include <stdexcept>
#include <string>

using namespace Compute;

namespace
{
constexpr uint32_t ShadowPixels = SHADOW_SIZE * SHADOW_SIZE;

uint32_t Groups(uint32_t count, uint32_t size)
{
    return count / size + (count % size != 0);
}

bool Directional(const Light& light)
{
    return light.enabled && light.getType() == LightType::Directional;
}
}

struct VulkanRenderer::State
{
    Device& gpu;
    Kernels kernels;
    FrameData data;
    LightingData lighting;
    std::array<Buffer,BindingCount> buffers;
    std::array<Buffer,Lights+1> staging;

    explicit State(Device& device) : gpu(device), kernels(device)
    {
        kernels.Initialize();
    }

    void Resize(Binding binding, VkDeviceSize bytes)
    {
        if (bytes > kernels.limits.maxStorageBufferRange)
        {
            throw std::length_error("Storage buffer " + std::to_string(binding) + " requires " +
                std::to_string(bytes) + " bytes, device limit " + std::to_string(kernels.limits.maxStorageBufferRange));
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
        vkCmdCopyBuffer(cmd,upload.handle,buffers[binding].handle,1,&copy);
    }

    void SyncResources(VkCommandBuffer cmd, const FrameInput& frame)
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
            lighting.Build(CollectMaterials(frame),frame.lights,frame.environment,frame.iblIntensity);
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
    }

    void Prepare(VkCommandBuffer cmd, const FrameInput& frame)
    {
        const VkDeviceSize pixels = VkDeviceSize(frame.width)*frame.height;
        if (!pixels || pixels > kernels.limits.maxStorageBufferRange/16)
        {
            throw std::length_error("Invalid framebuffer size or Vulkan storage range exceeded");
        }
        if (frame.lights.size() > kernels.limits.maxStorageBufferRange/128)
        {
            throw std::length_error("Too many lights for shadow table");
        }
        data.Update(frame);
        SyncResources(cmd,frame);
        auto& h = data.header;
        h.tileCount = Groups(h.width,TILE_SIZE)*Groups(h.height,TILE_SIZE);
        // 候选空间按常见覆盖估算，溢出的单个桶由 Shader 完整重扫，不截层。
        const VkDeviceSize overhead = 5 + 4ull*h.tileCount;
        const VkDeviceSize maxRefs = kernels.limits.maxStorageBufferRange/4 - overhead;
        h.referenceCapacity = static_cast<uint32_t>(std::min<VkDeviceSize>(maxRefs,
            8ull*h.faceCount + 16ull*h.tileCount));
        Upload(cmd,Frame,std::as_bytes(std::span(&h,1)),std::as_bytes(std::span(data.instances)));
        Resize(Geometry,224ull*h.faceCount);
        Resize(Tiles,4*(overhead+h.referenceCapacity));
        Resize(Scene,16*pixels);
        Resize(Output,8*pixels); // 前半为输出，后半缓存无抖动天空。
        const auto historyBytes = frame.aa == AntiAliasingMode::Taa ? 32*pixels : 0;
        Resize(PreviousHistory,historyBytes);
        Resize(NextHistory,historyBytes);

        // 双份阴影参数按原灯序寻址，仅为启用的平行光分配深度图。
        const auto maps = std::count_if(frame.lights.begin(),frame.lights.end(),Directional);
        const VkDeviceSize depthBytes = 4ull*maps*ShadowPixels;
        Resize(ShadowMaps,128ull*h.lightCount);
        Resize(Depths,2*depthBytes);
        if (depthBytes)
        {
            vkCmdFillBuffer(cmd,buffers[Depths].handle,h.shadowSlot*depthBytes,depthBytes,65535);
        }
        vkCmdFillBuffer(cmd,buffers[Tiles].handle,0,8,UINT32_MAX);
        vkCmdFillBuffer(cmd,buffers[Tiles].handle,8,overhead*4-8,0);
    }

    void RecordCompute(VkCommandBuffer cmd, const FrameInput& frame)
    {
        const auto& h = data.header;
        const uint32_t faces = Groups(h.faceCount,GEOMETRY_GROUP);
        const uint32_t x = Groups(h.width,TILE_SIZE), y = Groups(h.height,TILE_SIZE);
        kernels.Bind(cmd,buffers,h.shadowSlot != 0);
        kernels.Barrier();

        // 投射者按局部网格取世界位置，与主相机裁剪独立。
        uint32_t offset = static_cast<uint32_t>(h.shadowSlot*buffers[Depths].size/8);
        for (uint32_t i = 0; i < h.lightCount; ++i)
        {
            const auto& light = frame.lights[i];
            if (!Directional(light))
            {
                continue;
            }
            kernels.SetShadow({glm::vec4(light.getDirection(),0),i,offset});
            kernels.Dispatch(Pass::Fit,1);
            kernels.Barrier();
            kernels.Dispatch(Pass::Cast,faces);
            offset += ShadowPixels;
        }

        kernels.Dispatch(Pass::Clip,faces);
        kernels.Barrier();
        kernels.Dispatch(Pass::Allocate,Groups(2*h.tileCount,GEOMETRY_GROUP));
        kernels.Barrier();
        kernels.Dispatch(Pass::Fill,faces);
        kernels.Barrier();
        kernels.Dispatch(Pass::Visibility,x,y);
        kernels.Barrier();
        kernels.Dispatch(Pass::Resolve,x,y);
        if (frame.aa != AntiAliasingMode::Off)
        {
            kernels.Barrier();
            kernels.Dispatch(frame.aa == AntiAliasingMode::Taa ? Pass::Taa : Pass::Fxaa,x,y);
        }
        kernels.Barrier(true);
    }
};

VulkanRenderer::VulkanRenderer(Device& device) : state(std::make_unique<State>(device)) {}
VulkanRenderer::~VulkanRenderer() = default;

VkBuffer VulkanRenderer::Record(VkCommandBuffer command, const FrameInput& frame)
{
    state->Prepare(command,frame);
    state->RecordCompute(command,frame);
    return state->buffers[Output].handle;
}

void VulkanRenderer::ResetHistory()
{
    state->data.valid = false;
}
