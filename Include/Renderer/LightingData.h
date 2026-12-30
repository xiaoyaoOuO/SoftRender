#pragma once

#include <glm/glm.hpp>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

class Environment;
class Light;
class Material;

// 对应 ShadowMap.glsl。offset 是单帧内的 D16 纹素偏移，上传时加帧槽基址。
struct ShadowMapData
{
    glm::vec4 xAxis, yAxis, direction;
    glm::vec2 quantize;
    std::uint32_t offset, size;
};

struct ShadowView
{
    ShadowMapData map;
    std::uint32_t light;
};

// 只打包场景数据，Vulkan 资源及其生命周期由提交方管理。
struct LightingData
{
    void Build(std::span<const Material* const> materials, const Environment* environment);
    bool UpdateLights(std::span<const Light> lights, float iblIntensity,
                      std::uint32_t maxBufferBytes, std::uint32_t maxSide, std::uint32_t rsmSource = UINT32_MAX);
    std::vector<ShadowView> views;
    ShadowMapData rsmMap{};
    std::uint32_t shadowPixels = 0;
    std::uint32_t rsmLight = UINT32_MAX;

    // 绑定 2…5 依次为材质、贴图、环境和灯光。贴图与环境只在资源变化时重新生成。
    std::array<std::vector<std::uint32_t>, 3> buffers;
    std::vector<std::uint32_t> lightBuffer;
    bool textureChanged = false;
    bool environmentChanged = false;
    bool hasBlend = false;

private:
    std::vector<std::uint32_t> pendingLights;
    std::vector<std::uint64_t> textureIds;
    std::vector<std::uint32_t> textureOffsets;
    std::uint64_t environmentId = UINT64_MAX;
};
