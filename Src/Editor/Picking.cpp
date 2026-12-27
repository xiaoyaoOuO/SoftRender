#define GLM_ENABLE_EXPERIMENTAL

#include "Editor/Picking.h"

#include "Material/Material.h"
#include "Texture/Texture.h"
#include "World.h"
#include <cmath>
#include <glm/gtx/intersect.hpp>

namespace
{
// 单条射线没有屏幕空间导数。用原图做双线性采样，边界规则与 Material.glsl 一致。
float SampleAlpha(const Texture2D& texture, glm::vec2 uv)
{
    if (!std::isfinite(uv.x) || !std::isfinite(uv.y))
    {
        return 1.0f;
    }
    const auto& level = texture.GetMipLevels().front();
    const glm::ivec2 size(level.width, level.height);
    const glm::vec2 pixel = glm::clamp(uv * glm::vec2(size) - 0.5f, glm::vec2(0), glm::vec2(size - 1));
    const glm::ivec2 lo(pixel);
    const glm::ivec2 hi = glm::min(lo + 1, size - 1);
    const glm::vec2 f = glm::fract(pixel);
    const auto row = [&](int y) {
        const auto start = std::size_t(y) * level.width;
        return glm::mix(level.alpha[start + lo.x], level.alpha[start + hi.x], f.x);
    };
    return glm::mix(row(lo.y), row(hi.y), f.y);
}

bool IsVisible(const MeshView& mesh, std::size_t face, glm::vec2 bary)
{
    const auto index = face < mesh.materialIndices.size() ? mesh.materialIndices[face] : UINT32_MAX;
    const auto* material = index < mesh.materials.size() ? mesh.materials[index].get() : nullptr;
    if (!material || material->GetAlphaMode() == AlphaMode::Opaque)
    {
        return true;
    }

    float alpha = material->GetOpacity();
    if (const auto* texture = material->GetAlphaTexture())
    {
        const auto& v = mesh.triangles[face];
        const auto uv = v[0].getUv() * (1 - bary.x - bary.y) + v[1].getUv() * bary.x + v[2].getUv() * bary.y;
        alpha *= SampleAlpha(*texture, uv);
    }
    return material->GetAlphaMode() == AlphaMode::Mask ? alpha >= material->GetAlphaCutoff() : alpha > 0;
}
}

PickHit PickObject(std::span<const SceneObject> objects, const glm::vec3& nearPoint, const glm::vec3& farPoint)
{
    PickHit hit;
    const glm::dvec3 start(nearPoint);
    const glm::dvec3 delta = glm::dvec3(farPoint) - start;
    double closest = 1.0;
    for (const auto& entry : objects)
    {
        const auto mesh = entry.object->GetLocalMesh();
        // 每个物体只变换一次射线。不归一化方向，非均匀缩放后 t 仍是同一条世界线段的比例。
        const auto inverse = glm::inverse(glm::dmat4(entry.object->GetModelMatrix()));
        const glm::dvec3 origin(inverse * glm::dvec4(start, 1));
        const glm::dvec3 direction = glm::dmat3(inverse) * delta;
        for (std::size_t i = 0; i < mesh.triangles.size(); ++i)
        {
            const auto& v = mesh.triangles[i];
            glm::dvec2 bary;
            double t;
            if (glm::intersectRayTriangle(origin, direction, glm::dvec3(v[0].getPosition()),
                    glm::dvec3(v[1].getPosition()), glm::dvec3(v[2].getPosition()), bary, t) &&
                t >= 0 && t < closest && IsVisible(mesh, i, glm::vec2(bary)))
            {
                closest = t;
                hit = {entry.object, glm::vec3(start + t * delta)};
            }
        }
    }
    return hit;
}
