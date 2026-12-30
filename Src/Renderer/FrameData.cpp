#include "Renderer/FrameData.h"

#include <stdexcept>

namespace Render
{
namespace
{
float Halton(int n, int base)
{
    float value = 0;
    for (float factor = 1.0f/base; n > 0; n /= base, factor /= base)
    {
        value += factor * (n % base);
    }
    return value;
}
}

std::vector<const Material*> CollectMaterials(const FrameInput& frame)
{
    std::vector<const Material*> result{nullptr}; // 0 表示使用顶点色，无环境材质。
    for (const auto& mesh : frame.instances)
    {
        for (const auto& material : mesh.materials)
        {
            result.push_back(material.get());
        }
    }
    return result;
}

std::vector<Face> PackMesh(const FrameInput& frame)
{
    size_t count = 0;
    for (const auto& mesh : frame.instances)
    {
        if (mesh.triangles.size() > UINT32_MAX / 3 - count)
        {
            throw std::length_error("Scene exceeds the Vulkan draw vertex count");
        }
        count += mesh.triangles.size();
    }
    std::vector<Face> faces;
    faces.reserve(count);
    uint32_t base = 1;
    for (size_t object = 0; object < frame.instances.size(); ++object)
    {
        const auto& mesh = frame.instances[object];
        if (mesh.materials.size() > UINT32_MAX - base)
        {
            throw std::length_error("Scene exceeds the material index range");
        }
        for (size_t i = 0; i < mesh.triangles.size(); ++i)
        {
            Face& face = faces.emplace_back();
            face.object = static_cast<uint32_t>(object);
            const auto index = i < mesh.materialIndices.size() ? mesh.materialIndices[i] : UINT32_MAX;
            face.material = index < mesh.materials.size() && mesh.materials[index] ? base + index : 0;
            for (size_t j = 0; j < 3; ++j)
            {
                const Vertex& v = mesh.triangles[i][j];
                face.vertices[j] = {v.getPosition(), {v.getNormal(),v.getUv().x},
                                    {v.getColor().getLinearColor(),v.getUv().y}};
            }
        }
        base += static_cast<uint32_t>(mesh.materials.size());
    }
    return faces;
}

void FrameData::Update(const FrameInput& frame, std::uint32_t giLight)
{
    const bool taa = frame.aa == AntiAliasingMode::Taa;
    const auto giMode = static_cast<std::uint32_t>(frame.gi);
    const bool indirectOnly = frame.gi != GiMode::Off && frame.giPreview == GiPreview::Indirect;
    const bool visibilityOnly = frame.gi == GiMode::Ssdo && frame.giPreview == GiPreview::Visibility;
    const bool resized = header.width != frame.width || header.height != frame.height;
    const bool reuse = valid && taa && !frame.resetHistory && !frame.meshChanged && !resized &&
        header.giMode == giMode && header.giLight == giLight && header.indirectOnly == indirectOnly &&
        header.visibilityOnly == visibilityOnly && header.ssdoSamples == frame.ssdoSamples &&
        instances.size() == frame.instances.size() && frame.lights.size() == header.lightCount;
    if (!reuse)
    {
        sample = 0;
    }
    header.hasHistory = reuse;
    header.shadowSlot = reuse ? 1 - header.shadowSlot : 0;
    header.width = frame.width;
    header.height = frame.height;
    header.lightCount = static_cast<uint32_t>(frame.lights.size());
    header.giLight = giLight;
    header.giMode = giMode;
    header.indirectOnly = indirectOnly;
    header.visibilityOnly = visibilityOnly;
    header.ssdoSamples = frame.ssdoSamples;
    header.cameraPosition = glm::vec4(frame.cameraPosition, 1);
    header.useFxaa = frame.aa == AntiAliasingMode::Fxaa;
    header.previousProjectionDepth = projectionDepth;
    projectionDepth = frame.projection[2][2];
    header.jitter = taa ? glm::vec2(Halton(sample+1,2),Halton(sample+1,3))-0.5f : glm::vec2(0);

    // 天空只使用无抖动投影和相机旋转，平移不会改变背景方向。
    const auto sky = glm::mat4(glm::transpose(glm::mat3(frame.view))) * glm::inverse(frame.projection);
    header.refreshSky = resized || sky != header.skyMatrix;
    header.skyMatrix = sky;
    glm::mat4 projection = frame.projection;
    const glm::vec2 offset = header.jitter * glm::vec2(2.0f/frame.width, -2.0f/frame.height);
    for (int column = 0; column < 4; ++column)
    {
        projection[column].x += offset.x * projection[column].w;
        projection[column].y += offset.y * projection[column].w;
    }
    header.viewProjection = projection * frame.view;
    header.inverseViewProjection = glm::inverse(header.viewProjection);
    instancesChanged = instances.size() != frame.instances.size();
    instances.resize(frame.instances.size());
    for (size_t i = 0; i < instances.size(); ++i)
    {
        const auto& src = frame.instances[i];
        const auto inverseModel = glm::inverse(src.model);
        auto& dst = instances[i];
        instancesChanged = instancesChanged || src.model != dst.model || src.castsShadow != dst.options.x;
        auto transform = previousVP;
        if (reuse && src.model != dst.model)
        {
            transform = previousVP * dst.model * inverseModel;
        }
        dst.previousClip = reuse ? transform * header.inverseViewProjection : glm::mat4(1);
        dst.model = src.model;
        dst.normalMatrix = glm::transpose(inverseModel);
        dst.options = glm::uvec4(src.castsShadow,0,0,0);
    }
    previousVP = frame.projection * frame.view;
    valid = taa;
    if (taa)
    {
        sample = (sample+1) % 8;
    }
}
}
