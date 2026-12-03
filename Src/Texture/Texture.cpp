#include "Texture/Texture.h"
#include "Color/Srgb.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <vector>

#include <stb_image.h>

namespace
{
// 把 stbi 的解码缓冲区拷贝进 level 0，并释放 stbi 的缓冲区。
// 调用方保证 data 非空、width/height 为正；stbi 的 desired_channels = 3 保证
// 每个像素正好 3 字节。
void StoreDecodedPixels(unsigned char* data, int width, int height, std::vector<std::uint8_t>& pixels)
{
    const std::size_t byteCount =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3u;
    pixels.assign(data, data + byteCount);
    stbi_image_free(data);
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

bool Texture2D::LoadFromFile(const std::filesystem::path& path, std::string* error)
{
    Reset();

    // OBJ 的 UV 已经翻转一次。在当前加载线程禁用 stb 的图像翻转。
    stbi_set_flip_vertically_on_load_thread(0);

    int w = 0;
    int h = 0;
    int channels = 0;
    // desired_channels = 3：统一解码成 RGB8，alpha 直接丢弃。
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
    unsigned char* data = stbi_load_from_file(file, &w, &h, &channels, 3);
    std::fclose(file);
    if (data == nullptr)
    {
        WriteLoadError(error, "Image decoding failed.");
        return false;
    }

    width = w;
    height = h;
    sourcePath = path;

    mipLevels.clear();
    mipLevels.emplace_back();
    mipLevels.back().width = w;
    mipLevels.back().height = h;
    StoreDecodedPixels(data, w, h, mipLevels.back().pixels);
    BuildMipChain();
    return true;
}

glm::vec3 Texture2D::FetchLinear(const MipLevel& level, int x, int y) const
{
    const std::size_t index = static_cast<std::size_t>(y) * level.width + x;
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
    const glm::vec2 size(mip.width, mip.height);
    const glm::vec2 pixel = glm::clamp(uv * size - 0.5f, glm::vec2(0.0f), size - 1.0f);
    const glm::ivec2 low(pixel);
    const glm::ivec2 high = glm::min(low + 1, glm::ivec2(mip.width - 1, mip.height - 1));
    const glm::vec2 t = pixel - glm::vec2(low);
    return glm::mix(glm::mix(FetchLinear(mip, low.x, low.y), FetchLinear(mip, high.x, low.y), t.x),
                    glm::mix(FetchLinear(mip, low.x, high.y), FetchLinear(mip, high.x, high.y), t.x), t.y);
}

glm::vec3 Texture2D::SampleLinear(const glm::vec2& uv, float lod) const
{
    if (!IsValid())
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

void Texture2D::BuildMipChain()
{
    mipLevels.resize(1); // 只保留 level 0（调用方已填好）
    while (mipLevels.back().width > 1 || mipLevels.back().height > 1)
    {
        const MipLevel& source = mipLevels.back();

        MipLevel next;
        next.width = std::max(1, source.width / 2);
        next.height = std::max(1, source.height / 2);
        next.pixels.assign(static_cast<std::size_t>(next.width) * static_cast<std::size_t>(next.height) * 3u, 0);
        next.linearPixels.resize(static_cast<std::size_t>(next.width) * next.height);

        for (int y = 0; y < next.height; ++y)
        {
            for (int x = 0; x < next.width; ++x)
            {
                // 2x2 box 下采样；源宽高为奇数时按边界 clamp 重复最后一列/行，
                // 这样 1x1 / 奇数尺寸也能收敛。
                const int sx0 = std::min(x * 2, source.width - 1);
                const int sx1 = std::min(x * 2 + 1, source.width - 1);
                const int sy0 = std::min(y * 2, source.height - 1);
                const int sy1 = std::min(y * 2 + 1, source.height - 1);

                const auto texel = [&source](int sx, int sy, int channel) -> std::uint32_t
                {
                    const std::size_t index =
                        (static_cast<std::size_t>(sy) * static_cast<std::size_t>(source.width) +
                         static_cast<std::size_t>(sx)) * 3u + static_cast<std::size_t>(channel);
                    return source.pixels[index];
                };

                const std::size_t destinationIndex =
                    (static_cast<std::size_t>(y) * static_cast<std::size_t>(next.width) +
                     static_cast<std::size_t>(x)) * 3u;
                for (int channel = 0; channel < 3; ++channel)
                {
                    const std::uint32_t sum = texel(sx0, sy0, channel) + texel(sx1, sy0, channel) +
                                              texel(sx0, sy1, channel) + texel(sx1, sy1, channel);
                    // +2 做四舍五入，避免整体偏暗。
                    next.pixels[destinationIndex + static_cast<std::size_t>(channel)] =
                        static_cast<std::uint8_t>((sum + 2u) / 4u);
                }
                next.linearPixels[destinationIndex / 3] =
                    (FetchLinear(source, sx0, sy0) + FetchLinear(source, sx1, sy0) +
                     FetchLinear(source, sx0, sy1) + FetchLinear(source, sx1, sy1)) * 0.25f;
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
