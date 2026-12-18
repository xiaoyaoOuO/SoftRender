#pragma once

#include <vulkan/vulkan.h>

struct SDL_Window;

void CheckVulkan(VkResult result, const char* operation);

// 单个在途帧，图形、计算和呈现共用队列。无窗口时不启用任何 WSI 扩展。
struct Device
{
    Device() = default;
    ~Device();
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    void Initialize(SDL_Window* window);
    void SetSurface(SDL_Window* window);
    void Wait();
    VkCommandBuffer Begin();
    void Submit(VkSemaphore acquired = VK_NULL_HANDLE, VkSemaphore complete = VK_NULL_HANDLE);
    uint32_t MemoryType(uint32_t mask, VkMemoryPropertyFlags flags) const;

    VkInstance instance{};
    VkSurfaceKHR surface{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    uint32_t family{};

private:
    VkCommandPool pool{};
    VkCommandBuffer command{};
    VkFence fence{};
};
