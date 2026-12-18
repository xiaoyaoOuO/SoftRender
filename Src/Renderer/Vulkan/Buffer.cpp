#include "Renderer/Vulkan/Buffer.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace Render
{
Buffer::~Buffer()
{
    Release();
}

void Buffer::Release()
{
    if (!device)
    {
        return;
    }
    vkDestroyBuffer(device, handle, nullptr);
    vkFreeMemory(device, memory, nullptr);
    handle = {};
    memory = {};
    device = {};
    size = 0;
}

void Buffer::Resize(Device& gpu, VkDeviceSize bytes, bool staging)
{
    bytes = std::max<VkDeviceSize>(bytes, 16);
    if (bytes == size)
    {
        return;
    }
    Release();
    device = gpu.device;
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = bytes;
    info.usage = staging ? VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT :
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    CheckVulkan(vkCreateBuffer(device, &info, nullptr, &handle), "Create render buffer");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device, handle, &requirements);
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = gpu.MemoryType(requirements.memoryTypeBits,
        staging ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    CheckVulkan(vkAllocateMemory(device, &allocation, nullptr, &memory), "Allocate render buffer");
    CheckVulkan(vkBindBufferMemory(device, handle, memory, 0), "Bind render buffer");
    size = bytes;
}

void Buffer::Write(std::span<const std::byte> data, VkDeviceSize offset)
{
    if (data.empty())
    {
        return;
    }
    if (offset > size || data.size() > size-offset)
    {
        throw std::length_error("Staging buffer overflow");
    }
    void* mapped{};
    CheckVulkan(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped), "Map staging buffer");
    std::memcpy(static_cast<std::byte*>(mapped)+offset, data.data(), data.size());
    // 刷新完整分配，尾部无需额外假设 nonCoherentAtomSize。
    VkMappedMemoryRange range{};
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = memory;
    range.size = VK_WHOLE_SIZE;
    VkResult result = vkFlushMappedMemoryRanges(device, 1, &range);
    vkUnmapMemory(device, memory);
    CheckVulkan(result, "Flush staging buffer");
}

uint32_t Buffer::ReadCounter() const
{
    void* mapped{};
    CheckVulkan(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped), "Map fragment counter");
    VkMappedMemoryRange range{};
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = memory;
    range.size = VK_WHOLE_SIZE;
    const VkResult result = vkInvalidateMappedMemoryRanges(device, 1, &range);
    uint32_t value = 0;
    if (result == VK_SUCCESS)
    {
        std::memcpy(&value, mapped, sizeof(value));
    }
    vkUnmapMemory(device, memory);
    CheckVulkan(result, "Read fragment counter");
    return value;
}
}
