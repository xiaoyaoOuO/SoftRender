#pragma once

#include <memory>
#include <vulkan/vulkan.h>

struct Device;
struct FrameInput;

// 只录制场景计算。提交、等待、显示和快照均由调用方控制。
class VulkanRenderer
{
public:
    explicit VulkanRenderer(Device& device);
    ~VulkanRenderer();

    // 单帧在途。返回紧密排列、从上到下的 RGBA8 缓冲，可直接用作传输源。
    VkBuffer Record(VkCommandBuffer command, const FrameInput& frame);
    void ResetHistory();

private:
    struct State;
    std::unique_ptr<State> state;
};
