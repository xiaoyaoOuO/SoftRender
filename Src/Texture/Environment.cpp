#include "Texture/Environment.h"

#include "Light/LightConfig.h"
#include "Utility/PathText.h"
#include "Utility/RenderCommon.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <span>
#include <utility>

#include <stb_image.h>

namespace EnvironmentConfig = RenderCommon::Environment;

namespace
{
using EnvironmentConfig::BakeKeyLength;
using EnvironmentConfig::BakeKeyTag;
using EnvironmentConfig::PngChunkOverhead;

std::string ReadBakeKey(std::span<const std::uint8_t> png)
{
    // The baker puts an optional PNG text tag before the first IDAT chunk.
    for (auto chunk = png.subspan(sizeof(EnvironmentConfig::PngSignature)); chunk.size() >= PngChunkOverhead;)
    {
        const std::uint32_t length = (static_cast<std::uint32_t>(chunk[0]) << 24) |
            (static_cast<std::uint32_t>(chunk[1]) << 16) | (static_cast<std::uint32_t>(chunk[2]) << 8) | chunk[3];
        const auto* type = chunk.data() + 4;
        const auto* payload = type + 4;
        if (length > chunk.size() - PngChunkOverhead || std::memcmp(type, "IDAT", 4) == 0)
        {
            break;
        }
        if (length == sizeof(BakeKeyTag) + BakeKeyLength && std::memcmp(type, "tEXt", 4) == 0 &&
            std::memcmp(payload, BakeKeyTag, sizeof(BakeKeyTag)) == 0)
        {
            return std::string(reinterpret_cast<const char*>(payload + sizeof(BakeKeyTag)), BakeKeyLength);
        }
        chunk = chunk.subspan(PngChunkOverhead + length);
    }
    return {};
}
} // namespace

void Environment::ImageDeleter::operator()(void* pixels) const
{
    stbi_image_free(pixels);
}

std::unique_ptr<const Environment> Environment::Load(const std::filesystem::path& directory, IblMode mode,
                                                      std::string& warnings)
{
    warnings.clear();
    auto result = std::unique_ptr<Environment>(new Environment);
    stbi_set_flip_vertically_on_load_thread(0);
    result->ReadSky(directory, warnings);

    std::string diffuseKey;
    if (mode == IblMode::Full || mode == IblMode::Diffuse)
    {
        ReadCube(directory / "diffuse" / "irradiance.png", result->diffuse,
                 EnvironmentConfig::DiffuseSize, diffuseKey, warnings);
    }
    if (mode == IblMode::Full || mode == IblMode::Specular)
    {
        result->ReadSpecular(directory, std::move(diffuseKey), warnings);
    }
    if (!result->HasSky() && !result->HasIbl())
    {
        return nullptr;
    }
    return result;
}

bool Environment::Warn(std::string& warnings, const std::filesystem::path& path, const char* reason)
{
    warnings += "\n  '" + PathText(path) + "': " + reason;
    return false;
}

bool Environment::ReadImageBytes(const std::filesystem::path& path, std::vector<std::uint8_t>& bytes,
                                 std::string& warnings)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
    {
        return Warn(warnings, path, "could not open image");
    }
    const auto length = file.tellg();
    if (length < 3 || length > EnvironmentConfig::MaxImageBytes)
    {
        return Warn(warnings, path, "invalid image length");
    }
    file.seekg(0);
    bytes.resize(static_cast<std::size_t>(length));
    return file.read(reinterpret_cast<char*>(bytes.data()), bytes.size()) ? true :
        Warn(warnings, path, "could not read image");
}

Environment::PngPixels Environment::ReadPng(const std::filesystem::path& path, int width, int height,
                                            std::string& warnings, std::string* bakeKey)
{
    std::vector<std::uint8_t> png;
    if (!ReadImageBytes(path, png, warnings))
    {
        return {};
    }
    using EnvironmentConfig::PngSignature;
    const int length = static_cast<int>(png.size());
    int w = 0, h = 0, channels = 0;
    if (png.size() < sizeof(PngSignature) || std::memcmp(png.data(), PngSignature, sizeof(PngSignature)) != 0 ||
        !stbi_info_from_memory(png.data(), length, &w, &h, &channels) ||
        w != width || h != height || channels < 3)
    {
        Warn(warnings, path, "invalid IBL PNG format or dimensions");
        return {};
    }
    // stbi preserves 16-bit channels and scales 8-bit input to the same range.
    PngPixels pixels(stbi_load_16_from_memory(png.data(), length, &w, &h, &channels, 3));
    if (!pixels)
    {
        Warn(warnings, path, "could not decode IBL PNG");
        return {};
    }
    if (bakeKey)
    {
        *bakeKey = ReadBakeKey(png);
    }
    return pixels;
}

