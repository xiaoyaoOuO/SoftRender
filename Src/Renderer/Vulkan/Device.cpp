#include "Renderer/Vulkan/Device.h"
#include "Renderer/Vulkan/Pipelines.h"
#include "Common/Constants.h"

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
    // 先查询这块 GPU 支持多少个设备扩展，以便给扩展列表分配空间。
    CheckVulkan(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &count, nullptr), "Query extensions");
    std::vector<VkExtensionProperties> extensions(count);
    // 读取设备扩展列表，检查是否支持用交换链轮流显示多张图像。
    CheckVulkan(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &count, extensions.data()), "Query extensions");
    return std::any_of(extensions.begin(), extensions.end(), [](const auto& ext) {
        return std::string_view(ext.extensionName) == VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    });
}

std::optional<uint32_t> SelectQueue(VkPhysicalDevice gpu, VkSurfaceKHR surface)
{
    uint32_t count{};
    // 先查询 GPU 有多少个队列族，以便为每组能力相同的队列预留一条记录。
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    // 读取各队列族的能力，找出能同时处理图形和计算命令的队列族。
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
        // 检查这个队列族能否将图像呈现到当前窗口，让绘制和显示共用一个队列。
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
        // 查询这种图像格式支持的操作，确认它能满足颜色或深度附件的使用要求。
        vkGetPhysicalDeviceFormatProperties(gpu, format, &properties);
        return (properties.optimalTilingFeatures & required) == required;
    };
    constexpr auto color = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    return supports(VK_FORMAT_R32G32B32A32_UINT, color) &&
           supports(VK_FORMAT_R16G16B16A16_SFLOAT, color) &&
           supports(VK_FORMAT_D32_SFLOAT, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) &&
           supports(VK_FORMAT_D16_UNORM, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                        VK_FORMAT_FEATURE_TRANSFER_SRC_BIT);
}

