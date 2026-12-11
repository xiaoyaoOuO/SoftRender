#include "Shader/TemporalAA.h"

#include "Color/Srgb.h"
#include "Utility/PthreadPool.h"
#include "Utility/RenderCommon.h"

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
    hasHistory = false;
}

glm::vec4 TemporalAA::SampleHistory(glm::vec2 position, std::uint32_t surface) const
{
    // 整数坐标对应像素中心，画面边界在最外侧像素中心之外半个像素。
    const glm::vec2 lastPixel(width - 1, height - 1);
    if (!(position.x >= -0.5f && position.y >= -0.5f &&
          position.x <= lastPixel.x + 0.5f && position.y <= lastPixel.y + 0.5f))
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

    glm::vec4 result(0.0f);
    for (int y = 0; y < 2; ++y)
    {
        const std::size_t row = static_cast<std::size_t>(rows[y]) * width;
        for (int x = 0; x < 2; ++x)
        {
            const HistoryPixel& tap = history[row + columns[x]];
            if (tap.surface == surface && !tap.blendAffected)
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
    constexpr float baseHistoryWeight = 0.9f;
    // 光栅投影把图像移了 jitter 像素，重建时在输出网格的 x + jitter 处取样。
    const glm::vec3 offsets(-1.0f, 0.0f, 1.0f);
    const glm::vec3 weightsX = glm::max(1.0f - glm::abs(offsets - jitter.x), glm::vec3(0.0f));
    const glm::vec3 weightsY = glm::max(1.0f - glm::abs(offsets - jitter.y), glm::vec3(0.0f));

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
                const std::uint32_t receiver = frame.surface[index];
                std::uint32_t surface = receiver;

                // 轮廓像素借 3×3 邻域中最近的表面估算前景运动。
                for (int scanY = top; scanY <= bottom; ++scanY)
                {
                    const std::size_t row = static_cast<std::size_t>(scanY) * width;
                    for (int scanX = left; scanX <= right; ++scanX)
                    {
                        const std::size_t neighbor = row + scanX;
                        const std::uint32_t neighborSurface = frame.surface[neighbor];
                        if (frame.depth[neighbor] < depth)
                        {
                            depth = frame.depth[neighbor];
                            surface = neighborSurface;
                            guide = {scanX, scanY};
                        }
                    }
                }

                bool blendAffected = false;
                if (!frame.blendCoverage.empty())
                {
                    for (int scanY = top; scanY <= bottom && !blendAffected; ++scanY)
                    {
                        const std::size_t row = static_cast<std::size_t>(scanY) * width;
                        const auto first = frame.blendCoverage.begin() + row + left;
                        blendAffected = std::any_of(first, first + (right - left + 1),
                            [](std::uint8_t coverage) { return coverage != 0; });
                    }
                }

                HistoryPixel& next = nextHistory[index];
                next.surface = surface;
                next.depth = depth;
                next.lumaDelta = 0;
                next.flicker = 0;
                next.blendAffected = blendAffected;
                if (surface == 0 && !blendAffected)
                {
                    // 天空盒使用无抖动投影，远离几何轮廓时直接保留当前颜色。
                    next.color = DecodePixel(current);
                    next.inputLuma = 0;
                    output[index] = current;
                    continue;
                }
                next.inputLuma = static_cast<std::uint8_t>(RenderCommon::Luminance(glm::vec3(current)) + 0.5f);

                glm::vec4 previous(0.0f);
                float previousDepth = 0.0f;
                float motionLength = 0.0f;
                if (HasHistory() && !blendAffected)
                {
                    const glm::vec2 ndc = (glm::vec2(guide) + 0.5f - halfSize) * pixelToNdc;
                    const glm::vec4 previousClip = frame.currentToPreviousClip[surface - 1] *
                        glm::vec4(ndc, depth, 1.0f);
                    if (previousClip.w > 0.0f)
                    {
                        const glm::vec3 previousNdc = glm::vec3(previousClip) / previousClip.w;
                        // 用去掉投影抖动后的运动，从固定网格中查找历史。
                        const glm::vec2 motion = (glm::vec2(previousNdc) - ndc) / pixelToNdc + jitter;
                        previous = SampleHistory(glm::vec2(x, y) + motion, surface);
                        previousDepth = previousNdc.z;
                        motionLength = glm::length(motion);
                    }
                }

                // 同一次邻域读取同时重建当前颜色和计算历史裁剪所用的统计量。
                glm::vec3 reconstructed(0.0f);
                float reconstructionWeight = 0.0f;
                glm::vec3 sum(0.0f);
                glm::vec3 squaredSum(0.0f);
                // 轮廓可以借用前景运动，但阴影可见度必须属于中心像素的接收面。
                const bool trackShadow = receiver == surface && !frame.shadowChanges.empty();
                float shadowChangeSum = 0.0f;
                for (int scanY = top; scanY <= bottom; ++scanY)
                {
                    const std::size_t row = static_cast<std::size_t>(scanY) * width;
                    const float rowWeight = weightsY[scanY - y + 1];
                    for (int scanX = left; scanX <= right; ++scanX)
                    {
                        const std::size_t neighbor = row + scanX;
                        const glm::vec3 sample = DecodePixel(frame.color[neighbor]);
                        const float weight = rowWeight * weightsX[scanX - x + 1];
                        reconstructed += sample * weight;
                        reconstructionWeight += weight;
                        sum += sample;
                        squaredSum += sample * sample;
                        if (trackShadow && frame.surface[neighbor] == receiver)
                        {
                            shadowChangeSum += frame.shadowChanges[neighbor] * weight;
                        }
                    }
                }

                // 运动时收窄空间滤波，避免在历史重新跟上之前抹去细节。
                constexpr float staticMotionLimit = 0.2f;
                const float stability = 1.0f - std::min(1.0f, motionLength / staticMotionLimit);
                constexpr float reconstructionBlend = 0.65f;
                next.color = glm::mix(DecodePixel(current), reconstructed / reconstructionWeight,
                                      reconstructionBlend * stability);

                if (previous.w > 0.0f)
                {
                    float shadowChange = 0.0f;
                    if (trackShadow)
                    {
                        const float change = std::max(static_cast<float>(frame.shadowChanges[index]),
                                                      shadowChangeSum / reconstructionWeight) * (1.0f / 255.0f);
                        // 接近单个 PCF tap 的变化逐步降低权重，显著遮挡变化直接拒绝历史。
                        shadowChange = glm::smoothstep(0.0625f, 0.25f, change);
                    }
                    const HistoryPixel& last = history[index];
                    const float depthTolerance = 0.02f * std::abs(previousDepth + previousProjectionDepth) + 2e-6f;
                    // 亚像素抖动可改变覆盖，但真实运动或深度变化应清空亮度趋势。
                    if (shadowChange == 0.0f && stability > 0.0f && previous.w >= 0.75f && last.surface == surface &&
                        !last.blendAffected &&
                        std::abs(last.depth - previousDepth) <= depthTolerance)
                    {
                        const int delta = static_cast<int>(next.inputLuma) - last.inputLuma;
                        constexpr int minimumChange = 5;
                        const bool significant = std::abs(delta) >= minimumChange;
                        next.lumaDelta = significant ? static_cast<std::int16_t>(delta) : last.lumaDelta;
                        const bool reversal = significant && delta * last.lumaDelta < 0;
                        next.flicker = static_cast<std::uint8_t>(
                            std::clamp(last.flicker + (reversal ? 3 : -1), 0, 8));
                    }

                    // 多次亮暗反转后才逐步放松裁剪，单次亮度变化仍按原范围处理。
                    const float protection = std::max(0.0f, (next.flicker - 3) / 5.0f) * stability;
                    const float inverseCount = 1.0f / ((right - left + 1) * (bottom - top + 1));
                    const glm::vec3 mean = sum * inverseCount;
                    const glm::vec3 variance =
                        glm::max(squaredSum * inverseCount - mean * mean, glm::vec3(0.0f));
                    const glm::vec3 extent = glm::sqrt(variance);
                    const glm::vec3 historyColor = glm::vec3(previous) / previous.w;
                    // 亮度变化显著时，历史颜色可能与当前颜色差异过大，裁剪到邻域范围内。
                    const glm::vec3 clipped = glm::clamp(historyColor, mean - extent, mean + extent);
                    const glm::vec3 previousColor = glm::mix(clipped, historyColor, protection);
                    const float motionWeight = 1.0f - std::min(motionLength / 2.0f, 1.0f);
                    const float weight = glm::mix(baseHistoryWeight, 0.96f, protection) *
                        motionWeight * previous.w * (1.0f - shadowChange);
                    next.color = glm::mix(next.color, previousColor, weight);
                }
                output[index] = Srgb::EncodePixel(next.color);
            }
        }
    };

    workers.RunRanges(height, 16, process);

    history.swap(nextHistory);
    previousProjectionDepth = projectionDepth;
    hasHistory = true;
    sampleIndex = (sampleIndex + 1) % SampleCount;
    return output;
}
