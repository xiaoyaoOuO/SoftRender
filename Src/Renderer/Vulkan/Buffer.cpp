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
    // 先销毁缓冲区对象，解除它与底层内存的绑定。
    vkDestroyBuffer(device, handle, nullptr);
    // 再释放单独分配给这个缓冲区的内存，让这块空间可以重新使用。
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
    // 按大小和用途创建缓冲区对象，用于中转数据或供着色器读写，此时还没有绑定内存。
    CheckVulkan(vkCreateBuffer(device, &info, nullptr, &handle), "Create render buffer");
    VkMemoryRequirements requirements{};
    // 查询缓冲区实际需要的内存大小和兼容的内存类型，为分配内存做准备。
    vkGetBufferMemoryRequirements(device, handle, &requirements);
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = gpu.MemoryType(requirements.memoryTypeBits,
        staging ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    // 为暂存缓冲区分配 CPU 可访问的内存，为着色器使用的缓冲区分配设备本地内存。
    CheckVulkan(vkAllocateMemory(device, &allocation, nullptr, &memory), "Allocate render buffer");
    // 把缓冲区绑定到这块内存的起始位置，让缓冲区有实际存放数据的空间。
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
    // 把暂存内存映射成 CPU 可访问的指针，方便按偏移量写入待上传的数据。
    CheckVulkan(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped), "Map staging buffer");
    std::memcpy(static_cast<std::byte*>(mapped)+offset, data.data(), data.size());
    // 刷新完整分配，尾部无需额外假设 nonCoherentAtomSize。
    VkMappedMemoryRange range{};
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = memory;
    range.size = VK_WHOLE_SIZE;
    // 刷新映射范围，让 GPU 后续复制数据时能看到 CPU 刚写入的内容。
    VkResult result = vkFlushMappedMemoryRanges(device, 1, &range);
    // 写入结束后解除映射，保留暂存内存供 GPU 复制数据。
    vkUnmapMemory(device, memory);
    CheckVulkan(result, "Flush staging buffer");
}

uint32_t Buffer::ReadCounter() const
{
    void* mapped{};
    // 映射存有透明片元计数的暂存内存，取得 CPU 读回计数所需的指针。
    CheckVulkan(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped), "Map fragment counter");
    VkMappedMemoryRange range{};
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = memory;
    range.size = VK_WHOLE_SIZE;
    // 使映射范围内的旧缓存失效，让 CPU 能读到 GPU 刚复制过来的片元计数。
    const VkResult result = vkInvalidateMappedMemoryRanges(device, 1, &range);
    uint32_t value = 0;
    if (result == VK_SUCCESS)
    {
        std::memcpy(&value, mapped, sizeof(value));
    }
    // 解除暂存内存的映射，确保读回计数失败时也能在抛出异常前释放映射。
    vkUnmapMemory(device, memory);
    CheckVulkan(result, "Read fragment counter");
    return value;
}
}