void SelectDevice(Device& target)
{
    uint32_t count{};
    // 先查询 Vulkan 实例能找到多少块 GPU，以便分配设备列表。
    CheckVulkan(vkEnumeratePhysicalDevices(target.instance, &count, nullptr), "Query GPU count");
    std::vector<VkPhysicalDevice> devices(count);
    // 取回各块 GPU 的句柄，逐一检查哪块能运行渲染器。
    CheckVulkan(vkEnumeratePhysicalDevices(target.instance, &count, devices.data()), "Query GPUs");
    VkPhysicalDeviceProperties selected{};
    for (VkPhysicalDevice gpu : devices)
    {
        VkPhysicalDeviceProperties properties{};
        // 读取 GPU 类型、Vulkan 版本和硬件上限，筛选兼容的设备并优先选用独立显卡。
        vkGetPhysicalDeviceProperties(gpu, &properties);
        VkPhysicalDeviceFeatures features{};
        // 查询 GPU 的可选功能，确认片元着色器能写缓冲区并用原子操作构建透明片元链表。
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
        else if (limits.maxPerStageDescriptorStorageBuffers < Render::BufferCount - 1 ||
                 limits.maxDescriptorSetStorageBuffers < Render::BufferCount)
        {
            reason = "15 storage buffers per compute stage and 16 per descriptor set required";
        }
        else if (limits.maxColorAttachments < 2 || limits.maxFragmentOutputAttachments < 2 ||
                 limits.maxPerStageDescriptorSamplers < 4 || limits.maxDescriptorSetSamplers < 4 ||
                 limits.maxPerStageDescriptorSampledImages < 4 || limits.maxDescriptorSetSampledImages < 4 ||
                 limits.maxPerStageResources < Render::BindingCount - 1)
        {
            reason = "two color attachments and four compute image samplers required";
        }
        else if (limits.maxComputeWorkGroupInvocations < PIXEL_GROUP * PIXEL_GROUP ||
                 limits.maxComputeWorkGroupSize[0] < PIXEL_GROUP || limits.maxComputeWorkGroupSize[1] < PIXEL_GROUP)
        {
            reason = "pixel compute group exceeds device limit";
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
    // 向 SDL 查询窗口所需的 Vulkan 实例扩展数量，给扩展名列表预留空间。
    if (window && !SDL_Vulkan_GetInstanceExtensions(window, &count, nullptr))
    {
        throw std::runtime_error(SDL_GetError());
    }
    std::vector<const char*> extensions(count);
    // 让 SDL 填入当前平台所需的扩展名，创建实例时启用它们才能对接窗口。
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
    // 创建 Vulkan 实例，作为后续创建窗口表面和查找 GPU 的入口。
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
    // 在选中的 GPU 上创建逻辑设备，启用所需功能并申请一个队列。
    CheckVulkan(vkCreateDevice(physical, &logical, nullptr, &device), "Create device");
    // 取出刚申请的队列，后续通过它提交绘制、计算和窗口呈现任务。
    vkGetDeviceQueue(device, family, 0, &queue);

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = family;
    // 为选中的队列族创建命令池，用来分配和重用命令缓冲区。
    CheckVulkan(vkCreateCommandPool(device, &poolInfo, nullptr, &pool), "Create command pool");
    VkCommandBufferAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocation.commandPool = pool;
    allocation.commandBufferCount = 1;
    allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    // 从池中分配一个主命令缓冲区，用来录制可直接提交给队列的命令。
    CheckVulkan(vkAllocateCommandBuffers(device, &allocation, &command), "Allocate commands");
    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    // 创建栅栏并将其初始状态设为已发信号，让第一帧调用 Wait() 时无需等待。
    CheckVulkan(vkCreateFence(device, &fenceInfo, nullptr, &fence), "Create frame fence");
}

Device::~Device()
{
    if (device)
    {
        // 等设备上的所有队列完成工作，避免销毁 GPU 仍在使用的资源。
        vkDeviceWaitIdle(device);
        // 销毁帧栅栏，释放 CPU 等待 GPU 完成提交时使用的同步对象。
        vkDestroyFence(device, fence, nullptr);
        // 销毁命令池，一并释放从池中分配的命令缓冲区。
        vkDestroyCommandPool(device, pool, nullptr);
        // 销毁逻辑设备，释放应用在这块 GPU 上申请的队列等设备资源。
        vkDestroyDevice(device, nullptr);
    }
    if (surface)
    {
        // 销毁窗口表面，解除 Vulkan 与窗口的关联，窗口本身仍由 SDL 管理。
        vkDestroySurfaceKHR(instance, surface, nullptr);
    }
    if (instance)
    {
        // 最后销毁 Vulkan 实例，释放枚举设备和管理窗口表面所用的实例资源。
        vkDestroyInstance(instance, nullptr);
    }
}

void Device::SetSurface(SDL_Window* window)
{
    if (surface)
    {
        // 销毁旧的窗口表面，避免窗口切换或关闭后继续向旧表面呈现图像。
        vkDestroySurfaceKHR(instance, surface, nullptr);
    }
    surface = VK_NULL_HANDLE;
    // 让 SDL 为当前窗口创建 Vulkan 表面，供交换链指定图像要显示到哪里。
    if (window && !SDL_Vulkan_CreateSurface(window, instance, &surface))
    {
        throw std::runtime_error(SDL_GetError());
    }
}

uint32_t Device::MemoryType(uint32_t mask, VkMemoryPropertyFlags flags) const
{
    VkPhysicalDeviceMemoryProperties memory{};
    // 读取 GPU 支持的内存类型及其属性，找出既能绑定到资源又满足访问要求的类型。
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
    // 让 CPU 等到栅栏发出信号，确保 GPU 已执行完上次提交的命令再复用资源。
    CheckVulkan(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX), "Wait for submitted frame");
}

VkCommandBuffer Device::Begin()
{
    Wait();
    // 重置命令池，让池中的命令缓冲区回到可以重新录制的初始状态。
    CheckVulkan(vkResetCommandPool(device, pool, 0), "Reset frame commands");
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    // 开始录制命令，并声明这次录好的命令只会提交一次。
    CheckVulkan(vkBeginCommandBuffer(command, &begin), "Begin commands");
    return command;
}

void Device::Submit(VkSemaphore acquired, VkSemaphore complete)
{
    // 结束录制，让命令缓冲区进入可提交给队列执行的状态。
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
    // 在提交前清除栅栏的旧信号，让下一次等待对应本次提交。
    CheckVulkan(vkResetFences(device, 1, &fence), "Reset frame fence");
    // 把录好的命令交给队列异步执行，执行完成后通过栅栏通知 CPU。
    CheckVulkan(vkQueueSubmit(queue, 1, &submit, fence), "Submit frame");
}
