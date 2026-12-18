#pragma once

#include <memory>
#include <vulkan/vulkan.h>

struct Device;
struct FrameInput;

// 图形和计算共用单帧命令。透明片元可能溢出时，在合成前提交并检查计数。
class VulkanRenderer
{
public:
    explicit VulkanRenderer(Device& device);
    ~VulkanRenderer();

    // 返回仍在录制的命令和紧密排列、从上到下的 RGBA8 缓冲，供显示或快照使用。
    struct RecordedFrame
    {
        VkCommandBuffer command;
        VkBuffer pixels;
    };
    RecordedFrame Record(const FrameInput& frame);
    void ResetHistory();

private:
    struct State;
    std::unique_ptr<State> state;
};