bool Environment::HasSkyFaces(const std::filesystem::path& directory)
{
    std::error_code error;
    using EnvironmentConfig::SkyFaceFiles;
    return std::all_of(SkyFaceFiles.begin(), SkyFaceFiles.end(), [&](const char* name) {
        return std::filesystem::is_regular_file(directory / name, error);
    });
}

bool Environment::ReadSky(const std::filesystem::path& directory, std::string& warnings)
{
    SkyFaces faces;
    int size = 0;
    // 保持 JPEG 行从上到下，与立方体面局部 t 轴的方向一致。
    std::vector<std::uint8_t> jpeg;
    for (int face = 0; face < EnvironmentConfig::FaceCount; ++face)
    {
        const auto path = directory / EnvironmentConfig::SkyFaceFiles[face];
        if (!ReadImageBytes(path, jpeg, warnings))
        {
            return false;
        }
        int width = 0, height = 0, channels = 0;
        if (jpeg[0] != 0xff || jpeg[1] != 0xd8 ||
            !stbi_info_from_memory(jpeg.data(), static_cast<int>(jpeg.size()), &width, &height, &channels) ||
            width <= 0 || width != height || (size != 0 && size != width) ||
            static_cast<std::int64_t>(width) * height > (EnvironmentConfig::MaxImageBytes - 1) / 3)
        {
            return Warn(warnings, path, "invalid sky JPEG or dimensions");
        }
        faces[face].reset(stbi_load_from_memory(jpeg.data(), static_cast<int>(jpeg.size()), &width, &height, &channels, 3));
        if (!faces[face])
        {
            return Warn(warnings, path, "could not decode sky JPEG");
        }
        size = width;
    }
    sky = std::move(faces);
    skySize = size;
    return true;
}

void Environment::ReadSpecular(const std::filesystem::path& directory, std::string cubeKey, std::string& warnings)
{
    using EnvironmentConfig::BrdfSize;
    using EnvironmentConfig::SpecularLevels;

    const auto lut = ReadPng(directory / "brdf" / "lut.png", BrdfSize, BrdfSize, warnings);
    if (!lut)
    {
        return;
    }
    const auto specularDirectory = directory / "specular";
    std::array<CubeLevel, SpecularLevels> levels;
    for (int level = 0; level < SpecularLevels; ++level)
    {
        const auto path = specularDirectory / ("prefilter_" + std::to_string(level) + ".png");
        std::string levelKey;
        if (!ReadCube(path, levels[level], EnvironmentConfig::SpecularSize >> level, levelKey, warnings))
        {
            return;
        }
        if (cubeKey.empty())
        {
            cubeKey = std::move(levelKey);
        }
        else if (!levelKey.empty() && levelKey != cubeKey)
        {
            Warn(warnings, path, "bake key differs from the other cubemap textures");
            return;
        }
    }
    specular = std::move(levels);
    brdf.resize(BrdfSize * BrdfSize);
    for (std::size_t i = 0; i < brdf.size(); ++i)
    {
        // R stores A, G stores B. The image channels are linear data.
        brdf[i] = glm::vec2(lut[i * 3], lut[i * 3 + 1]) * EnvironmentConfig::PngToLinear;
    }
}

bool Environment::ReadCube(const std::filesystem::path& path, CubeLevel& level, int size,
                           std::string& bakeKey, std::string& warnings)
{
    using EnvironmentConfig::AtlasColumns;
    const int width = AtlasColumns * size;
    const auto atlas = ReadPng(path, width, EnvironmentConfig::AtlasRows * size, warnings, &bakeKey);
    if (!atlas)
    {
        return false;
    }
    std::vector<glm::vec3> texels(EnvironmentConfig::FaceCount * size * size);
    for (int face = 0; face < EnvironmentConfig::FaceCount; ++face)
    {
        const int tileX = (face % AtlasColumns) * size;
        const int tileY = (face / AtlasColumns) * size;
        for (int y = 0; y < size; ++y)
        {
            const auto* rgb = atlas.get() + ((tileY + y) * width + tileX) * 3;
            auto* row = texels.data() + CubeIndex(size, face, 0, y);
            for (int x = 0; x < size; ++x, rgb += 3)
            {
                row[x] = glm::vec3(rgb[0], rgb[1], rgb[2]) * EnvironmentConfig::PngToLinear;
            }
        }
    }

    // 加载时预填邻面边框，运行时可直接读取双线性插值所需的四个 texel。
    const int stride = size + 2;
    level.size = size;
    level.texels.resize(EnvironmentConfig::FaceCount * stride * stride);
    for (int face = 0; face < EnvironmentConfig::FaceCount; ++face)
    {
        for (int y = 0; y < size; ++y)
        {
            glm::vec3* row = level.texels.data() + CubeIndex(stride, face, 0, y + 1);
            std::copy_n(texels.data() + CubeIndex(size, face, 0, y), size, row + 1);
            row[0] = SampleEdge(texels, size, face, -1, y);
            row[stride - 1] = SampleEdge(texels, size, face, size, y);
        }
        for (int x = -1; x <= size; ++x)
        {
            level.texels[CubeIndex(stride, face, x + 1, 0)] = SampleEdge(texels, size, face, x, -1);
            level.texels[CubeIndex(stride, face, x + 1, stride - 1)] = SampleEdge(texels, size, face, x, size);
        }
    }
    return true;
}

