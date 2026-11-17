#include "Texture/Texture.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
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

bool Texture2D::LoadFromFile(const std::string& path, std::string* error)
{
    Reset();

    // 显式关闭 stb 的全局垂直翻转：方向只由 ObjLoader 在加载模型时统一翻一次
    // （v = 1 - v），这里再翻就会上下颠倒。该开关是全局状态，所以每次加载前都
    // 重新置 0，避免被别处的调用悄悄改掉。
    stbi_set_flip_vertically_on_load(0);

    int w = 0;
    int h = 0;
    int channels = 0;
    // desired_channels = 3：统一解码成 RGB8，alpha 直接丢弃。
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &channels, 3);
    if (data == nullptr)
    {
        WriteLoadError(error, "stbi_load failed");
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

glm::vec3 Texture2D::Fetch(const MipLevel& level, int x, int y) const
{
    // clamp 寻址：uv 越界时退化为边界纹素（本资产 UV 全在 [0,1]，不需要 repeat）。
    x = std::clamp(x, 0, level.width - 1);
    y = std::clamp(y, 0, level.height - 1);
    const std::size_t index =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(level.width) +
         static_cast<std::size_t>(x)) * 3u;
    return glm::vec3(level.pixels[index + 0], level.pixels[index + 1], level.pixels[index + 2]) / 255.0f;
}

glm::vec3 Texture2D::SampleLevel(int level, const glm::vec2& uv) const
{
    if (!IsValid())
    {
        return glm::vec3(1.0f, 0.0f, 1.0f); // 无效贴图 → 洋红，便于一眼看出“贴图没加载上”
    }

    level = std::clamp(level, 0, static_cast<int>(mipLevels.size()) - 1);
    const MipLevel& mip = mipLevels[static_cast<std::size_t>(level)];

    // uv 约定：v = 0 指向图像顶部行（方向已在 ObjLoader 统一处理，这里不再翻转）。
    const float u = glm::clamp(uv.x, 0.0f, 1.0f);
    const float v = glm::clamp(uv.y, 0.0f, 1.0f);

    // 半纹素偏移：纹素中心在 (i + 0.5) / size，保证 u=0/v=0 落在第一个纹素中心。
    const float x = u * static_cast<float>(mip.width) - 0.5f;
    const float y = v * static_cast<float>(mip.height) - 0.5f;

    const int x0 = static_cast<int>(std::floor(x));
    const int y0 = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(x0);
    const float fy = y - static_cast<float>(y0);

    // 内点快速路径：绝大多数字节都落在纹理内部，省掉四次 clamp 与边界检查。
    if (x0 >= 0 && y0 >= 0 && x0 + 1 < mip.width && y0 + 1 < mip.height)
    {
        const std::size_t rowStride = static_cast<std::size_t>(mip.width) * 3u;
        const std::uint8_t* row0 =
            mip.pixels.data() + static_cast<std::size_t>(y0) * rowStride + static_cast<std::size_t>(x0) * 3u;
        const std::uint8_t* row1 = row0 + rowStride;
        const glm::vec3 c00(row0[0], row0[1], row0[2]);
        const glm::vec3 c10(row0[3], row0[4], row0[5]);
        const glm::vec3 c01(row1[0], row1[1], row1[2]);
        const glm::vec3 c11(row1[3], row1[4], row1[5]);
        return glm::mix(glm::mix(c00, c10, fx), glm::mix(c01, c11, fx), fy) / 255.0f;
    }

    // 边界像素：走带 clamp 的慢路径（边界纹素重复）。
    const glm::vec3 c00 = Fetch(mip, x0, y0);
    const glm::vec3 c10 = Fetch(mip, x0 + 1, y0);
    const glm::vec3 c01 = Fetch(mip, x0, y0 + 1);
    const glm::vec3 c11 = Fetch(mip, x0 + 1, y0 + 1);

    return glm::mix(glm::mix(c00, c10, fx), glm::mix(c01, c11, fx), fy);
}

glm::vec3 Texture2D::Sample(const glm::vec2& uv, float lod) const
{
    if (!IsValid())
    {
        return glm::vec3(1.0f, 0.0f, 1.0f);
    }

    const int lastLevel = static_cast<int>(mipLevels.size()) - 1;
    // 放大（lod < 0）用 level 0；超出 mip 链尾部用最模糊的一级（1x1）。
    const float clampedLod = std::clamp(lod, 0.0f, static_cast<float>(lastLevel));
    const int level0 = static_cast<int>(std::floor(clampedLod));
    const float frac = clampedLod - static_cast<float>(level0);

    const glm::vec3 color0 = SampleLevel(level0, uv);
    if (frac <= 0.0f || level0 >= lastLevel)
    {
        return color0;
    }
    // 三线性：在相邻两级 mip 的双线性结果之间按 lod 的小数部分线性插值。
    const glm::vec3 color1 = SampleLevel(level0 + 1, uv);
    return glm::mix(color0, color1, frac);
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
            }
        }
        mipLevels.push_back(std::move(next));
    }
}

std::size_t Texture2D::GetByteSize() const
{
    std::size_t total = 0;
    for (const MipLevel& level : mipLevels)
    {
        total += level.pixels.size();
    }
    return total;
}

void Texture2D::Reset()
{
    width = 0;
    height = 0;
    sourcePath.clear();
    mipLevels.clear();
    mipLevels.shrink_to_fit(); // 释放上一次解码占用的内存（失败后不应继续持有旧像素）
}
