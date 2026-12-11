#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <glm/glm.hpp>

// 2D 贴图资源：sRGB 颜色可带线性 alpha，也可只存线性遮罩。第 0 行是图像顶部行。
// uv 约定：v = 0 指向图像顶部行。OBJ / OpenGL 的 vt 以图像底部为原点，
// 这个翻转由 ObjLoader 在加载模型时统一做一次（这里不再翻转，避免翻两次）。
//
// 过滤：解码后预生成完整 mip 链（每级 2x2 box 下采样），采样时支持三线性：
// LOD 由光栅化阶段按屏幕空间 UV 导数算出，避免贴图缩小时闪烁/摩尔纹。
class Texture2D
{
public:
    enum class Usage { Color, Opacity };

    Texture2D() = default;

    // 从磁盘解码一张图片（PNG / JPG / TGA / BMP 等 stb_image 支持的格式）。
    bool LoadFromFile(const std::filesystem::path& path, std::string* error = nullptr,
                      Usage usage = Usage::Color);

    bool IsValid() const { return width > 0 && height > 0 && !mipLevels.empty(); }
    bool HasColor() const { return IsValid() && !mipLevels.front().pixels.empty(); }
    bool HasAlpha() const { return IsValid() && !mipLevels.front().alpha.empty(); }
    int GetWidth() const { return width; }
    int GetHeight() const { return height; }
    // mip 链级数（含 level 0），至少为 1。
    int GetMipLevelCount() const { return static_cast<int>(mipLevels.size()); }
    // 解码来源路径（只用于日志 / 调试）。
    const std::filesystem::path& GetSourcePath() const { return sourcePath; }

    // 三线性采样：uv.x = 0/1 对应左右边缘，uv.y = 0 对应图像顶部行、uv.y = 1 对应底部行；
    // lod = 0 表示全分辨率（放大），越大越模糊；内部会 clamp 到 [0, mipLevelCount - 1]。
    glm::vec3 SampleLinear(const glm::vec2& uv, float lod = 0.0f) const;  //解码RGB8 -> 线性空间
    float SampleAlpha(const glm::vec2& uv, float lod = 0.0f) const;
    float ComputeLod(const glm::vec2& uvDx, const glm::vec2& uvDy) const;


private:
    // 一级 mip：level 0 为原图，之后每级宽高约减半（最小 1）。
    struct MipLevel
    {
        int width = 0;
        int height = 0;
        std::vector<std::uint8_t> pixels; // RGB8，长度 = width * height * 3
        std::vector<glm::vec3> linearPixels;
        std::vector<float> alpha;
    };

    // 把坐标 clamp 到边界后读取某一级的一个纹素，返回 [0, 1]。
    glm::vec3 FetchLinear(const MipLevel& level, std::size_t index) const;
    glm::vec3 SampleLinearLevel(int level, const glm::vec2& uv) const;
    float SampleAlphaLevel(int level, const glm::vec2& uv) const;

    // 由 level 0 逐级 box 下采样生成完整 mip 链。
    void BuildMipChain();

    void Reset();

    int width = 0;
    int height = 0;
    std::filesystem::path sourcePath;
    std::vector<MipLevel> mipLevels; // mipLevels[0] 即原图
};
