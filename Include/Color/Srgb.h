#pragma once

#include <array>
#include <cstdint>
#include "Utility/RenderCommon.h"

namespace Srgb
{
// 解码表也用于载入时的 mip 构建，避免 CPU 和着色器在半码边界取整不一致。
struct Tables
{
    std::array<float, 256> linear;
    std::array<float, 256> thresholds;
    std::array<std::uint32_t, RenderCommon::Srgb::EncodeSteps + 1> bins;
};

extern const Tables tables;
inline float Decode(std::uint8_t channel) { return tables.linear[channel]; }
}
