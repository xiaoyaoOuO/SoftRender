#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include <glm/glm.hpp>

class PthreadPool;

struct TemporalFrame
{
    // 像素缓冲都按行存储，与 BeginFrame 指定的尺寸一致。
    std::span<const glm::u8vec4> color;   // 当前抖动样本的着色结果，8 位 sRGB。
    std::span<const float> depth;         // 深度测试胜出的片元的 NDC z，越小越近。
    std::span<const std::uint32_t> surface; // 同一个物体共享标记，背景为 0。
    std::span<const std::uint8_t> shadowChanges; // 同一接收点的可见度变化，阴影贴图未改变时为空。
    // 下标为 surfaceId - 1。将当前抖动 NDC（w=1）变换到上一帧无抖动裁剪空间。
    std::span<const glm::mat4> currentToPreviousClip;
    std::span<const std::uint8_t> blendCoverage;
};

class TemporalAA
{
public:
    static constexpr int SampleCount = 8; // Halton 抖动序列包含的采样位置数。

    // 光栅化前传入无抖动的 OpenGL 透视投影，返回当前样本的抖动投影。
    // 分辨率变化时重分配缓冲并重置历史。
    glm::mat4 BeginFrame(const glm::mat4& projection, int width, int height);

    // 着色完成后合成当前样本与历史，保存下一帧需要的状态，返回用于显示的像素缓冲。
    const std::vector<glm::u8vec4>& Resolve(const TemporalFrame& frame, PthreadPool& workers);

    // 使已有历史失效并从第一个抖动位置重新采样，保留缓冲以供复用。
    void Reset();

    // 表示上一帧的历史缓冲可用。每个像素仍需通过遮挡检查。
    bool HasHistory() const { return hasHistory; }

private:
    struct HistoryPixel
    {
        glm::vec3 color{0.0f}; // 该像素合成后的线性 RGB。
        float depth = 0.0f;    // 该像素附近最近表面的 NDC 深度。
        std::uint32_t surface = 0; // 与 depth 对应的物体标记。
        std::int16_t lumaDelta = 0; // 输入亮度最近一次显著变化，单位为 8 位亮度级。
        std::uint8_t inputLuma = 0;
        std::uint8_t flicker : 4 = 0; // 亮暗交替时上升，平稳时衰减。
        std::uint8_t blendAffected : 1 = 0; // 空间重建邻域内存在有效的 Blend 片元。
    };

    // 在上一帧像素坐标处执行双线性采样，仅接受物体标记匹配的样本。
    // 返回值 xyz 是线性颜色的加权和，w 是有效样本权重之和。w 为 0 表示历史不可用。
    glm::vec4 SampleHistory(glm::vec2 position, std::uint32_t surface) const;

    int width = 0;
    int height = 0;
    int sampleIndex = 0;        // 当前帧使用的抖动序号，到序列末尾后循环。
    bool hasHistory = false;
    glm::vec2 jitter{0.0f};    // 投影在屏幕上的亚像素位移，Y 轴朝下。
    // 投影矩阵的 [2][2] 系数，用于估算抗闪烁检测的历史深度容差。
    float projectionDepth = 0.0f;
    float previousProjectionDepth = 0.0f;

    // 工作线程只读 history、分行写 nextHistory，整帧处理完成后交换两个缓冲。
    std::vector<HistoryPixel> history;
    std::vector<HistoryPixel> nextHistory;

    std::vector<glm::u8vec4> output; // 当前帧合成后的 sRGB 像素。
};
