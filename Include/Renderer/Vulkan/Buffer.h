#pragma once

#include "Renderer/Vulkan/Device.h"
#include <span>

namespace Render
{
// 单帧在途，调用 Resize 前由 Device::Begin 等待上一次提交完成。
class Buffer
{
public:
    Buffer() = default;
    ~Buffer();
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    void Resize(Device& gpu, VkDeviceSize bytes, bool staging = false);
    void Release();
    void Write(std::span<const std::byte> data, VkDeviceSize offset = 0);
    uint32_t ReadCounter() const;

    VkBuffer handle{};
    VkDeviceSize size{};

private:
    VkDevice device{};
    VkDeviceMemory memory{};
};
}
