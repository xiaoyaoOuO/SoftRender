#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include "Utility/RenderCommon.h"

#include <glm/glm.hpp>

enum class IblMode;

class Environment
{
public:
    // 天空和选定的 IBL 分量独立加载，warnings 记录失败的资源。没有可用资源时返回 nullptr。
    static std::unique_ptr<const Environment> Load(const std::filesystem::path& directory, IblMode mode,
                                                   std::string& warnings);
    // 资产扫描只检查目录布局，实际图像校验由 Load 完成。
    static bool HasSkyFaces(const std::filesystem::path& directory);
    // 是否已成功加载完整的天空立方体贴图。
    bool HasSky() const { return skySize != 0; }
    // 是否已加载漫反射或镜面反射 IBL 数据。
    bool HasDiffuseIbl() const { return diffuse.size != 0; }
    bool HasSpecularIbl() const { return !brdf.empty(); }
    bool HasIbl() const { return HasDiffuseIbl() || HasSpecularIbl(); }

    struct CubeLevel
    {
        // size 为单面的有效边长。面内按行存储，四周各留一个 texel 的边框。
        int size = 0;
        std::vector<glm::vec3> texels;
    };

    std::uint64_t Revision() const { return revision; }
    int SkySize() const { return skySize; }
    const auto& SkyPixels() const { return sky; }
    const auto& Diffuse() const { return diffuse; }
    const auto& Specular() const { return specular; }
    const auto& Brdf() const { return brdf; }

private:
    struct ImageDeleter
    {
        // 释放 stb_image 解码得到的像素缓冲区。
        void operator()(void* pixels) const;
    };
    using SkyFaces = std::array<std::unique_ptr<std::uint8_t[], ImageDeleter>, RenderCommon::Environment::FaceCount>;

    using PngPixels = std::unique_ptr<std::uint16_t[], ImageDeleter>;

    struct FaceCoord
    {
        int face;
        glm::vec2 uv;
    };

    // 仅由 Load 创建空环境，再按需加载资源。
    Environment() = default;

    // 将资源路径和失败原因追加到 warnings，并返回 false。
    static bool Warn(std::string& warnings, const std::filesystem::path& path, const char* reason);
    // 读取并检查图像文件的字节数据，失败时追加警告。
    static bool ReadImageBytes(const std::filesystem::path& path, std::vector<std::uint8_t>& bytes,
                               std::string& warnings);
    // 校验尺寸和通道后将 PNG 解码为 16 位 RGB，并可选读取烘焙标识。
    static PngPixels ReadPng(const std::filesystem::path& path, int width, int height, std::string& warnings,
                             std::string* bakeKey = nullptr);
    // 加载尺寸一致的六张天空 JPEG；全部成功后提交到对象。
    bool ReadSky(const std::filesystem::path& directory, std::string& warnings);
    // 加载 BRDF 查找表和所有镜面预过滤层，并检查烘焙标识的一致性。
    void ReadSpecular(const std::filesystem::path& directory, std::string cubeKey, std::string& warnings);

    // 将 3×2 PNG 图集解包为线性 RGB 立方体贴图，并预填跨面边框。
    static bool ReadCube(const std::filesystem::path& path, CubeLevel& level, int size,
                         std::string& bakeKey, std::string& warnings);

    // 将空间方向投影到立方体面及其 [0, 1] UV 坐标。
    static FaceCoord Project(const glm::vec3& direction);
    // 计算按面和行连续存储的立方体纹素索引。
    static std::size_t CubeIndex(int stride, int face, int x, int y);
    // 读取天空 JPEG 的一个 RGB8 纹素，返回未归一化的通道值。
    static glm::vec3 FetchTexel(const SkyFaces& faces, int size, int face, int x, int y);
    // 读取无边框线性 RGB 立方体数据中的一个纹素。
    static glm::vec3 FetchTexel(const std::vector<glm::vec3>& texels, int size, int face, int x, int y);

    // 将越界纹素投影到邻面并读取对应纹素。
    template<class Source>
    static glm::vec3 SampleNeighbor(const Source& source, int size, int face, int x, int y);
    // 读取面内或邻面纹素；角点取相邻三个面的平均值。
    template<class Source>
    static glm::vec3 SampleEdge(const Source& source, int size, int face, int x, int y);

    std::uint64_t revision = 0;
    int skySize = 0;
    std::vector<std::uint32_t> sky; // RGB 各占 10 位，存储字节值的三倍，保留角点三面平均。
    CubeLevel diffuse;
    std::array<CubeLevel, RenderCommon::Environment::SpecularLevels> specular;
    std::vector<glm::vec2> brdf;
};
