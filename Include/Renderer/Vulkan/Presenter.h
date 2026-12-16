#pragma once

#include "Renderer/Vulkan/Device.h"
#include <vector>

// 只在有窗口时创建。交换链随窗口变化，供视口采样的场景图始终保持内部尺寸。
class Presenter
{
public:
    Presenter(Device& gpu, SDL_Window* window, VkExtent2D sceneSize, bool editor);
    ~Presenter();
    Presenter(const Presenter&) = delete;
    Presenter& operator=(const Presenter&) = delete;

    bool Acquire();
    void Suspend();
    uint64_t Texture() const;
    bool Present(VkCommandBuffer command, VkBuffer pixels);

private:
    struct Target
    {
        VkImage image{};
        VkImageView view{};
        VkFramebuffer framebuffer{};
        VkSemaphore complete{};
    };

    bool Rebuild(int width, int height);
    void DestroySwapchain();
    void CreateEditorPass(VkFormat format);
    void CreateSceneImage();
    void DrawEditor(VkCommandBuffer command, const Target& target);
    void BlitScene(VkCommandBuffer command, VkImage image);

    Device& gpu;
    SDL_Window* window;
    VkExtent2D sceneSize, extent{}, drawable{};
    bool editor;
    bool rebuild = true;
    VkImage scene{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkSampler sampler{};
    VkDescriptorSet texture{};
    VkRenderPass pass{};
    VkSwapchainKHR swapchain{};
    VkSemaphore acquired{};
    std::vector<Target> targets;
    uint32_t current{};
};
