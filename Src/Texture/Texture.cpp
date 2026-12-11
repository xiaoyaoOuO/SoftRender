#include "Texture/Texture.h"
#include "Color/Srgb.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <vector>

#include <stb_image.h>

namespace
{
template<class Fetch>
auto SampleBilinear(int width, int height, const glm::vec2& uv, Fetch fetch)
{
    const glm::vec2 size(width, height);
    const glm::vec2 pixel = glm::clamp(uv * size - 0.5f, glm::vec2(0.0f), size - 1.0f);
    const glm::ivec2 low(pixel);
    const glm::ivec2 high = glm::min(low + 1, glm::ivec2(width - 1, height - 1));
    const glm::vec2 t = pixel - glm::vec2(low);
    const std::size_t top = static_cast<std::size_t>(low.y) * width;
    const std::size_t bottom = static_cast<std::size_t>(high.y) * width;
    return glm::mix(glm::mix(fetch(top + low.x), fetch(top + high.x), t.x),
                    glm::mix(fetch(bottom + low.x), fetch(bottom + high.x), t.x), t.y);
}

// 解码失败时把 stbi 的原因写进调用方的 error（error 可以为空）。
void WriteLoadError(std::string* error, const char* fallback)
{
    if (error == nullptr)
    {
        return;
    }
    const char* reason = stbi_failure_reason();
    *error = (reason != nullptr) ? reason : fallback;
}
} // 命名空间

bool Texture2D::LoadFromFile(const std::filesystem::path& path, std::string* error, Usage usage)
{
    Reset();

    // OBJ 的 UV 已经翻转一次。在当前加载线程禁用 stb 的图像翻转。
    stbi_set_flip_vertically_on_load_thread(0);

    int w = 0;
    int h = 0;
    int channels = 0;
    const bool scalar = usage == Usage::Opacity;
#ifdef _WIN32
    std::FILE* file = _wfopen(path.c_str(), L"rb");
#else
    std::FILE* file = std::fopen(path.c_str(), "rb");
#endif
    if (!file)
    {
        if (error)
        {
            *error = "Could not open image file.";
        }
        return false;
    }
    std::unique_ptr<unsigned char, decltype(&stbi_image_free)> data(
        stbi_load_from_file(file, &w, &h, &channels, scalar ? 1 : 4), stbi_image_free);
    std::fclose(file);
    if (data == nullptr)
    {
        WriteLoadError(error, "Image decoding failed.");
        return false;
    }

    width = w;
    height = h;
    sourcePath = path;

    MipLevel& base = mipLevels.emplace_back();
    base.width = w;
    base.height = h;
    const std::size_t count = static_cast<std::size_t>(w) * h;
    if (!scalar)
    {
        base.pixels.resize(count * 3);
        for (std::size_t i = 0; i < count; ++i)
        {
            std::copy_n(data.get() + 4 * i, 3, base.pixels.data() + 3 * i);
        }
    }
    if (scalar || channels == 2 || channels == 4)
    {
        base.alpha.resize(count);
        const std::size_t stride = scalar ? 1 : 4;
        const std::size_t channel = scalar ? 0 : 3;
        for (std::size_t i = 0; i < count; ++i)
        {
            base.alpha[i] = data.get()[stride * i + channel] * (1.0f / 255.0f);
        }
    }
    data.reset();
    BuildMipChain();
    return true;
}

glm::vec3 Texture2D::FetchLinear(const MipLevel& level, std::size_t index) const
{
    if (!level.linearPixels.empty())
    {
        return level.linearPixels[index];
    }
    const std::uint8_t* rgb = level.pixels.data() + index * 3;
    return glm::vec3(Srgb::Decode(rgb[0]), Srgb::Decode(rgb[1]), Srgb::Decode(rgb[2]));
}

glm::vec3 Texture2D::SampleLinearLevel(int level, const glm::vec2& uv) const
{
    const MipLevel& mip = mipLevels[level];
    return SampleBilinear(mip.width, mip.height, uv, [&](std::size_t i) { return FetchLinear(mip, i); });
}

float Texture2D::SampleAlphaLevel(int level, const glm::vec2& uv) const
{
    const MipLevel& mip = mipLevels[level];
    return SampleBilinear(mip.width, mip.height, uv, [&](std::size_t i) { return mip.alpha[i]; });
}

