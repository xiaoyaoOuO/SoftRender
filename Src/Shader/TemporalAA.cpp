#include "Shader/TemporalAA.h"

#include "Color/Srgb.h"
#include "Utility/PthreadPool.h"

#include <algorithm>
#include <cmath>

namespace
{
// 将 index 的 base 进制数位反序写到小数点后，生成均匀覆盖 [0, 1) 的采样序列。
float Halton(int index, int base)
{
    float value = 0.0f;
    for (float place = 1.0f / base; index > 0; index /= base, place /= base)
    {
        value += static_cast<float>(index % base) * place;
    }
    return value;
}

glm::vec3 DecodePixel(const glm::u8vec4& pixel)
{
    return {Srgb::Decode(pixel.r), Srgb::Decode(pixel.g), Srgb::Decode(pixel.b)};
}
}

glm::mat4 TemporalAA::BeginFrame(const glm::mat4& projection, int newWidth, int newHeight)
{
    if (width != newWidth || height != newHeight)
    {
        width = newWidth;
        height = newHeight;
        const std::size_t pixelCount = static_cast<std::size_t>(width) * height;
        history.resize(pixelCount);
        nextHistory.resize(pixelCount);
        stationarySum.resize(pixelCount);
        output.resize(pixelCount);
        Reset();
    }

    // 横纵轴分别使用基数 2 和 3，再把样本移到像素中心两侧。
    jitter = glm::vec2(Halton(sampleIndex + 1, 2), Halton(sampleIndex + 1, 3)) - 0.5f;
    projectionDepth = projection[2][2];
    const glm::vec2 ndcOffset = jitter * glm::vec2(2.0f / width, -2.0f / height);
    glm::mat4 jittered = projection;
    // 将偏移乘以 clip.w，透视除法后所有深度上的顶点都移动相同的像素距离。
    for (int column = 0; column < 4; ++column)
    {
        jittered[column].x += ndcOffset.x * projection[column].w;
        jittered[column].y += ndcOffset.y * projection[column].w;
    }
    return jittered;
}

void TemporalAA::Reset()
{
    sampleIndex = 0;
    accumulatedFrames = 0;
    stationarySamples = 0;
    hasStableOutput = false;
}

glm::vec4 TemporalAA::SampleHistory(glm::vec2 position, float depth, std::uint32_t surface) const
{
    // 整数坐标对应像素中心，画面边界在最外侧像素中心之外半个像素。
    const glm::vec2 lastPixel(width - 1, height - 1);
    if (!(position.x >= -0.5f && position.y >= -0.5f &&
          position.x <= lastPixel.x + 0.5f && position.y <= lastPixel.y + 0.5f &&
          depth >= -1.0f && depth <= 1.0f))
    {
        return glm::vec4(0.0f);
    }

    position = glm::clamp(position, glm::vec2(0.0f), lastPixel);
    const glm::ivec2 first(position);
    const glm::ivec2 last = glm::min(first + 1, glm::ivec2(lastPixel));
    const glm::vec2 fraction = position - glm::vec2(first);
    const int columns[] = {first.x, last.x};
    const int rows[] = {first.y, last.y};
    const float weightsX[] = {1.0f - fraction.x, fraction.x};
    const float weightsY[] = {1.0f - fraction.y, fraction.y};
    // 透视投影中 depth + projection[2][2] 与视空间距离的倒数成正比。
    // 允许约 3% 的相对深度误差，另留少量余量给投影和插值的浮点误差。
    const float depthTolerance = 0.03f * std::abs(depth + previousProjectionDepth) + 2e-6f;
    glm::vec4 result(0.0f);
    for (int y = 0; y < 2; ++y)
    {
        const std::size_t row = static_cast<std::size_t>(rows[y]) * width;
        for (int x = 0; x < 2; ++x)
        {
            const HistoryPixel& tap = history[row + columns[x]];
            if (tap.surface == surface && std::abs(tap.depth - depth) <= depthTolerance)
            {
                result += glm::vec4(tap.color, 1.0f) * (weightsX[x] * weightsY[y]);
            }
        }
    }
    return result;
}

