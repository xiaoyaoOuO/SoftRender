#include "Screen/Snapshot.h"
#include "Utility/PathText.h"

#include <fstream>
#include <vector>

Snapshot::~Snapshot()
{
    if (buffer)
    {
        // 等 GPU 完成已提交的工作，避免在复制像素时释放截图缓冲区。
        vkDeviceWaitIdle(gpu.device);
        if (pixels)
        {
            // 解除截图内存到 CPU 地址空间的映射，之后不能再通过 pixels 读取像素。
            vkUnmapMemory(gpu.device, memory);
        }
        // 销毁用于读回像素的缓冲区对象，底层内存由下一步单独释放。
        vkDestroyBuffer(gpu.device, buffer, nullptr);
        // 释放为这张截图分配的内存，归还整帧像素占用的空间。
        vkFreeMemory(gpu.device, memory, nullptr);
    }
}

void Snapshot::Record(VkCommandBuffer command, VkBuffer source, VkExtent2D extent)
{
    size = extent;
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = VkDeviceSize(size.width) * size.height * 4;
    info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    // 创建接收复制结果的缓冲区，按每像素 4 字节容纳整帧 RGBA 数据。
    CheckVulkan(vkCreateBuffer(gpu.device, &info, nullptr, &buffer), "Create snapshot buffer");

    VkMemoryRequirements requirements{};
    // 查询截图缓冲区需要的内存大小和可用的内存类型，以便选择 CPU 能读取的内存。
    vkGetBufferMemoryRequirements(gpu.device, buffer, &requirements);
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = gpu.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    // 分配 CPU 可访问的内存，供 GPU 写入截图、CPU 读出像素。
    CheckVulkan(vkAllocateMemory(gpu.device, &allocation, nullptr, &memory), "Allocate snapshot memory");
    // 把截图缓冲区绑定到这块内存的起始位置，让复制进来的像素存放在这里。
    CheckVulkan(vkBindBufferMemory(gpu.device, buffer, memory, 0), "Bind snapshot memory");

    VkBufferCopy copy{0, 0, info.size};
    // 录制复制命令，把渲染结果从输出缓冲区复制到截图缓冲区。
    vkCmdCopyBuffer(command, source, buffer, 1, &copy);
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    // 插入内存屏障，让 GPU 复制的像素对 CPU 可见，Save 中的 gpu.Wait() 负责等待复制完成。
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 1, &barrier, 0, nullptr, 0, nullptr);
}

bool Snapshot::Save(const std::string& path)
{
    gpu.Wait();
    // 将截图内存映射到 CPU 地址空间，取得写入图片文件时要用的像素指针。
    CheckVulkan(vkMapMemory(gpu.device, memory, 0, VK_WHOLE_SIZE, 0, &pixels), "Map snapshot");
    VkMappedMemoryRange range{};
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = memory;
    range.size = VK_WHOLE_SIZE;
    // 让映射范围内的 CPU 旧缓存失效，确保保存的是 GPU 刚写入的像素。
    CheckVulkan(vkInvalidateMappedMemoryRanges(gpu.device, 1, &range), "Invalidate snapshot cache");

    std::ofstream file(PathFromUtf8(path), std::ios::binary | std::ios::trunc);
    file << "P6\n" << size.width << ' ' << size.height << "\n255\n";
    const auto* rgba = static_cast<const char*>(pixels);
    std::vector<char> row(size_t(size.width) * 3);
    for (uint32_t y = 0; y < size.height && file; ++y)
    {
        for (size_t x = 0; x < row.size(); x += 3, rgba += 4)
        {
            row[x] = rgba[0];
            row[x + 1] = rgba[1];
            row[x + 2] = rgba[2];
        }
        file.write(row.data(), static_cast<std::streamsize>(row.size()));
    }
    file.close();
    return file.good();
}
