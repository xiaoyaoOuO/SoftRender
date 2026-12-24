#include "Renderer/Vulkan/Presenter.h"

#include <SDL.h>
#include <SDL_vulkan.h>
#include "imgui.h"
#include "backends/imgui_impl_vulkan.h"

#include <algorithm>
#include <stdexcept>

namespace
{
constexpr VkImageSubresourceRange colorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr VkImageSubresourceLayers colorLayer{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
constexpr VkFormat sceneFormat = VK_FORMAT_R8G8B8A8_UNORM;

VkFormat SelectFormat(Device& gpu, bool editor)
{
    uint32_t count{};
    // 先查询窗口表面支持多少种格式组合，以便为查询结果分配空间。
    CheckVulkan(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu.physical, gpu.surface, &count, nullptr), "Query formats");
    std::vector<VkSurfaceFormatKHR> formats(count);
    // 取回每种像素格式和对应的色彩空间，从中挑选能直接显示场景颜色的组合。
    CheckVulkan(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu.physical, gpu.surface, &count, formats.data()), "Query formats");
    // Compute 已经编码为 sRGB 字节。UNORM 可保留像素值，避免附件再次编码。
    for (const auto& [format, colorSpace] : formats)
    {
        if (colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR ||
            (format != VK_FORMAT_B8G8R8A8_UNORM && format != sceneFormat))
        {
            continue;
        }
        VkFormatProperties properties{};
        // 查询该格式支持的操作，确认无编辑器时能把缩放后的场景图写入交换链图像。
        vkGetPhysicalDeviceFormatProperties(gpu.physical, format, &properties);
        if (editor || (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT))
        {
            return format;
        }
    }
    throw std::runtime_error("No compatible UNORM RGBA8/BGRA8 surface");
}