const std::vector<glm::u8vec4>& TemporalAA::Resolve(const TemporalFrame& frame, PthreadPool& workers)
{
    const glm::vec2 halfSize = glm::vec2(width, height) * 0.5f;
    const glm::vec2 pixelToNdc(1.0f / halfSize.x, -1.0f / halfSize.y);
    // 运动路径的基础历史权重随历史帧数增长，后续还会按运动和遮挡情况衰减。
    const float historyWeight = static_cast<float>(accumulatedFrames) / (accumulatedFrames + 1);
    // 首个静止周期逐帧显示平均值，之后每收满一轮才发布一次，避免轮廓亮度随相位波动。
    const int sampleCount = stationarySamples + 1;
    const bool completesCycle = sampleCount == SampleCount;
    const bool publishStationary = !hasStableOutput || completesCycle;
    const float sampleWeight = 1.0f / sampleCount;

    std::function<void(std::size_t, std::size_t)> process = [&](std::size_t begin, std::size_t end)
    {
        for (int y = static_cast<int>(begin); y < static_cast<int>(end); ++y)
        {
            const int top = std::max(y - 1, 0);
            const int bottom = std::min(y + 1, height - 1);
            for (int x = 0; x < width; ++x)
            {
                const int left = std::max(x - 1, 0);
                const int right = std::min(x + 1, width - 1);
                const std::size_t index = static_cast<std::size_t>(y) * width + x;
                const glm::u8vec4 current = frame.color[index];
                glm::ivec2 guide(x, y);
                float depth = frame.depth[index];
                std::uint32_t surface = frame.surface[index];

                // guide 是 3×3 邻域里最近的表面所在的像素。轮廓像素借它估算前景运动，
                // 颜色仍取当前像素。静止时也保存这份深度和物体标记，供下一帧开始运动时使用。
                for (int scanY = top; scanY <= bottom; ++scanY)
                {
                    const std::size_t row = static_cast<std::size_t>(scanY) * width;
                    for (int scanX = left; scanX <= right; ++scanX)
                    {
                        const std::size_t neighbor = row + scanX;
                        if (frame.depth[neighbor] < depth)
                        {
                            depth = frame.depth[neighbor];
                            surface = frame.surface[neighbor];
                            guide = {scanX, scanY};
                        }
                    }
                }

                //TODO 当前稳定之后只是简单的取平均，这种方式不对，历史帧的权重应该按时间衰减，越近的帧权重越大。
                HistoryPixel& next = nextHistory[index];
                next.surface = surface;
                next.depth = depth;
                if (frame.stationary)
                {
                    // 固定像素网格上的抖动样本等权累积。覆盖变化本身就是轮廓需要的样本。
                    glm::vec3& sum = stationarySum[index];
                    sum = DecodePixel(current) + (stationarySamples == 0 ? glm::vec3(0.0f) : sum);
                    if (publishStationary)
                    {
                        next.color = sum * sampleWeight;
                        output[index] = Srgb::EncodePixel(next.color);
                    }
                    else
                    {
                        // 下一轮采样期间保留完整周期的输出和颜色历史，供运动恢复时重投影。
                        next.color = history[index].color;
                    }
                    continue;
                }

                output[index] = current;
                if (surface == 0)
                {
                    continue; // 远离几何轮廓的天空盒保持当前帧的采样。
                }

                next.color = DecodePixel(current);
                if (!HasHistory())
                {
                    continue;
                }

                const glm::vec2 ndc = (glm::vec2(guide) + 0.5f - halfSize) * pixelToNdc;
                const glm::vec4 previousClip = frame.currentToPreviousClip[surface - 1] * glm::vec4(ndc, depth, 1.0f);
                if (!(previousClip.w > 0.0f))
                {
                    continue;
                }
                const glm::vec3 previousNdc = glm::vec3(previousClip) / previousClip.w;
                // motion 指向上一帧，单位是像素。补偿当前投影的抖动后，
                // 把 guide 的位移加到当前像素坐标上，从固定网格里的历史采样。
                const glm::vec2 motion = (glm::vec2(previousNdc) - ndc) / pixelToNdc + jitter;
                const glm::vec4 previous = SampleHistory(glm::vec2(x, y) + motion, previousNdc.z, surface);
                if (previous.w <= 0.0f)
                {
                    continue;
                }

                // low 和 high 是当前 3×3 邻域逐通道的颜色上下限，用于限制历史颜色、减少拖影。
                glm::u8vec4 low = current;
                glm::u8vec4 high = current;
                for (int scanY = top; scanY <= bottom; ++scanY)
                {
                    const std::size_t row = static_cast<std::size_t>(scanY) * width;
                    for (int scanX = left; scanX <= right; ++scanX)
                    {
                        low = glm::min(low, frame.color[row + scanX]);
                        high = glm::max(high, frame.color[row + scanX]);
                    }
                }
                // 对有效样本归一化得到历史颜色，缺失的采样权重随后用于降低历史的混合比例。
                const glm::vec3 previousColor = glm::clamp(glm::vec3(previous) / previous.w,
                                                           DecodePixel(low), DecodePixel(high));
                // 减少快速移动表面对历史的依赖，并按有效双线性采样权重衰减。
                const float motionWeight = 1.0f - 0.4f * std::min(glm::length(motion) / 8.0f, 1.0f);
                const float weight = historyWeight * motionWeight * previous.w;
                next.color = glm::mix(next.color, previousColor, weight);
                output[index] = Srgb::EncodePixel(next.color);
            }
        }
    };

    workers.RunRanges(height, 16, process);

    history.swap(nextHistory);
    previousProjectionDepth = projectionDepth;
    // 运动会结束当前静止周期。重新停下后，从新姿态的样本重新累积。
    stationarySamples = frame.stationary && !completesCycle ? sampleCount : 0;
    hasStableOutput = frame.stationary && (hasStableOutput || completesCycle);
    accumulatedFrames = std::min(accumulatedFrames + 1, SampleCount);
    sampleIndex = (sampleIndex + 1) % SampleCount;
    return output;
}
