#include "Renderer/Vulkan/Device.h"
#include "Renderer/Vulkan/Pipelines.h"

#include <SDL.h>
#include <SDL_vulkan.h>

#include <algorithm>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

void CheckVulkan(VkResult result, const char* operation)
{
    if (result != VK_SUCCESS)
    {
        throw std::runtime_error(std::string(operation) + " failed (VkResult " + std::to_string(result) + ")");
    }
}

namespace
{
bool SupportsSwapchain(VkPhysicalDevice gpu)
{
    uint32_t count{};
    CheckVulkan(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &count, nullptr), "Query extensions");
    std::vector<VkExtensionProperties> extensions(count);
    CheckVulkan(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &count, extensions.data()), "Query extensions");
    return std::any_of(extensions.begin(), extensions.end(), [](const auto& ext) {
        return std::string_view(ext.extensionName) == VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    });
}

std::optional<uint32_t> SelectQueue(VkPhysicalDevice gpu, VkSurfaceKHR surface)
{
    uint32_t count{};
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families.data());
    for (uint32_t index = 0; index < count; ++index)
    {
        const auto flags = families[index].queueFlags;
        if (!(flags & VK_QUEUE_COMPUTE_BIT) || !(flags & VK_QUEUE_GRAPHICS_BIT))
        {
            continue;
        }
        if (!surface)
        {
            return index;
        }
        VkBool32 present{};
        CheckVulkan(vkGetPhysicalDeviceSurfaceSupportKHR(gpu, index, surface, &present), "Query present support");
        if (present)
        {
            return index;
        }
    }
    return std::nullopt;
}

bool SupportsAttachments(VkPhysicalDevice gpu)
{
    const auto supports = [gpu](VkFormat format, VkFormatFeatureFlags required)
    {
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(gpu, format, &properties);
        return (properties.optimalTilingFeatures & required) == required;
    };
    constexpr auto color = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    return supports(VK_FORMAT_R32G32B32A32_SFLOAT, color) && supports(VK_FORMAT_R32G32_UINT, color) &&
           supports(VK_FORMAT_D32_SFLOAT, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) &&
           supports(VK_FORMAT_D16_UNORM, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                        VK_FORMAT_FEATURE_TRANSFER_SRC_BIT);
}

void SelectDevice(Device& target)
{
    uint32_t count{};
    CheckVulkan(vkEnumeratePhysicalDevices(target.instance, &count, nullptr), "Query GPU count");
    std::vector<VkPhysicalDevice> devices(count);
    CheckVulkan(vkEnumeratePhysicalDevices(target.instance, &count, devices.data()), "Query GPUs");
    VkPhysicalDeviceProperties selected{};
    for (VkPhysicalDevice gpu : devices)
    {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(gpu, &properties);
        VkPhysicalDeviceFeatures features{};
        vkGetPhysicalDeviceFeatures(gpu, &features);
        const auto& limits = properties.limits;
        const char* reason = nullptr;
        const auto family = SelectQueue(gpu, target.surface);
        if (properties.apiVersion < VK_API_VERSION_1_1)
        {
            reason = "Vulkan 1.1 required";
        }
        else if (!features.fragmentStoresAndAtomics)
        {
            reason = "fragmentStoresAndAtomics required for transparent surfaces";
        }
        else if (!SupportsAttachments(gpu))
        {
            reason = "required color or depth attachment formats unavailable";
        }
        else if (limits.maxPerStageDescriptorStorageBuffers < Render::BufferCount ||
                 limits.maxDescriptorSetStorageBuffers < Render::BufferCount)
        {
            reason = "14 storage buffers per compute stage and descriptor set required";
        }
        else if (limits.maxComputeWorkGroupInvocations < 128 || limits.maxComputeWorkGroupSize[0] < 128 ||
                 limits.maxComputeWorkGroupSize[1] < 8)
        {
            reason = "128-thread compute groups required";
        }
        else if (target.surface && !SupportsSwapchain(gpu))
        {
            reason = "VK_KHR_swapchain unavailable";
        }
        else if (!family)
        {
            reason = target.surface ? "no combined compute/graphics/present queue" : "no compute/graphics queue";
        }
        if (reason)
        {
            std::cerr << properties.deviceName << ": " << reason << '\n';
            continue;
        }

        target.physical = gpu;
        target.family = *family;
        selected = properties;
        if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
        {
            break;
        }
    }
    if (!target.physical)
    {
        throw std::runtime_error("No compatible Vulkan device");
    }
    std::cout << "Vulkan Graphics + Compute: " << selected.deviceName << '\n';
}
} // namespace

