#include "Renderer/Vulkan/Graphics.h"
#include "Renderer/Vulkan/Pipelines.h"
#include "Common/Constants.h"
#include "Shaders.h"

#include <algorithm>
#include <array>

namespace Render
{
namespace
{
constexpr VkFormat sceneFormats[] = {VK_FORMAT_D32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32G32B32A32_UINT};
constexpr VkFormat shadowFormats[] = {VK_FORMAT_D16_UNORM};
constexpr VkFormat rsmFormats[] = {VK_FORMAT_D16_UNORM, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT};
constexpr VkExtent2D rsmSize{RSM_SIZE, RSM_SIZE};

void CreatePass(VkDevice device, std::span<const VkFormat> formats, VkPipelineStageFlags reader, VkRenderPass& pass)
{
    // 0 为深度，仅 SSDO 的主相机额外保存漫反射 IBL。
    std::array<VkAttachmentDescription,4> attachments{};
    const uint32_t count = static_cast<uint32_t>(formats.size());
    const bool shadow = count == 1;
    for (uint32_t i = 0; i < count; ++i)
    {
        auto& target = attachments[i];
        target.format = formats[i];
        target.samples = VK_SAMPLE_COUNT_1_BIT;
        target.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        target.storeOp = shadow || i ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        target.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        target.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        target.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        target.finalLayout = shadow ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL :
            i ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    }
    const VkAttachmentReference depth{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference colors[] = {
        {1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}, {2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        {3, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}
    };
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.pDepthStencilAttachment = &depth;
    subpass.colorAttachmentCount = count - 1;
    subpass.pColorAttachments = colors;

    // 阴影深度供复制，主相机颜色供计算合成，RSM 颜色供主相机片元读取。
    // 外部依赖也覆盖多盏灯和透明分区重绘时的附件复用。
    constexpr auto stages = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr auto writes = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    const VkAccessFlags read = shadow ? VK_ACCESS_TRANSFER_READ_BIT : VK_ACCESS_SHADER_READ_BIT;
    const VkSubpassDependency dependencies[] = {
        {VK_SUBPASS_EXTERNAL, 0, reader | stages, stages, read | writes,
         writes | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 0},
        {0, VK_SUBPASS_EXTERNAL, stages, reader, writes, read, 0}
    };
    VkRenderPassCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    info.attachmentCount = count;
    info.pAttachments = attachments.data();
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = std::size(dependencies);
    info.pDependencies = dependencies;
    // 创建渲染通道，规定绘制前清空哪些附件、绘制后保留哪些结果以及如何切换图像布局。
    CheckVulkan(vkCreateRenderPass(device, &info, nullptr, &pass), "Create scene render pass");
}

enum class Draw { Opaque, Blend, Shadow, Rsm, SsdoOpaque, SsdoBlend };

void CreatePipeline(VkDevice device, VkPipelineLayout layout, VkRenderPass pass, Draw draw, VkPipeline& pipeline)
{
    const bool shadow = draw == Draw::Shadow;
    const bool blend = draw == Draw::Blend || draw == Draw::SsdoBlend;
    const bool ssdo = draw == Draw::SsdoOpaque || draw == Draw::SsdoBlend;
    const bool rsm = draw == Draw::Rsm;
    const auto vertex = shadow ? std::span<const uint32_t>(Shader::Shadow) :
        rsm ? std::span<const uint32_t>(Shader::Rsm) : std::span<const uint32_t>(Shader::Scene);
    const auto fragment = shadow ? std::span<const uint32_t>(Shader::Mask) :
        rsm ? std::span<const uint32_t>(Shader::Flux) :
        draw == Draw::SsdoOpaque ? std::span<const uint32_t>(Shader::SsdoOpaque) :
        blend ? std::span<const uint32_t>(Shader::Blend) : std::span<const uint32_t>(Shader::Opaque);
    ShaderModule vs(device, vertex, VK_SHADER_STAGE_VERTEX_BIT);
    ShaderModule fs(device, fragment, VK_SHADER_STAGE_FRAGMENT_BIT);
    const VkPipelineShaderStageCreateInfo shaders[] = {vs.stage, fs.stage};

    // 各顶点着色器以 gl_VertexIndex 读取同一份 Face 缓冲。
    VkPipelineVertexInputStateCreateInfo input{};
    input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    view.viewportCount = view.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo samples{};
    samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = !blend;
    depth.depthCompareOp = VK_COMPARE_OP_LESS;

    VkPipelineColorBlendAttachmentState color{};
    if (!blend)
    {
        color.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                               VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    }
    const VkPipelineColorBlendAttachmentState colors[] = {color, color, color};
    VkPipelineColorBlendStateCreateInfo output{};
    output.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    output.attachmentCount = shadow ? 0 : ssdo ? 3 : 2;
    output.pAttachments = colors;
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = std::size(dynamicStates);
    dynamic.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.stageCount = std::size(shaders);
    info.pStages = shaders;
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &view;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &output;
    info.pDynamicState = &dynamic;
    info.layout = layout;
    info.renderPass = pass;
    // 把着色器、光栅化和深度测试等设置组合成图形管线，供对应的绘制命令复用。
    CheckVulkan(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
                "Create scene graphics pipeline");
}
}

void Graphics::Attachment::Create(Device& gpu, VkExtent2D size, VkFormat format, VkImageUsageFlags usage)
{
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {size.width, size.height, 1};
    info.mipLevels = info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    // 按给定尺寸和格式创建二维图像，作为绘制时写入颜色或深度的附件。
    CheckVulkan(vkCreateImage(gpu.device, &info, nullptr, &image), "Create framebuffer attachment");
    VkMemoryRequirements requirements{};
    // 查询这张图像需要的内存大小、对齐方式和兼容的内存类型，供后续分配使用。
    vkGetImageMemoryRequirements(gpu.device, image, &requirements);
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = gpu.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    // 为附件分配设备本地内存，用来存放 GPU 绘制出的像素数据。
    CheckVulkan(vkAllocateMemory(gpu.device, &allocation, nullptr, &memory), "Allocate framebuffer attachment");
    // 把分配的内存绑定到图像，让 GPU 知道这张图像的数据存在哪里。
    CheckVulkan(vkBindImageMemory(gpu.device, image, memory, 0), "Bind framebuffer attachment");

    const auto aspect = usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT ? VK_IMAGE_ASPECT_COLOR_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
    VkImageViewCreateInfo create{};
    create.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    create.image = image;
    create.viewType = VK_IMAGE_VIEW_TYPE_2D;
    create.format = format;
    create.subresourceRange = {aspect, 0, 1, 0, 1};
    // 创建图像视图，指定帧缓冲要访问的是图像的颜色部分还是深度部分。
    CheckVulkan(vkCreateImageView(gpu.device, &create, nullptr, &view), "Create framebuffer view");
}

void Graphics::Attachment::Release(VkDevice device)
{
    // 先销毁引用这张图像的视图，再清理图像本身。
    vkDestroyImageView(device, view, nullptr);
    // 销毁附件图像对象，它绑定的内存还需单独释放。
    vkDestroyImage(device, image, nullptr);
    // 释放附件占用的设备内存，供后续资源分配使用。
    vkFreeMemory(device, memory, nullptr);
    *this = {};
}

void Graphics::Target::Create(VkDevice device, VkExtent2D size, std::span<const VkImageView> views)
{
    VkFramebufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    info.renderPass = pass;
    info.attachmentCount = static_cast<uint32_t>(views.size());
    info.pAttachments = views.data();
    info.width = size.width;
    info.height = size.height;
    info.layers = 1;
    // 创建帧缓冲，把渲染通道的各个附件对应到实际要写入的图像视图。
    CheckVulkan(vkCreateFramebuffer(device, &info, nullptr, &framebuffer), "Create scene framebuffer");
    extent = size;
}

void Graphics::Target::Begin(VkCommandBuffer cmd, VkRect2D region, VkExtent2D viewportSize) const
{
    VkClearValue clear[4]{};
    clear[0].depthStencil.depth = 1.0f;
    VkRenderPassBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin.renderPass = pass;
    begin.framebuffer = framebuffer;
    begin.renderArea = region;
    begin.clearValueCount = std::size(clear);
    begin.pClearValues = clear;
    // 录制开始渲染通道的命令，绘制前按清除值重置当前区域的附件内容。
    vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport{0, 0, float(viewportSize.width), float(viewportSize.height), 0, 1};
    // 阴影按本视图分辨率绘制，主相机分区仍沿用完整画面视口。
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    // 设置裁剪矩形，只允许当前区域内的像素通过，分块重绘时保留原来的投影。
    vkCmdSetScissor(cmd, 0, 1, &region);
}

void Graphics::Initialize(VkPipelineLayout layout)
{
    VkFormatProperties properties{};
    // 检查设备能否直接写入并采样 32 位浮点 RGB，否则沿用 RSM 支持的半精度格式。
    vkGetPhysicalDeviceFormatProperties(gpu.physical, iblFormat, &properties);
    constexpr auto required = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if ((properties.optimalTilingFeatures & required) != required)
    {
        iblFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    }
    const VkFormat ssdoFormats[] = {sceneFormats[0], sceneFormats[1], sceneFormats[2], iblFormat};
    CreatePass(gpu.device, ssdoFormats, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, ssdoScene.pass);
    CreatePass(gpu.device, sceneFormats, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, scene.pass);
    CreatePass(gpu.device, shadowFormats, VK_PIPELINE_STAGE_TRANSFER_BIT, shadow.pass);
    CreatePass(gpu.device, rsmFormats, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, rsm.pass);
    CreatePipeline(gpu.device, layout, scene.pass, Draw::Opaque, opaquePipeline);
    CreatePipeline(gpu.device, layout, scene.pass, Draw::Blend, blendPipeline);
    CreatePipeline(gpu.device, layout, ssdoScene.pass, Draw::SsdoOpaque, ssdoOpaquePipeline);
    CreatePipeline(gpu.device, layout, ssdoScene.pass, Draw::SsdoBlend, ssdoBlendPipeline);
    CreatePipeline(gpu.device, layout, shadow.pass, Draw::Shadow, shadowPipeline);
    CreatePipeline(gpu.device, layout, rsm.pass, Draw::Rsm, rsmPipeline);
}

Graphics::~Graphics()
{
    // 销毁绘制不透明物体和镂空材质的管线，释放其占用的资源。
    vkDestroyPipeline(gpu.device, opaquePipeline, nullptr);
    // 销毁收集透明片元的管线，释放透明绘制所用的资源。
    vkDestroyPipeline(gpu.device, blendPipeline, nullptr);
    // 销毁附带漫反射 IBL 输出的不透明绘制管线。
    vkDestroyPipeline(gpu.device, ssdoOpaquePipeline, nullptr);
    // 销毁匹配三个颜色附件的透明绘制管线。
    vkDestroyPipeline(gpu.device, ssdoBlendPipeline, nullptr);
    // 销毁生成阴影深度图的管线，释放阴影绘制所用的资源。
    vkDestroyPipeline(gpu.device, shadowPipeline, nullptr);
    // 销毁生成反射阴影图的图形管线。
    vkDestroyPipeline(gpu.device, rsmPipeline, nullptr);
    // 销毁主相机帧缓冲，解除它对深度、颜色和表面信息视图的引用。
    vkDestroyFramebuffer(gpu.device, scene.framebuffer, nullptr);
    // 解除 SSDO 帧缓冲对共享附件及漫反射 IBL 的引用。
    vkDestroyFramebuffer(gpu.device, ssdoScene.framebuffer, nullptr);
    // 销毁阴影帧缓冲，解除它对阴影深度视图的引用。
    vkDestroyFramebuffer(gpu.device, shadow.framebuffer, nullptr);
    // 释放反射阴影帧缓冲对光源视角附件的引用。
    vkDestroyFramebuffer(gpu.device, rsm.framebuffer, nullptr);
    // 退出渲染器时销毁场景渲染通道，释放定义主相机附件用法的资源。
    vkDestroyRenderPass(gpu.device, scene.pass, nullptr);
    // 释放 SSDO 主相机的渲染通道。
    vkDestroyRenderPass(gpu.device, ssdoScene.pass, nullptr);
    // 销毁阴影渲染通道，释放描述阴影深度图读写规则的资源。
    vkDestroyRenderPass(gpu.device, shadow.pass, nullptr);
    // 销毁定义反射阴影图写入与采样依赖的渲染通道。
    vkDestroyRenderPass(gpu.device, rsm.pass, nullptr);
    depth.Release(gpu.device);
    radiance.Release(gpu.device);
    surface.Release(gpu.device);
    diffuseIbl.Release(gpu.device);
    shadowDepth.Release(gpu.device);
    rsmDepth.Release(gpu.device);
    rsmFlux.Release(gpu.device);
    rsmNormal.Release(gpu.device);
}

void Graphics::Resize(VkCommandBuffer cmd, VkExtent2D size, uint32_t shadowSide, bool useRsm, bool useSsdo)
{
    constexpr auto colorUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    // 公用一张足够大的附件，小视图只清除、绘制和复制左上方的方形区域。
    if (shadowSide > shadow.extent.width)
    {
        // 上一帧结束后解除旧帧缓冲对小尺寸深度附件的引用。
        vkDestroyFramebuffer(gpu.device, shadow.framebuffer, nullptr);
        shadow.framebuffer = {};
        shadowDepth.Release(gpu.device);
        const VkExtent2D shadowSize{shadowSide, shadowSide};
        shadowDepth.Create(gpu, shadowSize, shadowFormats[0],
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        shadow.Create(gpu.device, shadowSize, std::span(&shadowDepth.view, 1));
    }
    if (useRsm && !rsm.framebuffer)
    {
        rsmFlux.Release(gpu.device);
        rsmDepth.Create(gpu, rsmSize, rsmFormats[0], VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        rsmFlux.Create(gpu, rsmSize, rsmFormats[1], colorUsage);
        rsmNormal.Create(gpu, rsmSize, rsmFormats[2], colorUsage);
        const VkImageView views[] = {rsmDepth.view, rsmFlux.view, rsmNormal.view};
        rsm.Create(gpu.device, rsmSize, views);
    }
    else if (!rsmFlux.view)
    {
        // 首次启用前，两个未采样的描述符共用 1×1 占位图。启用后可一直绑定已绘制的只读附件。
        rsmFlux.Create(gpu, {1, 1}, rsmFormats[1], colorUsage);
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.image = rsmFlux.image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        // 首次绑定前将占位图切换到片元采样所需的只读布局。
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &barrier);
    }
    // 两种布局共享前三个附件；同尺寸来回切换时只改变所用的帧缓冲。
    ssdoActive = useSsdo;
    if (size.width != scene.extent.width || size.height != scene.extent.height)
    {
        // 重建共享附件前先解除普通主相机帧缓冲的引用。
        vkDestroyFramebuffer(gpu.device, scene.framebuffer, nullptr);
        // 同步失效带第三个颜色附件的帧缓冲。
        vkDestroyFramebuffer(gpu.device, ssdoScene.framebuffer, nullptr);
        scene.framebuffer = ssdoScene.framebuffer = VK_NULL_HANDLE;
        depth.Release(gpu.device);
        radiance.Release(gpu.device);
        surface.Release(gpu.device);
        diffuseIbl.Release(gpu.device);
        depth.Create(gpu, size, sceneFormats[0], VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        radiance.Create(gpu, size, sceneFormats[1], colorUsage);
        surface.Create(gpu, size, sceneFormats[2], colorUsage);
        const VkImageView views[] = {depth.view, radiance.view, surface.view};
        scene.Create(gpu.device, size, views);
    }
    if (useSsdo && !ssdoScene.framebuffer)
    {
        diffuseIbl.Create(gpu, size, iblFormat, colorUsage);
        const VkImageView views[] = {depth.view, radiance.view, surface.view, diffuseIbl.view};
        ssdoScene.Create(gpu.device, size, views);
    }
}

void Graphics::DrawShadow(VkCommandBuffer cmd, uint32_t vertices, VkBuffer depths, VkDeviceSize offset, uint32_t side) const
{
    const VkExtent2D shadowSize{side, side};
    shadow.Begin(cmd, {{0, 0}, shadowSize}, shadowSize);
    // 绑定阴影管线，让接下来的绘制从当前光源的视角计算深度。
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipeline);
    // 录制绘制三角形的命令，让阴影图记录沿光照方向最先遇到的遮挡物深度。
    vkCmdDraw(cmd, vertices, 1, 0, 0);
    // 结束阴影渲染通道，让深度图切换到可作为复制源的布局。
    vkCmdEndRenderPass(cmd);

    VkBufferImageCopy copy{};
    copy.bufferOffset = offset;
    copy.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
    copy.imageExtent = {shadowSize.width, shadowSize.height, 1};
    // 将阴影深度图复制到缓冲区中这盏灯对应的位置，供后续着色时判断遮挡。
    vkCmdCopyImageToBuffer(cmd, shadowDepth.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, depths, 1, &copy);
}

void Graphics::DrawRsm(VkCommandBuffer cmd, uint32_t vertices) const
{
    rsm.Begin(cmd, {{0, 0}, rsmSize}, rsmSize);
    // 绑定主平行光视角下输出通量和法线的管线。
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, rsmPipeline);
    // 绘制地面和实体表面，保留主光沿途首先命中的片元。
    vkCmdDraw(cmd, vertices, 1, 0, 0);
    // 将两张颜色附件切到只读布局，供后续所有主相机分区共享。
    vkCmdEndRenderPass(cmd);
}

void Graphics::DrawScene(VkCommandBuffer cmd, uint32_t vertices, bool blend, bool useRsm, VkRect2D region) const
{
    // 透明链表溢出时，每个分区也要有完整的实体滤波邻域，透明片元仍只收集分区内部。
    VkRect2D opaque = region;
    if (useRsm && blend)
    {
        opaque.offset.x = std::max(0, region.offset.x - GI_FILTER_RADIUS);
        opaque.offset.y = std::max(0, region.offset.y - GI_FILTER_RADIUS);
        opaque.extent.width = std::min(scene.extent.width, region.offset.x + region.extent.width + GI_FILTER_RADIUS)
                            - opaque.offset.x;
        opaque.extent.height = std::min(scene.extent.height, region.offset.y + region.extent.height + GI_FILTER_RADIUS)
                             - opaque.offset.y;
    }
    (ssdoActive ? ssdoScene : scene).Begin(cmd, opaque, scene.extent);
    // 绑定不透明管线，启用深度测试和深度写入，为透明物体提供遮挡信息。
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ssdoActive ? ssdoOpaquePipeline : opaquePipeline);
    // 以实例编号 0 绘制网格，让着色器筛出不透明和镂空材质，写入颜色、深度和表面信息。
    vkCmdDraw(cmd, vertices, 1, 0, 0);
    if (blend)
    {
        // 将透明链表的写入范围恢复到本次要合成的分区。
        vkCmdSetScissor(cmd, 0, 1, &region);
        // 切换到透明管线，沿用已有深度剔除被遮挡的片元，同时关闭深度写入。
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ssdoActive ? ssdoBlendPipeline : blendPipeline);
        // 以实例编号 1 再绘制同一网格，把可见的透明片元存入每个像素的链表，供后续排序合成。
        vkCmdDraw(cmd, vertices, 1, 0, 1);
    }
    // 结束场景渲染通道，将颜色和表面信息附件切换到只读布局，供计算着色器合成画面。
    vkCmdEndRenderPass(cmd);
}
}
