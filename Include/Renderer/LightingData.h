#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

class Environment;
class Light;
class Material;

// 只打包场景数据，Vulkan 资源及其生命周期由提交方管理。
struct LightingData
{
    void Build(std::span<const Material* const> materials, std::span<const Light> lights,
               const Environment* environment, float iblIntensity);

    // 绑定 2…5 依次为材质、贴图、环境和灯光。贴图与环境只在资源变化时重新生成。
    std::array<std::vector<std::uint32_t>, 4> buffers;
    bool textureChanged = false;
    bool environmentChanged = false;
    bool hasBlend = false;

private:
    std::vector<std::uint64_t> textureIds;
    std::vector<std::uint32_t> textureOffsets;
    std::uint64_t environmentId = UINT64_MAX;
};
