#include "Screen/Snapshot.h"
#include "Utility/PathText.h"

#include <fstream>
#include <vector>

Snapshot::~Snapshot()
{
    if (buffer)
    {
        vkDeviceWaitIdle(gpu.device);
        if (pixels)
        {
            vkUnmapMemory(gpu.device, memory);
        }
        vkDestroyBuffer(gpu.device, buffer, nullptr);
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
    CheckVulkan(vkCreateBuffer(gpu.device, &info, nullptr, &buffer), "Create snapshot buffer");

    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(gpu.device, buffer, &requirements);
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = gpu.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    CheckVulkan(vkAllocateMemory(gpu.device, &allocation, nullptr, &memory), "Allocate snapshot memory");
    CheckVulkan(vkBindBufferMemory(gpu.device, buffer, memory, 0), "Bind snapshot memory");

    VkBufferCopy copy{0, 0, info.size};
    vkCmdCopyBuffer(command, source, buffer, 1, &copy);
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 1, &barrier, 0, nullptr, 0, nullptr);
}

bool Snapshot::Save(const std::string& path)
{
    gpu.Wait();
    CheckVulkan(vkMapMemory(gpu.device, memory, 0, VK_WHOLE_SIZE, 0, &pixels), "Map snapshot");
    VkMappedMemoryRange range{};
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = memory;
    range.size = VK_WHOLE_SIZE;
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
