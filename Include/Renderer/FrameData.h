#pragma once

#include "Renderer/FrameInput.h"
#include <cstddef>

namespace Compute
{
struct VertexData
{
    glm::vec4 position, normalU, colorV;
};

struct Face
{
    VertexData vertices[3];
    std::uint32_t object, material;
    std::uint32_t padding[2]{};
};

struct FrameHeader
{
    glm::mat4 viewProjection, skyMatrix;
    glm::vec4 cameraPosition;
    std::uint32_t width, height, faceCount, hasHistory;
    glm::vec2 jitter;
    float projectionDepth, previousProjectionDepth;
    std::uint32_t tileCount, referenceCapacity, shadowSlot, lightCount;
    std::uint32_t refreshSky, padding[3]{};
};

struct Instance
{
    glm::mat4 model, normalMatrix, previousClip;
    glm::uvec4 options;
};

static_assert(sizeof(Face) == 160 && offsetof(Face, object) == 144);
static_assert(sizeof(FrameHeader) == 208 && offsetof(FrameHeader, jitter) == 160 &&
              offsetof(FrameHeader, refreshSky) == 192);
static_assert(sizeof(Instance) == 208 && offsetof(Instance, previousClip) == 128);

std::vector<Face> PackMesh(const FrameInput& frame);
std::vector<const Material*> CollectMaterials(const FrameInput& frame);

// 只缓存时域重投影所需的变换，不保存场景指针。
struct FrameData
{
    void Update(const FrameInput& frame);
    FrameHeader header{};
    std::vector<Instance> instances;
    glm::mat4 previousVP{1};
    std::uint32_t sample = 0;
    bool valid = false;
};
}