void Transition(VkCommandBuffer command, VkImage image, VkImageLayout before, VkImageLayout after,
                VkPipelineStageFlags src, VkPipelineStageFlags dst, VkAccessFlags read, VkAccessFlags write)
{
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcAccessMask = read;
    barrier.dstAccessMask = write;
    barrier.oldLayout = before;
    barrier.newLayout = after;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = colorRange;
    // 插入图像屏障，同步前后两次访问，并把图像切换到复制、采样或呈现所需的布局。
    vkCmdPipelineBarrier(command, src, dst, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

void CreateView(VkDevice device, VkImage image, VkFormat format, VkImageView& view)
{
    VkImageViewCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    info.image = image;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.format = format;
    info.subresourceRange = colorRange;
    // 创建二维图像视图，指定如何访问图像的颜色数据，供纹理采样或帧缓冲使用。
    CheckVulkan(vkCreateImageView(device, &info, nullptr, &view), "Create image view");
}
} // namespace

Presenter::Presenter(Device& gpu, SDL_Window* window, VkExtent2D sceneSize, bool editor)
    : gpu(gpu), window(window), sceneSize(sceneSize), editor(editor)
{
}

Presenter::~Presenter()
{
    // 等待设备完成已提交的工作，避免销毁 GPU 仍在使用的显示资源。
    vkDeviceWaitIdle(gpu.device);
    DestroySwapchain();
    // 销毁视口采样器，释放编辑器缩放场景图时使用的过滤配置。
    vkDestroySampler(gpu.device, sampler, nullptr);
    // 销毁编辑器采样时使用的图像视图，再释放它引用的场景图像。
    vkDestroyImageView(gpu.device, view, nullptr);
    // 销毁接收渲染结果的场景图像对象，底层内存留到下一步释放。
    vkDestroyImage(gpu.device, scene, nullptr);
    // 释放为场景图像分配的设备内存，归还整张图占用的空间。
    vkFreeMemory(gpu.device, memory, nullptr);
}

void Presenter::CreateSceneImage()
{
    VkFormatProperties format{};
    // 查询 RGBA8 格式的能力，确保场景图能接收像素，并支持编辑器线性采样或直接缩放复制。
    vkGetPhysicalDeviceFormatProperties(gpu.physical, sceneFormat, &format);
    const VkFormatFeatureFlags required = VK_FORMAT_FEATURE_TRANSFER_DST_BIT |
        (editor ? VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT
                : VK_FORMAT_FEATURE_BLIT_SRC_BIT);
    if ((format.optimalTilingFeatures & required) != required)
    {
        throw std::runtime_error("Unsupported RGBA8 viewport texture");
    }

    VkImageCreateInfo image{};
    image.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = sceneFormat;
    image.extent = {sceneSize.width, sceneSize.height, 1};
    image.mipLevels = image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                  (editor ? VK_IMAGE_USAGE_SAMPLED_BIT : VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    // 按内部渲染分辨率创建场景图像，用它接收最终像素，供编辑器或窗口显示。
    CheckVulkan(vkCreateImage(gpu.device, &image, nullptr, &scene), "Create viewport image");

    VkMemoryRequirements requirements{};
    // 查询场景图像实际需要的内存大小和兼容的内存类型，供后续分配使用。
    vkGetImageMemoryRequirements(gpu.device, scene, &requirements);
    VkMemoryAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.allocationSize = requirements.size;
    alloc.memoryTypeIndex = gpu.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    // 为场景图像分配设备本地内存，供 GPU 存取整帧像素。
    CheckVulkan(vkAllocateMemory(gpu.device, &alloc, nullptr, &memory), "Allocate viewport memory");
    // 将场景图像绑定到这块内存的起始位置，让图像有实际存放像素的空间。
    CheckVulkan(vkBindImageMemory(gpu.device, scene, memory, 0), "Bind viewport memory");

    if (!editor)
    {
        return;
    }
    CreateView(gpu.device, scene, sceneFormat, view);
    VkSamplerCreateInfo sample{};
    sample.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sample.magFilter = sample.minFilter = VK_FILTER_LINEAR;
    sample.addressModeU = sample.addressModeV = sample.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    // 创建线性过滤采样器，缩放视口时在相邻像素间插值，越界时沿用边缘颜色。
    CheckVulkan(vkCreateSampler(gpu.device, &sample, nullptr, &sampler), "Create viewport sampler");
}

void Presenter::CreateEditorPass(VkFormat format)
{
    VkAttachmentDescription color{};
    color.format = format;
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference reference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &reference;
    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.srcStageMask = dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo create{};
    create.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    create.attachmentCount = 1;
    create.pAttachments = &color;
    create.subpassCount = 1;
    create.pSubpasses = &subpass;
    create.dependencyCount = 1;
    create.pDependencies = &dependency;
    // 创建 UI 渲染通道，规定绘制前清空背景、绘制后保留结果并将图像切换到可呈现布局。
    CheckVulkan(vkCreateRenderPass(gpu.device, &create, nullptr, &pass), "Create UI render pass");

    ImGui_ImplVulkan_InitInfo info{};
    info.ApiVersion = VK_API_VERSION_1_1;
    info.Instance = gpu.instance;
    info.PhysicalDevice = gpu.physical;
    info.Device = gpu.device;
    info.QueueFamily = gpu.family;
    info.Queue = gpu.queue;
    info.DescriptorPoolSize = IMGUI_IMPL_VULKAN_MINIMUM_IMAGE_SAMPLER_POOL_SIZE + 1;
    info.RenderPass = pass;
    info.MinImageCount = 2;
    info.ImageCount = static_cast<uint32_t>(targets.size());
    info.CheckVkResultFn = [](VkResult r) { CheckVulkan(r, "ImGui Vulkan"); };
    // 用当前设备、队列和渲染通道初始化 ImGui 的 Vulkan 后端，使它能绘制编辑器界面。
    if (!ImGui_ImplVulkan_Init(&info))
    {
        throw std::runtime_error("Cannot initialize ImGui Vulkan renderer");
    }
    // 向 ImGui 注册场景图的视图和采样器，取得视口控件绘制这张纹理所需的标识。
    texture = ImGui_ImplVulkan_AddTexture(sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void Presenter::DestroySwapchain()
{
    if (editor && ImGui::GetIO().BackendRendererUserData)
    {
        if (texture)
        {
            // 从 ImGui 注销场景纹理，释放它用于访问场景图的描述符集。
            ImGui_ImplVulkan_RemoveTexture(texture);
        }
        texture = VK_NULL_HANDLE;
        // 关闭 ImGui 的 Vulkan 后端，释放与旧渲染通道配套的界面绘制资源。
        ImGui_ImplVulkan_Shutdown();
    }
    for (auto& frame : targets)
    {
        // 销毁这张交换链图像对应的帧缓冲，解除 UI 渲染通道与图像视图的关联。
        vkDestroyFramebuffer(gpu.device, frame.framebuffer, nullptr);
        // 销毁旧图像的颜色视图，图像本身由交换链管理。
        vkDestroyImageView(gpu.device, frame.view, nullptr);
        // 销毁这张图像的完成信号量，释放绘制和呈现之间的同步资源。
        vkDestroySemaphore(gpu.device, frame.complete, nullptr);
    }
    targets.clear();
    // 销毁取图信号量，释放 GPU 等待旧交换链图像可写时使用的同步资源。
    vkDestroySemaphore(gpu.device, acquired, nullptr);
    // 销毁旧的 UI 渲染通道，以便下次按新交换链的图像格式创建通道。
    vkDestroyRenderPass(gpu.device, pass, nullptr);
    // 销毁交换链，连同它管理的窗口图像一起释放。
    vkDestroySwapchainKHR(gpu.device, swapchain, nullptr);
    swapchain = VK_NULL_HANDLE;
    pass = VK_NULL_HANDLE;
    acquired = VK_NULL_HANDLE;
}

void Presenter::Suspend()
{
    // 等设备完成已提交的工作，再安全地移除交换链和窗口表面。
    CheckVulkan(vkDeviceWaitIdle(gpu.device), "Wait before releasing surface");
    DestroySwapchain();
    gpu.SetSurface(nullptr);
    rebuild = true;
}

bool Presenter::Rebuild(int width, int height)
{
    // 等 GPU 用完旧的交换链图像，再按当前窗口大小重建显示资源。
    CheckVulkan(vkDeviceWaitIdle(gpu.device), "Wait before resizing");
    DestroySwapchain();
    if (!gpu.surface)
    {
        gpu.SetSurface(window);
    }
    if (!scene)
    {
        CreateSceneImage();
    }

    VkSurfaceCapabilitiesKHR caps{};
    // 查询窗口表面对图像尺寸、数量和用途的限制，避免创建不受支持的交换链。
    const auto status = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu.physical, gpu.surface, &caps);
    if (status == VK_ERROR_SURFACE_LOST_KHR)
    {
        Suspend();
        return false;
    }
    CheckVulkan(status, "Get surface capabilities");
    extent = caps.currentExtent;
    if (extent.width == UINT32_MAX)
    {
        extent.width = std::clamp(uint32_t(width), caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(uint32_t(height), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (!extent.width || !extent.height)
    {
        return false;
    }

    VkSwapchainCreateInfoKHR create{};
    create.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    create.surface = gpu.surface;
    create.minImageCount = std::max(caps.minImageCount, 2u);
    create.imageFormat = SelectFormat(gpu, editor);
    create.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    create.imageExtent = extent;
    create.imageArrayLayers = 1;
    create.imageUsage = editor ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    // UI 和触摸使用窗口坐标。平台允许时交给合成器处理屏幕旋转。
    create.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
        ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
    const auto alpha = caps.supportedCompositeAlpha;
    create.compositeAlpha = static_cast<VkCompositeAlphaFlagBitsKHR>(alpha & (0u - alpha));
    create.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    create.clipped = VK_TRUE;
    if (!(caps.supportedUsageFlags & create.imageUsage) || (caps.maxImageCount && caps.maxImageCount < 2))
    {
        throw std::runtime_error("Surface cannot display the selected output");
    }
    // 为窗口创建交换链，让 GPU 和显示系统轮流使用其中的图像来绘制和显示画面。
    CheckVulkan(vkCreateSwapchainKHR(gpu.device, &create, nullptr, &swapchain), "Create swapchain");

    uint32_t count{};
    // 查询交换链实际创建的图像数量，按这个数量准备接收图像句柄的数组。
    CheckVulkan(vkGetSwapchainImagesKHR(gpu.device, swapchain, &count, nullptr), "Query swapchain size");
    std::vector<VkImage> images(count);
    // 取回交换链中每张图像的句柄，以便按图像索引找到本帧的绘制目标。
    CheckVulkan(vkGetSwapchainImagesKHR(gpu.device, swapchain, &count, images.data()), "Query swapchain images");
    targets.resize(count);
    if (editor)
    {
        CreateEditorPass(create.imageFormat);
    }

    VkSemaphoreCreateInfo semaphore{};
    semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    // 创建取图信号量，让 GPU 等到显示系统交还图像后再向它写入像素。
    CheckVulkan(vkCreateSemaphore(gpu.device, &semaphore, nullptr, &acquired), "Create acquire semaphore");
    for (uint32_t i = 0; i < count; ++i)
    {
        Target& frame = targets[i];
        frame.image = images[i];
        // 呈现信号量与交换链图像一一对应，再次取得该图像后才能复用。
        // 为这张图像创建完成信号量，让呈现操作等到 GPU 写完画面后再显示。
        CheckVulkan(vkCreateSemaphore(gpu.device, &semaphore, nullptr, &frame.complete), "Create present semaphore");
        if (!editor)
        {
            continue;
        }
        CreateView(gpu.device, frame.image, create.imageFormat, frame.view);
        VkFramebufferCreateInfo framebuffer{};
        framebuffer.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebuffer.renderPass = pass;
        framebuffer.attachmentCount = 1;
        framebuffer.pAttachments = &frame.view;
        framebuffer.width = extent.width;
        framebuffer.height = extent.height;
        framebuffer.layers = 1;
        // 把这张交换链图像的视图装入帧缓冲，作为 UI 渲染通道写入颜色的目标。
        CheckVulkan(vkCreateFramebuffer(gpu.device, &framebuffer, nullptr, &frame.framebuffer), "Create framebuffer");
    }
    drawable = {uint32_t(width), uint32_t(height)};
    rebuild = false;
    return true;
}

bool Presenter::Acquire()
{
    int width{}, height{};
    // 查询窗口实际可绘制的像素尺寸，用来判断是否需要重建交换链。
    SDL_Vulkan_GetDrawableSize(window, &width, &height);
    if (width <= 0 || height <= 0 || (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED))
    {
        return false;
    }
    gpu.Wait();
    if ((rebuild || uint32_t(width) != drawable.width || uint32_t(height) != drawable.height) && !Rebuild(width, height))
    {
        return false;
    }

    // 最多等待 100 毫秒取得下一张交换链图像的索引，图像可写时由 acquired 信号量通知 GPU。
    const auto result = vkAcquireNextImageKHR(gpu.device, swapchain, 100'000'000, acquired, VK_NULL_HANDLE, &current);
    switch (result)
    {
    case VK_TIMEOUT:
    case VK_NOT_READY:
        return false;
    case VK_ERROR_OUT_OF_DATE_KHR:
        rebuild = true;
        return false;
    case VK_ERROR_SURFACE_LOST_KHR:
        Suspend();
        return false;
    case VK_SUBOPTIMAL_KHR:
        rebuild = true;
        return true;
    default:
        CheckVulkan(result, "Acquire image");
        return true;
    }
}

uint64_t Presenter::Texture() const
{
    return reinterpret_cast<uint64_t>(texture);
}

void Presenter::DrawEditor(VkCommandBuffer command, const Target& target)
{
    Transition(command, scene, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
               VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    VkClearValue clear{};
    VkRenderPassBeginInfo render{};
    render.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    render.renderPass = pass;
    render.framebuffer = target.framebuffer;
    render.renderArea.extent = extent;
    render.clearValueCount = 1;
    render.pClearValues = &clear;
    // 开始录制 UI 渲染通道，先清空当前交换链图像，为绘制编辑器准备背景。
    vkCmdBeginRenderPass(command, &render, VK_SUBPASS_CONTENTS_INLINE);
    auto* ui = ImGui::GetDrawData();
    if (ui->DisplaySize.x > 0 && ui->DisplaySize.y > 0)
    {
        ui->FramebufferScale = {extent.width / ui->DisplaySize.x, extent.height / ui->DisplaySize.y};
        // 将 ImGui 的绘制数据转换成 Vulkan 命令，录制到当前命令缓冲区以绘制界面和视口。
        ImGui_ImplVulkan_RenderDrawData(ui, command);
    }
    // 结束 UI 渲染通道，按通道设置保留画面并将图像切换到可呈现布局。
    vkCmdEndRenderPass(command);
}

void Presenter::BlitScene(VkCommandBuffer command, VkImage image)
{
    Transition(command, scene, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
               VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    Transition(command, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageBlit region{};
    region.srcSubresource = region.dstSubresource = colorLayer;
    region.srcOffsets[1] = {int32_t(sceneSize.width), int32_t(sceneSize.height), 1};
    region.dstOffsets[1] = {int32_t(extent.width), int32_t(extent.height), 1};
    // 录制缩放复制命令，用最近邻采样把场景图铺满窗口，供无编辑器模式直接显示。
    vkCmdBlitImage(command, scene, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_NEAREST);
    Transition(command, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, 0);
}

bool Presenter::Present(VkCommandBuffer command, VkBuffer pixels)
{
    Transition(command, scene, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy copy{};
    copy.imageSubresource = colorLayer;
    copy.imageExtent = {sceneSize.width, sceneSize.height, 1};
    // 录制复制命令，把渲染器输出缓冲区中的像素写入场景图，供 UI 采样或直接显示。
    vkCmdCopyBufferToImage(command, pixels, scene, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    const Target& target = targets[current];
    if (editor)
    {
        DrawEditor(command, target);
    }
    else
    {
        BlitScene(command, target.image);
    }

    gpu.Submit(acquired, target.complete);
    VkPresentInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &target.complete;
    info.swapchainCount = 1;
    info.pSwapchains = &swapchain;
    info.pImageIndices = &current;
    // 提交呈现请求，让队列等到本帧绘制完成的信号后，再把图像交给窗口系统显示。
    const auto status = vkQueuePresentKHR(gpu.queue, &info);
    if (status == VK_ERROR_SURFACE_LOST_KHR)
    {
        Suspend();
        return false;
    }
    if (status == VK_ERROR_OUT_OF_DATE_KHR || status == VK_SUBOPTIMAL_KHR)
    {
        rebuild = true;
        return status == VK_SUBOPTIMAL_KHR;
    }
    CheckVulkan(status, "Present image");
    return true;
}
