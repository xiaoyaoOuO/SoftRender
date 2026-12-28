#pragma once

#include "Renderer/Vulkan/Device.h"
#include <span>

namespace Render
{
// 附件、帧缓冲及管线的生命周期均在 Device 内。调用 Resize 时上一帧已完成。
class Graphics
{
public:
    explicit Graphics(Device& gpu) : gpu(gpu) {}
    ~Graphics();
    Graphics(const Graphics&) = delete;
    Graphics& operator=(const Graphics&) = delete;

    void Initialize(VkPipelineLayout layout);
    void Resize(VkExtent2D size, uint32_t shadowSide);
    void DrawShadow(VkCommandBuffer cmd, uint32_t vertices, VkBuffer depths, VkDeviceSize offset, uint32_t side) const;
    void DrawScene(VkCommandBuffer cmd, uint32_t vertices, bool blend, VkRect2D region) const;

    VkImageView RadianceDepth() const { return radiance.view; }
    VkImageView SurfaceChange() const { return surface.view; }

private:
    struct Attachment
    {
        VkImage image{};
        VkDeviceMemory memory{};
        VkImageView view{};
        void Create(Device& gpu, VkExtent2D size, VkFormat format, VkImageUsageFlags usage);
        void Release(VkDevice device);
    };
    struct Target
    {
        VkRenderPass pass{};
        VkFramebuffer framebuffer{};
        VkExtent2D extent{};
        void Create(VkDevice device, VkExtent2D size, std::span<const VkImageView> views);
        void Begin(VkCommandBuffer cmd, VkRect2D region, VkExtent2D viewportSize) const;
    };

    Device& gpu;
    Target scene, shadow;
    Attachment depth, radiance, surface, shadowDepth;
    VkPipeline opaquePipeline{}, blendPipeline{}, shadowPipeline{};
};
}
