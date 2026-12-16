#pragma once

#include "Renderer/Vulkan/Device.h"
#include <string>

// 仅首帧快照分配读回缓冲。PPM 读取合成 UI 之前的原始 RGBA8。
class Snapshot
{
public:
    explicit Snapshot(Device& gpu) : gpu(gpu) {}
    ~Snapshot();
    Snapshot(const Snapshot&) = delete;
    Snapshot& operator=(const Snapshot&) = delete;

    void Record(VkCommandBuffer command, VkBuffer source, VkExtent2D size);
    bool Save(const std::string& path);

private:
    Device& gpu;
    VkExtent2D size{};
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    void* pixels{};
};
