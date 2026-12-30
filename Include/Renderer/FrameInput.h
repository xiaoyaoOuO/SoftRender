#pragma once

#include "Objects/Light.h"
#include <vector>

class Environment;

enum class AntiAliasingMode
{
    Taa,
    Fxaa,
    Off,
};

enum class GiMode
{
    Off,
    Rsm,
    Ssdo,
};

enum class GiPreview
{
    Composite,
    Indirect,
    Visibility,
};

struct FrameInstance : MeshView
{
    glm::mat4 model{1.0f};
    bool castsShadow = true;
};

// 本帧提交期间借用场景资源，访问权到本帧提交完毕为止。
// 实例顺序同时决定等深优先级和 TAA 表面编号，0 留给背景。
struct FrameInput
{
    std::uint32_t width = 0, height = 0;
    glm::mat4 view{1.0f}, projection{1.0f};
    glm::vec3 cameraPosition{0};
    std::vector<FrameInstance> instances;
    std::span<const Light> lights;
    const Environment* environment = nullptr;
    float iblIntensity = 1.0f;
    AntiAliasingMode aa = AntiAliasingMode::Taa;
    GiMode gi = GiMode::Off;
    std::uint32_t rsmSource = UINT32_MAX; // 自动选择灯表中第一盏有效的平行光或聚光灯。
    GiPreview giPreview = GiPreview::Composite;
    std::uint32_t ssdoSamples = 16;
    bool resetHistory = true;
    bool meshChanged = true; // 仅在增删对象或重建预设时重新上传局部几何。
};