void Device::Initialize(SDL_Window* window)
{
    unsigned count = 0;
    if (window && !SDL_Vulkan_GetInstanceExtensions(window, &count, nullptr))
    {
        throw std::runtime_error(SDL_GetError());
    }
    std::vector<const char*> extensions(count);
    if (window && !SDL_Vulkan_GetInstanceExtensions(window, &count, extensions.data()))
    {
        throw std::runtime_error(SDL_GetError());
    }

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "SoftRender";
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo create{};
    create.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create.pApplicationInfo = &app;
    create.enabledExtensionCount = count;
    create.ppEnabledExtensionNames = extensions.data();
    CheckVulkan(vkCreateInstance(&create, nullptr, &instance), "Create Vulkan 1.1 instance");
    SetSurface(window);
    SelectDevice(*this);

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo{};
    queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueInfo.queueFamilyIndex = family;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;
    const char* swapchain = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkPhysicalDeviceFeatures features{};
    features.fragmentStoresAndAtomics = VK_TRUE;
    VkDeviceCreateInfo logical{};
    logical.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    logical.pEnabledFeatures = &features;
    logical.queueCreateInfoCount = 1;
    logical.pQueueCreateInfos = &queueInfo;
    logical.enabledExtensionCount = window ? 1u : 0u;
    logical.ppEnabledExtensionNames = &swapchain;
    CheckVulkan(vkCreateDevice(physical, &logical, nullptr, &device), "Create device");
    vkGetDeviceQueue(device, family, 0, &queue);

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = family;
    CheckVulkan(vkCreateCommandPool(device, &poolInfo, nullptr, &pool), "Create command pool");
    VkCommandBufferAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocation.commandPool = pool;
    allocation.commandBufferCount = 1;
    allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    CheckVulkan(vkAllocateCommandBuffers(device, &allocation, &command), "Allocate commands");
    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    CheckVulkan(vkCreateFence(device, &fenceInfo, nullptr, &fence), "Create frame fence");
}

Device::~Device()
{
    if (device)
    {
        vkDeviceWaitIdle(device);
        vkDestroyFence(device, fence, nullptr);
        vkDestroyCommandPool(device, pool, nullptr);
        vkDestroyDevice(device, nullptr);
    }
    if (surface)
    {
        vkDestroySurfaceKHR(instance, surface, nullptr);
    }
    if (instance)
    {
        vkDestroyInstance(instance, nullptr);
    }
}

void Device::SetSurface(SDL_Window* window)
{
    if (surface)
    {
        vkDestroySurfaceKHR(instance, surface, nullptr);
    }
    surface = VK_NULL_HANDLE;
    if (window && !SDL_Vulkan_CreateSurface(window, instance, &surface))
    {
        throw std::runtime_error(SDL_GetError());
    }
}

uint32_t Device::MemoryType(uint32_t mask, VkMemoryPropertyFlags flags) const
{
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(physical, &memory);
    for (uint32_t i = 0; i < memory.memoryTypeCount; ++i)
    {
        if ((mask & (1u << i)) && (memory.memoryTypes[i].propertyFlags & flags) == flags)
        {
            return i;
        }
    }
    throw std::runtime_error("No Vulkan memory type matches requested flags");
}

void Device::Wait()
{
    CheckVulkan(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX), "Wait for submitted frame");
}

VkCommandBuffer Device::Begin()
{
    Wait();
    CheckVulkan(vkResetCommandPool(device, pool, 0), "Reset frame commands");
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    CheckVulkan(vkBeginCommandBuffer(command, &begin), "Begin commands");
    return command;
}

void Device::Submit(VkSemaphore acquired, VkSemaphore complete)
{
    CheckVulkan(vkEndCommandBuffer(command), "End commands");
    const VkPipelineStageFlags stages = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &command;
    if (acquired)
    {
        submit.waitSemaphoreCount = 1;
        submit.pWaitSemaphores = &acquired;
        submit.pWaitDstStageMask = &stages;
        submit.signalSemaphoreCount = 1;
        submit.pSignalSemaphores = &complete;
    }
    // Acquire 或录制可能提前结束，此时不能把栅栏留在未提交的等待状态。
    CheckVulkan(vkResetFences(device, 1, &fence), "Reset frame fence");
    CheckVulkan(vkQueueSubmit(queue, 1, &submit, fence), "Submit frame");
}