Environment::FaceCoord Environment::Project(const glm::vec3& direction)
{
    const glm::vec3 magnitude = glm::abs(direction);
    // 主轴并列时按 Z、Y、X 的顺序决定选面，固定边线和角点的归属。
    const int axis = magnitude.z >= std::max(magnitude.x, magnitude.y) ? 2 : (magnitude.y >= magnitude.x ? 1 : 0);
    const int face = axis * 2 + (direction[axis] < 0.0f);
    const float scale = magnitude[axis] > 0.0f ? 0.5f / magnitude[axis] : 0.0f;
    const EnvironmentConfig::FaceAxes& axes = EnvironmentConfig::Axes[face];
    return {face, glm::vec2(direction[axes.sAxis] * axes.sSign, direction[axes.tAxis] * axes.tSign) * scale + 0.5f};
}

std::size_t Environment::CubeIndex(int stride, int face, int x, int y)
{
    return (static_cast<std::size_t>(face) * stride + y) * stride + x;
}

glm::vec3 Environment::FetchTexel(const SkyFaces& faces, int size, int face, int x, int y)
{
    const std::uint8_t* rgb = faces[face].get() + (static_cast<std::size_t>(y) * size + x) * 3;
    return glm::vec3(rgb[0], rgb[1], rgb[2]);
}

glm::vec3 Environment::FetchTexel(const std::vector<glm::vec3>& texels, int size, int face, int x, int y)
{
    return texels[CubeIndex(size, face, x, y)];
}

template<class Source>
glm::vec3 Environment::SampleNeighbor(const Source& source, int size, int face, int x, int y)
{
    // 沿原面的局部轴把越界 texel 中心还原成空间方向，再投影到邻面。
    const float s = (2.0f * (x + 0.5f) / size) - 1.0f;
    const float t = (2.0f * (y + 0.5f) / size) - 1.0f;
    const EnvironmentConfig::FaceAxes& axes = EnvironmentConfig::Axes[face];
    glm::vec3 ray;
    ray[face / 2] = face % 2 == 0 ? 1.0f : -1.0f;
    ray[axes.sAxis] = s * axes.sSign;
    ray[axes.tAxis] = t * axes.tSign;
    const FaceCoord coord = Project(ray);
    return FetchTexel(source, size, coord.face, std::clamp(static_cast<int>(coord.uv.x * size), 0, size - 1),
                      std::clamp(static_cast<int>(coord.uv.y * size), 0, size - 1));
}

template<class Source>
glm::vec3 Environment::SampleEdge(const Source& source, int size, int face, int x, int y)
{
    const bool outsideX = x < 0 || x >= size;
    const bool outsideY = y < 0 || y >= size;
    if (!outsideX && !outsideY)
    {
        return FetchTexel(source, size, face, x, y);
    }
    // 角点由三个面共享，取当前面与两个邻面的样本平均值。
    if (outsideX && outsideY)
    {
        const int innerX = std::clamp(x, 0, size - 1);
        const int innerY = std::clamp(y, 0, size - 1);
        return (FetchTexel(source, size, face, innerX, innerY) + SampleNeighbor(source, size, face, x, innerY) +
                SampleNeighbor(source, size, face, innerX, y)) / 3.0f;
    }
    return SampleNeighbor(source, size, face, x, y);
}

glm::vec3 Environment::SampleCube(const CubeLevel& level, const FaceCoord& coord)
{
    // 减半个 texel 对齐采样中心，再加 1 跳过左侧和上方的边框。
    const glm::vec2 pixel = coord.uv * static_cast<float>(level.size) + 0.5f;
    const glm::ivec2 corner(pixel);
    const int stride = level.size + 2;
    const glm::vec3* top = level.texels.data() + CubeIndex(stride, coord.face, corner.x, corner.y);
    const glm::vec3* bottom = top + stride;
    return RenderCommon::Bilinear(top[0], top[1], bottom[0], bottom[1], pixel - glm::vec2(corner));
}

