#include "Color/Srgb.h"
#include "Utility/RenderCommon.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
using RenderCommon::Srgb::EncodeSteps;

float DecodeChannel(float value)
{
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

const auto LinearFromByte = []
{
    std::array<float, 256> values{};
    for (std::size_t i = 0; i < values.size(); ++i)
    {
        values[i] = DecodeChannel(static_cast<float>(i) / 255.0f);
    }
    return values;
}();

const auto EncodeThresholds = []
{
    std::array<float, 256> values{};
    for (std::size_t i = 0; i < 255; ++i)
    {
        values[i] = DecodeChannel((static_cast<float>(i) + 0.5f) / 255.0f);
    }
    values[255] = 2.0f;
    return values;
}();
const auto EncodeBins = []
{
    std::array<std::uint8_t, EncodeSteps + 1> values{};
    std::uint8_t code = 0;
    for (int i = 0; i <= EncodeSteps; ++i)
    {
        const float linear = static_cast<float>(i) / EncodeSteps;
        while (linear >= EncodeThresholds[code])
        {
            ++code;
        }
        values[i] = code;
    }
    return values;
}();

std::uint8_t EncodeChannel(float linear)
{
    linear = std::min(std::max(0.0f, linear), 1.0f);
    const auto code = EncodeBins[static_cast<int>(linear * EncodeSteps)];
    // Each bin spans less than one sRGB8 code step.
    return code + (linear >= EncodeThresholds[code]);
}
}

float Srgb::Decode(std::uint8_t channel)
{
    return LinearFromByte[channel];
}

glm::vec3 Srgb::Decode(const glm::vec3& color)
{
    const glm::vec3 code = glm::clamp(color, 0.0f, 1.0f) * 255.0f;
    const glm::ivec3 low(code);
    const glm::ivec3 high = glm::min(low + 1, glm::ivec3(255));
    return glm::mix(glm::vec3(LinearFromByte[low.x], LinearFromByte[low.y], LinearFromByte[low.z]),
                    glm::vec3(LinearFromByte[high.x], LinearFromByte[high.y], LinearFromByte[high.z]),
                    code - glm::vec3(low));
}

glm::u8vec4 Srgb::EncodePixel(const glm::vec3& linear)
{
    return glm::u8vec4(EncodeChannel(linear.r), EncodeChannel(linear.g), EncodeChannel(linear.b), 255);
}
