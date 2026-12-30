#pragma once

#include "Renderer/FrameInput.h"
#include <cstddef>

namespace Render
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
    std::uint32_t useFxaa;
    float previousProjectionDepth;
    std::uint32_t shadowSlot, lightCount, refreshSky, hasBlend;
    std::uint32_t giLight, indirectOnly, rsmView, giMode;
    glm::mat4 inverseViewProjection;
    std::uint32_t visibilityOnly, ssdoSamples, padding[2];
};

struct Instance
{
    glm::mat4 model, normalMatrix, previousClip;
    glm::uvec4 options;
};

static_assert(sizeof(Face) == 160 && offsetof(Face, object) == 144);
static_assert(sizeof(FrameHeader) == 288 && offsetof(FrameHeader, jitter) == 160 &&
              offsetof(FrameHeader, giLight) == 192 && offsetof(FrameHeader, inverseViewProjection) == 208 &&
              offsetof(FrameHeader, visibilityOnly) == 272);
static_assert(sizeof(Instance) == 208 && offsetof(Instance, previousClip) == 128);

std::vector<Face> PackMesh(const FrameInput& frame);
std::vector<const Material*> CollectMaterials(const FrameInput& frame);

// 保留时域重投影和光源视图更新所需的变换，不保存场景指针。
struct FrameData
{
    void Update(const FrameInput& frame, std::uint32_t giLight);
    FrameHeader header{};
    std::vector<Instance> instances;
    glm::mat4 previousVP{1};
    float projectionDepth = 0;
    std::uint32_t sample = 0;
    bool valid = false;
    bool instancesChanged = false;
};
}