glm::u8vec4 Environment::SampleSky(const glm::vec3& direction) const
{
    const FaceCoord coord = Project(direction);
    const glm::vec2 pixel = coord.uv * static_cast<float>(skySize) + 0.5f;
    const glm::ivec2 corner(pixel);
    const glm::vec2 fraction = pixel - glm::vec2(corner);
    // JPEG 面没有预填边框，保留小数权重，同时将索引移回原图坐标。
    const int x = corner.x - 1;
    const int y = corner.y - 1;
    glm::vec3 rgb;
    if (x >= 0 && y >= 0 && x + 1 < skySize && y + 1 < skySize)
    {
        rgb = RenderCommon::Bilinear(FetchTexel(sky, skySize, coord.face, x, y), FetchTexel(sky, skySize, coord.face, x + 1, y),
                       FetchTexel(sky, skySize, coord.face, x, y + 1), FetchTexel(sky, skySize, coord.face, x + 1, y + 1),
                       fraction);
    }
    else
    {
        rgb = RenderCommon::Bilinear(SampleEdge(sky, skySize, coord.face, x, y), SampleEdge(sky, skySize, coord.face, x + 1, y),
                       SampleEdge(sky, skySize, coord.face, x, y + 1), SampleEdge(sky, skySize, coord.face, x + 1, y + 1),
                       fraction);
    }
    return glm::u8vec4(glm::u8vec3(rgb + 0.5f), 255);
}

glm::vec2 Environment::SampleBrdf(float nDotV, float roughness) const
{
    using EnvironmentConfig::BrdfSize;

    // LUT 的列对应 N·V，行对应粗糙度。减 0.5 对齐离线烘焙的 texel 中心。
    const glm::vec2 pixel = glm::clamp(glm::vec2(nDotV, roughness) * static_cast<float>(BrdfSize) - 0.5f,
                                       0.0f, static_cast<float>(BrdfSize - 1));
    const glm::ivec2 corner(pixel);
    const int x1 = std::min(corner.x + 1, BrdfSize - 1);
    const glm::vec2* top = brdf.data() + corner.y * BrdfSize;
    const glm::vec2* bottom = brdf.data() + std::min(corner.y + 1, BrdfSize - 1) * BrdfSize;
    return RenderCommon::Bilinear(top[corner.x], top[x1], bottom[corner.x], bottom[x1],
                                  pixel - glm::vec2(corner));
}

glm::vec3 Environment::SampleSpecular(const FaceCoord& reflection, float roughness) const
{
    // 烘焙时粗糙度随层号线性增长。整数 LOD 只读当前层，包含最后的 1×1 层。
    const float lod = roughness * (EnvironmentConfig::SpecularLevels - 1);
    const int low = static_cast<int>(lod);
    const float fraction = lod - low;
    const glm::vec3 base = SampleCube(specular[low], reflection);
    if (fraction == 0.0f)
    {
        return base;
    }
    return glm::mix(base, SampleCube(specular[low + 1], reflection), fraction);
}

glm::vec3 Environment::SchlickFresnel(const glm::vec3 &F0, float nDotV, float roughness) const
{
    return F0 + (glm::max(glm::vec3(1.0f - roughness), F0) - F0) * RenderCommon::Pow5(1.0f - nDotV);
}

glm::vec3 Environment::Shade(const glm::vec3& normal, const glm::vec3& view, float roughness,
                             const glm::vec3& albedo, float metallic) const
{
    glm::vec3 Kd,Ks; // 漫反射和镜面反射系数
    glm::vec3 specularLight(0.0f);
    glm::vec3 diffuseLight(0.0f);
    const float nDotV = std::max(0.0f, glm::dot(normal, view));
    if (!brdf.empty())
    {
        const glm::vec2 ab = SampleBrdf(nDotV, roughness);
        // 根据金属度混合 F0，计算菲涅尔反射系数 Ks 和漫反射系数 Kd。
        glm::vec3 F0 = glm::mix(glm::vec3(EnvironmentConfig::DielectricReflectance), albedo, metallic);
        Ks = SchlickFresnel(F0, nDotV, roughness);
        Kd = (1-metallic) * (glm::vec3(1.0f) - Ks);
        // Split-sum BRDF 权重为 F0 * A + B
        F0 = F0 * ab.x + glm::vec3(ab.y);
        const FaceCoord reflection = Project((2.0f * nDotV) * normal - view);
        specularLight = SampleSpecular(reflection, roughness) * F0;
    }

    if (diffuse.size == 0)
    {
        return specularLight;
    }
    const glm::vec3 irradiance = SampleCube(diffuse, Project(normal));
    diffuseLight = irradiance * albedo * Kd;
    return diffuseLight + specularLight;
}
