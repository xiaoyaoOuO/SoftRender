#include "Renderer/Vulkan/Graphics.h"
#include "Renderer/Vulkan/Pipelines.h"
#include "Common/Constants.h"
#include "Shaders.h"

#include <array>

namespace Render
{
namespace
{
constexpr VkFormat sceneFormats[] = {VK_FORMAT_D32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32G32_UINT};
constexpr VkFormat shadowFormat = VK_FORMAT_D16_UNORM;
constexpr VkExtent2D shadowSize{SHADOW_SIZE, SHADOW_SIZE};

void CreatePass(VkDevice device, bool shadow, VkRenderPass& pass)
{
    // 0 为深度，主相机额外输出线性颜色和 TAA 所需的表面信息。
    std::array<VkAttachmentDescription,3> attachments{};
    const uint32_t count = shadow ? 1 : 3;
    for (uint32_t i = 0; i < count; ++i)
    {
        auto& target = attachments[i];
        target.format = shadow ? shadowFormat : sceneFormats[i];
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
        {1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}, {2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}
    };
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.pDepthStencilAttachment = &depth;
    subpass.colorAttachmentCount = count - 1;
    subpass.pColorAttachments = colors;

    // 多盏灯重用同一张深度附件。主相机在透明片元超出容量时也会重用附件。
    constexpr auto stages = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr auto writes = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    const VkPipelineStageFlags reader = shadow ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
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
    CheckVulkan(vkCreateRenderPass(device, &info, nullptr, &pass), "Create scene render pass");
}

enum class Draw { Opaque, Blend, Shadow };

void CreatePipeline(VkDevice device, VkPipelineLayout layout, VkRenderPass pass, Draw draw, VkPipeline& pipeline)
{
    const bool shadow = draw == Draw::Shadow;
    const bool blend = draw == Draw::Blend;
    const auto vertex = shadow ? std::span<const uint32_t>(Shader::Shadow) : std::span<const uint32_t>(Shader::Scene);
    const auto fragment = shadow ? std::span<const uint32_t>(Shader::Mask) :
        blend ? std::span<const uint32_t>(Shader::Blend) : std::span<const uint32_t>(Shader::Opaque);
    ShaderModule vs(device, vertex, VK_SHADER_STAGE_VERTEX_BIT);
    ShaderModule fs(device, fragment, VK_SHADER_STAGE_FRAGMENT_BIT);
    const VkPipelineShaderStageCreateInfo shaders[] = {vs.stage, fs.stage};

    // 顶点着色器以 gl_VertexIndex 读取现有的 Face 缓冲，阴影拟合也使用同一份网格。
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
    const VkPipelineColorBlendAttachmentState colors[] = {color, color};
    VkPipelineColorBlendStateCreateInfo output{};
    output.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    output.attachmentCount = shadow ? 0 : std::size(colors);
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
    CheckVulkan(vkCreateImage(gpu.device, &info, nullptr, &image), "Create framebuffer attachment");
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(gpu.device, image, &requirements);
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = gpu.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    CheckVulkan(vkAllocateMemory(gpu.device, &allocation, nullptr, &memory), "Allocate framebuffer attachment");
    CheckVulkan(vkBindImageMemory(gpu.device, image, memory, 0), "Bind framebuffer attachment");

    const auto aspect = usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT ? VK_IMAGE_ASPECT_COLOR_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
    VkImageViewCreateInfo create{};
    create.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    create.image = image;
    create.viewType = VK_IMAGE_VIEW_TYPE_2D;
    create.format = format;
    create.subresourceRange = {aspect, 0, 1, 0, 1};
    CheckVulkan(vkCreateImageView(gpu.device, &create, nullptr, &view), "Create framebuffer view");
}

void Graphics::Attachment::Release(VkDevice device)
{
    vkDestroyImageView(device, view, nullptr);
    vkDestroyImage(device, image, nullptr);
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
    CheckVulkan(vkCreateFramebuffer(device, &info, nullptr, &framebuffer), "Create scene framebuffer");
    extent = size;
}

void Graphics::Target::Begin(VkCommandBuffer cmd, VkRect2D region) const
{
    VkClearValue clear[3]{};
    clear[0].depthStencil.depth = 1.0f;
    VkRenderPassBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin.renderPass = pass;
    begin.framebuffer = framebuffer;
    begin.renderArea = region;
    begin.clearValueCount = std::size(clear);
    begin.pClearValues = clear;
    vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &region);
}

void Graphics::Initialize(VkPipelineLayout layout)
{
    CreatePass(gpu.device, false, scene.pass);
    CreatePass(gpu.device, true, shadow.pass);
    CreatePipeline(gpu.device, layout, scene.pass, Draw::Opaque, opaquePipeline);
    CreatePipeline(gpu.device, layout, scene.pass, Draw::Blend, blendPipeline);
    CreatePipeline(gpu.device, layout, shadow.pass, Draw::Shadow, shadowPipeline);
}

Graphics::~Graphics()
{
    vkDestroyPipeline(gpu.device, opaquePipeline, nullptr);
    vkDestroyPipeline(gpu.device, blendPipeline, nullptr);
    vkDestroyPipeline(gpu.device, shadowPipeline, nullptr);
    vkDestroyFramebuffer(gpu.device, scene.framebuffer, nullptr);
    vkDestroyFramebuffer(gpu.device, shadow.framebuffer, nullptr);
    vkDestroyRenderPass(gpu.device, scene.pass, nullptr);
    vkDestroyRenderPass(gpu.device, shadow.pass, nullptr);
    depth.Release(gpu.device);
    radiance.Release(gpu.device);
    surface.Release(gpu.device);
    shadowDepth.Release(gpu.device);
}

void Graphics::Resize(VkExtent2D size, bool shadows)
{
    if (shadows && !shadow.framebuffer)
    {
        shadowDepth.Create(gpu, shadowSize, shadowFormat,
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        shadow.Create(gpu.device, shadowSize, std::span(&shadowDepth.view, 1));
    }
    if (size.width == scene.extent.width && size.height == scene.extent.height)
    {
        return;
    }
    vkDestroyFramebuffer(gpu.device, scene.framebuffer, nullptr);
    scene.framebuffer = VK_NULL_HANDLE;
    depth.Release(gpu.device);
    radiance.Release(gpu.device);
    surface.Release(gpu.device);
    constexpr auto colorUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    depth.Create(gpu, size, sceneFormats[0], VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    radiance.Create(gpu, size, sceneFormats[1], colorUsage);
    surface.Create(gpu, size, sceneFormats[2], colorUsage);
    const VkImageView views[] = {depth.view, radiance.view, surface.view};
    scene.Create(gpu.device, size, views);
}

void Graphics::DrawShadow(VkCommandBuffer cmd, uint32_t vertices, VkBuffer depths, VkDeviceSize offset) const
{
    shadow.Begin(cmd, {{0, 0}, shadowSize});
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipeline);
    vkCmdDraw(cmd, vertices, 1, 0, 0);
    vkCmdEndRenderPass(cmd);

    VkBufferImageCopy copy{};
    copy.bufferOffset = offset;
    copy.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
    copy.imageExtent = {shadowSize.width, shadowSize.height, 1};
    vkCmdCopyImageToBuffer(cmd, shadowDepth.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, depths, 1, &copy);
}

void Graphics::DrawScene(VkCommandBuffer cmd, uint32_t vertices, bool blend, VkRect2D region) const
{
    scene.Begin(cmd, region);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, opaquePipeline);
    vkCmdDraw(cmd, vertices, 1, 0, 0);
    if (blend)
    {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blendPipeline);
        vkCmdDraw(cmd, vertices, 1, 0, 1);
    }
    vkCmdEndRenderPass(cmd);
}
}
