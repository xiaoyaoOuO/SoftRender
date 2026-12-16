#include "Color/Srgb.h"

#include <cmath>

namespace
{
float DecodeChannel(float value)
{
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}
}

const Srgb::Tables Srgb::tables = []
{
    using RenderCommon::Srgb::EncodeSteps;
    Tables result{};
    for (int i = 0; i < 256; ++i)
    {
        result.linear[i] = DecodeChannel(i / 255.0f);
        result.thresholds[i] = DecodeChannel((i + 0.5f) / 255.0f);
    }
    result.thresholds[255] = 2.0f;
    std::uint32_t code = 0;
    for (int i = 0; i <= EncodeSteps; ++i)
    {
        const float linear = static_cast<float>(i) / EncodeSteps;
        while (linear >= result.thresholds[code])
        {
            ++code;
        }
        result.bins[i] = code;
    }
    return result;
}();