glm::vec3 Texture2D::SampleLinear(const glm::vec2& uv, float lod) const
{
    if (!HasColor())
    {
        return glm::vec3(1.0f, 0.0f, 1.0f);
    }
    const int lastLevel = static_cast<int>(mipLevels.size()) - 1;
    const float clampedLod = std::clamp(lod, 0.0f, static_cast<float>(lastLevel));
    const int level = static_cast<int>(clampedLod);
    const float fraction = clampedLod - level;
    const glm::vec3 base = SampleLinearLevel(level, uv);
    return fraction > 0.0f ? glm::mix(base, SampleLinearLevel(level + 1, uv), fraction) : base;
}

float Texture2D::SampleAlpha(const glm::vec2& uv, float lod) const
{
    if (!HasAlpha())
    {
        return 1.0f;
    }
    const float clampedLod = std::clamp(lod, 0.0f, static_cast<float>(GetMipLevelCount() - 1));
    const int level = static_cast<int>(clampedLod);
    const float fraction = clampedLod - level;
    const float base = SampleAlphaLevel(level, uv);
    return fraction > 0.0f ? glm::mix(base, SampleAlphaLevel(level + 1, uv), fraction) : base;
}

float Texture2D::ComputeLod(const glm::vec2& uvDx, const glm::vec2& uvDy) const
{
    const glm::vec2 size(width, height);
    const float texelsPerPixel = std::max(glm::length(uvDx * size), glm::length(uvDy * size));
    return texelsPerPixel > 1.0f ? std::log2(texelsPerPixel) : 0.0f;
}

void Texture2D::BuildMipChain()
{
    const bool hasColor = HasColor();
    const bool hasAlpha = HasAlpha();
    while (mipLevels.back().width > 1 || mipLevels.back().height > 1)
    {
        const MipLevel& source = mipLevels.back();

        MipLevel next;
        next.width = std::max(1, source.width / 2);
        next.height = std::max(1, source.height / 2);
        const std::size_t count = static_cast<std::size_t>(next.width) * next.height;
        if (hasColor)
        {
            next.linearPixels.resize(count);
        }
        if (hasAlpha)
        {
            next.alpha.resize(count);
        }
        const auto sourceIndex = [&source](int x, int y) {
            return static_cast<std::size_t>(y) * source.width + x;
        };

        for (int y = 0; y < next.height; ++y)
        {
            for (int x = 0; x < next.width; ++x)
            {
                const std::size_t index = static_cast<std::size_t>(y) * next.width + x;
                if (hasColor)
                {
                    const int sx0 = std::min(x * 2, source.width - 1);
                    const int sx1 = std::min(x * 2 + 1, source.width - 1);
                    const int sy0 = std::min(y * 2, source.height - 1);
                    const int sy1 = std::min(y * 2 + 1, source.height - 1);
                    next.linearPixels[index] =
                        (FetchLinear(source, sourceIndex(sx0, sy0)) + FetchLinear(source, sourceIndex(sx1, sy0)) +
                         FetchLinear(source, sourceIndex(sx0, sy1)) + FetchLinear(source, sourceIndex(sx1, sy1))) * 0.25f;
                }
                if (hasAlpha)
                {
                    // 用源纹素的覆盖面积加权，奇数尺寸也能保留最外列/行的 alpha。
                    const double left = static_cast<double>(x) * source.width / next.width;
                    const double right = static_cast<double>(x + 1) * source.width / next.width;
                    const double top = static_cast<double>(y) * source.height / next.height;
                    const double bottom = static_cast<double>(y + 1) * source.height / next.height;
                    float sum = 0.0f;
                    for (int sy = static_cast<int>(top); sy < std::ceil(bottom); ++sy)
                    {
                        const double weightY = std::min(bottom, sy + 1.0) - std::max(top, double(sy));
                        for (int sx = static_cast<int>(left); sx < std::ceil(right); ++sx)
                        {
                            const double weightX = std::min(right, sx + 1.0) - std::max(left, double(sx));
                            sum += source.alpha[sourceIndex(sx, sy)] * static_cast<float>(weightX * weightY);
                        }
                    }
                    next.alpha[index] = sum / static_cast<float>((right - left) * (bottom - top));
                }
            }
        }
        mipLevels.push_back(std::move(next));
    }
}

void Texture2D::Reset()
{
    width = 0;
    height = 0;
    sourcePath.clear();
    mipLevels.clear();
    mipLevels.shrink_to_fit(); // 释放上一次解码占用的内存（失败后不应继续持有旧像素）
}
