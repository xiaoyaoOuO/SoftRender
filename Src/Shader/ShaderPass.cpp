#include "Shader/ShaderPass.h"
#include "Material/Material.h"
#include <algorithm>
#include <cmath>
#include <glm/ext/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <limits>
#include "Rasterizer/Rasterizer.h"


void ShaderPass::HandleLight(const std::vector<std::pair<std::size_t, Fragment>> &fragments, const std::vector<Light> &lights, const glm::vec3 &cameraPosition, const WorldLightConfig &lightConfig)
{
    // 环境光与具体光源无关：颜色转成 [0, 1] 的浮点系数，整帧只需准备一次。
    const glm::vec3& environmentColor = lightConfig.EnvironmentColor.getLinearColor();
    const glm::vec3 environmentTerm = environmentColor * (lightConfig.K_Environment * lightConfig.EnvironmentIntensity);

    for (const std::pair<std::size_t, Fragment>& fragmentPair : fragments)
    {
        const std::size_t index = fragmentPair.first;
        const Fragment& fragment = fragmentPair.second;

        // 材质基色 albedo = 顶点色（Kd tint）× 贴图采样：
        // 有材质时交给 Material::ComputeAlbedo 合成（无贴图 / 贴图无效时退化为顶点色）
        const glm::vec3 vertexColor = fragment.getColor().getLinearColor();
        const Material* material = fragment.getMaterial();
        const glm::vec3 albedo = (material != nullptr)
                                     ? material->ComputeAlbedo(vertexColor, fragment.getUv(), fragment.getUvLod())
                                     : vertexColor;

        const glm::vec3 position = glm::vec3(fragment.getWorldPosition());
        glm::vec3 normal = glm::normalize(fragment.getWorldNormal());
        const glm::vec3 viewDir = glm::normalize(cameraPosition - position);

        // 环境光只加一次（不放在光源循环里）。
        glm::vec3 diffuseTerm(0.0f);
        glm::vec3 specularTerm(0.0f);
        for (std::size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex)
        {
            const Light& light = lights[lightIndex];
            const glm::vec3& lightColor = light.getColor().getLinearColor();

            // 表面 -> 光源的方向，以及光源到达表面的强度（平行光没有距离衰减）。
            glm::vec3 lightDir(0.0f);
            float attenuation = 0.0f;
            if (light.getType() == LightType::Directional)
            {
                lightDir = -light.getDirection();
                attenuation = light.getIntensity();
            }
            else
            {
                // 点光源 / 聚光灯：按位置差计算方向，并做 1/d 衰减
                // （聚光灯的锥形限制尚未实现，暂时按点光源处理）。
                const glm::vec3 toLight = glm::vec3(light.GetPosition()) - position;
                const float distance = std::max(glm::length(toLight), 1e-4f);
                lightDir = toLight / distance;
                attenuation = light.getIntensity() / distance;
            }

            const float nDotL = std::max(glm::dot(normal, lightDir), 0.0f);
            if (nDotL <= 0.0f)
            {
                continue; // 背光面既不产生漫反射也不产生镜面高光。
            }

            // 阴影：目前只支持平行光（点光需要 cube shadow map）。
            float visibility = 1.0f;
            if (lightIndex < shadowMaps.size() && shadowMaps[lightIndex].valid)
            {
                visibility = ComputeShadowFactor(shadowMaps[lightIndex], position, normal);
            }

            // 漫反射（乘性叠加到基色上，避免加法饱和成纯白）。
            diffuseTerm += albedo * lightColor * (nDotL * attenuation * lightConfig.K_Diffuse * visibility);

            // Blinn-Phong 镜面反射（保持纯光源颜色，不乘 albedo，与旧管线及方案一致）。
            glm::vec3 halfVector = glm::normalize(lightDir + viewDir);

            const float specularFactor = std::pow(std::max(glm::dot(normal, halfVector), 0.0f), 64.0f);
            specularTerm += lightColor * (specularFactor * attenuation * lightConfig.K_Specular * visibility);
        }

        const glm::vec3 ambientTerm = albedo * environmentTerm;
        const glm::vec3 result = glm::clamp(ambientTerm + diffuseTerm + specularTerm, 0.0f, 1.0f);
        // 颜色缓冲存的是 u8vec4，最后统一转回 Color（alpha = 255）。
        const Color finalColor(result, 1.f);
        colorBuffer[index] = finalColor.getPixelColor(ColorFormat::RGBA8888);
    }

    ApplyAntiAliasing();
}

void ShaderPass::ApplyAntiAliasing()
{
    // FXAA 简化版（后处理）：只在亮度局部对比明显的像素上工作，先判断主边缘方向，
    // 再沿边缘方向做 1-2-3-2-1 的 5 抽头加权平均，按对比强度混合回原色。
    // 成本是一次 O(像素数) 的遍历，远低于 MSAA/SSAA；能显著减轻轮廓锯齿与旋转时的
    // 边缘“爬行”（闪烁）。
    if (width < 3 || height < 3 || dirtyMaxX < dirtyMinX)
    {
        return;
    }

    const std::size_t rowStride = static_cast<std::size_t>(width);

    // 只在模型包围盒附近一圈内工作：背景是大片纯色，远离轮廓的像素不可能有锯齿。
    const int scanMinX = std::max(1, dirtyMinX - 1);
    const int scanMaxX = std::min(width - 2, dirtyMaxX + 1);
    const int scanMinY = std::max(1, dirtyMinY - 1);
    const int scanMaxY = std::min(height - 2, dirtyMaxY + 1);
    if (scanMinX > scanMaxX || scanMinY > scanMaxY)
    {
        return;
    }

    // 亮度（Rec.601）只需覆盖扫描范围外扩 2 像素（5 抽头会读到邻居）。
    const int lumaMinX = std::max(0, scanMinX - 2);
    const int lumaMaxX = std::min(width - 1, scanMaxX + 2);
    const int lumaMinY = std::max(0, scanMinY - 2);
    const int lumaMaxY = std::min(height - 1, scanMaxY + 2);
    for (int y = lumaMinY; y <= lumaMaxY; ++y)
    {
        const std::size_t rowStart = static_cast<std::size_t>(y) * rowStride;
        for (int x = lumaMinX; x <= lumaMaxX; ++x)
        {
            const glm::u8vec4& color = colorBuffer[rowStart + static_cast<std::size_t>(x)];
            aaSamples[rowStart + static_cast<std::size_t>(x)] =
                0.299f * static_cast<float>(color.r) +
                0.587f * static_cast<float>(color.g) +
                0.114f * static_cast<float>(color.b);
        }
    }

    // 先把要改写的行段拷进副本：每个像素的抗锯齿结果只依赖原图，避免二次平均造成拖尾。
    for (int y = scanMinY; y <= scanMaxY; ++y)
    {
        const std::size_t rowStart = static_cast<std::size_t>(y) * rowStride;
        std::copy_n(colorBuffer.begin() + rowStart + static_cast<std::size_t>(scanMinX),
                    static_cast<std::size_t>(scanMaxX - scanMinX + 1),
                    aaResult.begin() + rowStart + static_cast<std::size_t>(scanMinX));
    }

    constexpr float kTapWeights[5] = {1.0f, 2.0f, 3.0f, 2.0f, 1.0f};

    for (int y = scanMinY; y <= scanMaxY; ++y)
    {
        for (int x = scanMinX; x <= scanMaxX; ++x)
        {
            const std::size_t index = static_cast<std::size_t>(y) * rowStride + static_cast<std::size_t>(x);
            const float lumaM = aaSamples[index];
            const float lumaN = aaSamples[index - rowStride];
            const float lumaS = aaSamples[index + rowStride];
            const float lumaW = aaSamples[index - 1];
            const float lumaE = aaSamples[index + 1];
            const float lumaNW = aaSamples[index - rowStride - 1];
            const float lumaNE = aaSamples[index - rowStride + 1];
            const float lumaSW = aaSamples[index + rowStride - 1];
            const float lumaSE = aaSamples[index + rowStride + 1];

            const float lumaMin = std::min({lumaM, lumaNW, lumaNE, lumaSW, lumaSE});
            const float lumaMax = std::max({lumaM, lumaNW, lumaNE, lumaSW, lumaSE});
            const float range = lumaMax - lumaMin;
            // 低对比区域保持原样（背景大面积纯色不会被无谓地模糊）；
            // 阈值随局部亮度自适应，暗部稍低一点，避免漏掉暗处锯齿。
            if (range < std::max(10.0f, lumaMax * 0.125f))
            {
                continue;
            }

            // 二阶差分判断主边缘方向：edgeH 大 → 边缘更接近水平 → 沿 x 方向平滑。
            const float edgeH = std::abs(lumaNW + lumaNE - 2.0f * lumaN) +
                                std::abs(lumaSW + lumaSE - 2.0f * lumaS);
            const float edgeV = std::abs(lumaNW + lumaSW - 2.0f * lumaW) +
                                std::abs(lumaNE + lumaSE - 2.0f * lumaE);
            const bool horizontalEdge = edgeH >= edgeV;

            float accR = 0.0f;
            float accG = 0.0f;
            float accB = 0.0f;
            float weightSum = 0.0f;
            for (int tap = -2; tap <= 2; ++tap)
            {
                const std::size_t sampleIndex =
                    horizontalEdge
                        ? static_cast<std::size_t>(y) * rowStride + static_cast<std::size_t>(x + tap)
                        : static_cast<std::size_t>(y + tap) * rowStride + static_cast<std::size_t>(x);
                const glm::u8vec4& sample = colorBuffer[sampleIndex];
                const float weight = kTapWeights[tap + 2];
                accR += static_cast<float>(sample.r) * weight;
                accG += static_cast<float>(sample.g) * weight;
                accB += static_cast<float>(sample.b) * weight;
                weightSum += weight;
            }
            const float inverseWeightSum = 1.0f / weightSum;
            accR *= inverseWeightSum;
            accG *= inverseWeightSum;
            accB *= inverseWeightSum;

            // 对比越强越接近“完全平均”，上限 0.75：既压掉锯齿，又保留一点原细节。
            const float strength = std::min(0.75f, 0.35f + range / 255.0f * 0.8f);
            const glm::u8vec4& center = colorBuffer[index];
            const float blendedR = static_cast<float>(center.r) + (accR - static_cast<float>(center.r)) * strength;
            const float blendedG = static_cast<float>(center.g) + (accG - static_cast<float>(center.g)) * strength;
            const float blendedB = static_cast<float>(center.b) + (accB - static_cast<float>(center.b)) * strength;
            aaResult[index] = glm::u8vec4(
                static_cast<std::uint8_t>(std::clamp(blendedR, 0.0f, 255.0f)),
                static_cast<std::uint8_t>(std::clamp(blendedG, 0.0f, 255.0f)),
                static_cast<std::uint8_t>(std::clamp(blendedB, 0.0f, 255.0f)),
                center.a);
        }
    }

    // 只回拷扫描范围，避免整屏 memcpy。
    for (int y = scanMinY; y <= scanMaxY; ++y)
    {
        const std::size_t rowStart = static_cast<std::size_t>(y) * rowStride;
        std::copy_n(aaResult.begin() + rowStart + static_cast<std::size_t>(scanMinX),
                    static_cast<std::size_t>(scanMaxX - scanMinX + 1),
                    colorBuffer.begin() + rowStart + static_cast<std::size_t>(scanMinX));
    }
}

void ShaderPass::SetFXAAParameters(int width, int height, int dirtyMinX, int dirtyMaxX, int dirtyMinY, int dirtyMaxY)
{
    const std::size_t pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if(this->width != width || this->height != height)
    {
        this->width = width;
        this->height = height;
        aaSamples.assign(pixelCount, 0.0f);
        aaResult.assign(pixelCount, glm::u8vec4(0, 0, 0, 255));
    }
    this->dirtyMinX = dirtyMinX;
    this->dirtyMaxX = dirtyMaxX;
    this->dirtyMinY = dirtyMinY;
    this->dirtyMaxY = dirtyMaxY;
    colorBuffer.assign(pixelCount, glm::u8vec4(0, 0, 0, 255));
}

namespace
{
// 光源位于场景包围球外侧多远：正交投影的 near 平面必须为正，
// 取 2*半径 + 余量可以保证整个场景都在光源前方。
constexpr float SHADOW_LIGHT_DISTANCE_MARGIN = 1.0f;
// 正交投影在光源空间的 x/y 方向各留一点余量，避免顶点恰好落在边界上。
constexpr float SHADOW_ORTHO_PADDING = 0.5f;
// 深度方向的余量（加到 near/far 上）。
constexpr float SHADOW_DEPTH_PADDING = 1.0f;
// 法线越掠射，同一个纹素内表面的深度跨度越大，需要更大的偏移来避免 acne。
constexpr float SHADOW_BIAS_SLOPE_SCALE = 1.5f;
// 偏移上限（世界单位），避免极端掠射角下偏移过大导致阴影“脱离”物体。
constexpr float SHADOW_BIAS_MAX_WORLD = 0.08f;
} // 命名空间

void ShaderPass::GenerateShadowMaps(const std::vector<Light> &lights,
                                    const std::vector<std::array<Vertex, 3>> &sceneTriangles,
                                    const std::vector<std::array<Vertex, 3>> &casterTriangles)
{
    this->SHADOW_MAP_SIZE = std::max(SHADOW_MAP_SIZE, std::max(width, height));
    // 每帧都从零重建：场景（角色在旋转）和光源都可能变化，不能跨帧累积。
    // 复用已有的 ShadowMap 对象（保留 depth 的容量），避免每帧重新分配
    // SHADOW_MAP_SIZE^2 张深度图（2048 时是 16 MiB）。
    if (shadowMaps.size() != lights.size())
    {
        shadowMaps.assign(lights.size(), ShadowMap{});
    }
    else
    {
        for (ShadowMap& existingShadowMap : shadowMaps)
        {
            existingShadowMap.valid = false;
        }
    }
    if (sceneTriangles.empty())
    {
        return;
    }

    // 1) 场景的世界空间 AABB：方向光的正交投影按它拟合，保证所有可能投影/
    //    接收阴影的几何都落在阴影贴图范围内（AABB 是凸的，所有顶点在内部
    //    就意味着所有三角形都在内部，阴影光栅化阶段不需要再裁剪）。
    glm::vec3 boundsMin(std::numeric_limits<float>::max());
    glm::vec3 boundsMax(std::numeric_limits<float>::lowest());
    for (const std::array<Vertex, 3>& triangle : sceneTriangles)
    {
        for (const Vertex& vertex : triangle)
        {
            const glm::vec3 position(vertex.getPosition());
            boundsMin = glm::min(boundsMin, position);
            boundsMax = glm::max(boundsMax, position);
        }
    }

    const glm::vec3 sceneCenter = (boundsMin + boundsMax) * 0.5f;
    const float sceneRadius = glm::length(boundsMax - boundsMin) * 0.5f;
    if (sceneRadius <= 1e-6f)
    {
        return;
    }

    for (std::size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex)
    {
        const Light& light = lights[lightIndex];
        // 点光源 / 聚光灯的阴影需要 cube shadow map（6 张深度图），这里暂不实现。
        if (light.getType() != LightType::Directional)
        {
            continue;
        }

        glm::vec3 lightDirection = light.getDirection();

        // 2) 光源相机：从场景外沿光线方向“倒推”一个位置，看向场景中心。
        //    光线的上方向不能和光线方向平行，否则 lookAt 会退化。
        const glm::vec3 worldUp =
            (std::abs(glm::dot(lightDirection, glm::vec3(0.0f, 1.0f, 0.0f))) > 0.99f)
                ? glm::vec3(0.0f, 0.0f, 1.0f)
                : glm::vec3(0.0f, 1.0f, 0.0f);
        const float lightDistance = 2.0f * sceneRadius + SHADOW_LIGHT_DISTANCE_MARGIN;
        const glm::vec3 lightPosition = sceneCenter - lightDirection * lightDistance;
        const glm::mat4 lightView = glm::lookAt(lightPosition, sceneCenter, worldUp);

        // 3) 把 AABB 的 8 个角变换到光源视空间，求正交投影的左右上下和深度范围。
        glm::vec3 viewMin(std::numeric_limits<float>::max());
        glm::vec3 viewMax(std::numeric_limits<float>::lowest());
        for (int corner = 0; corner < 8; ++corner)
        {
            const glm::vec3 cornerPosition(
                (corner & 1) ? boundsMax.x : boundsMin.x,
                (corner & 2) ? boundsMax.y : boundsMin.y,
                (corner & 4) ? boundsMax.z : boundsMin.z);
            const glm::vec4 viewPosition = lightView * glm::vec4(cornerPosition, 1.0f);
            viewMin = glm::min(viewMin, glm::vec3(viewPosition));
            viewMax = glm::max(viewMax, glm::vec3(viewPosition));
        }
        // glm::lookAt 的视空间朝 -Z 看，所以点在视空间的 z 是负的，距离 = -z。
        const float nearPlane = std::max(0.01f, -viewMax.z - SHADOW_DEPTH_PADDING);
        const float farPlane = -viewMin.z + SHADOW_DEPTH_PADDING;
        const glm::mat4 lightOrtho = glm::ortho(
            viewMin.x - SHADOW_ORTHO_PADDING, viewMax.x + SHADOW_ORTHO_PADDING,
            viewMin.y - SHADOW_ORTHO_PADDING, viewMax.y + SHADOW_ORTHO_PADDING,
            nearPlane, farPlane);

        ShadowMap& shadowMap = shadowMaps[lightIndex];
        shadowMap.valid = true;
        shadowMap.size = SHADOW_MAP_SIZE;
        shadowMap.lightSpaceMatrix = lightOrtho * lightView;
        shadowMap.lightDirection = lightDirection;
        shadowMap.texelWorldSize =
            (std::max(viewMax.x - viewMin.x, viewMax.y - viewMin.y) + 2.0f * SHADOW_ORTHO_PADDING) /
            static_cast<float>(SHADOW_MAP_SIZE);
        shadowMap.depth.assign(static_cast<std::size_t>(SHADOW_MAP_SIZE) * SHADOW_MAP_SIZE,
                               std::numeric_limits<float>::max());

        if (!casterTriangles.empty())
        {
            RasterizeShadowMap(casterTriangles, shadowMap);
        }
    }
}

void ShaderPass::RasterizeShadowMap(const std::vector<std::array<Vertex, 3>> &triangles, ShadowMap &shadowMap) const
{
    const int size = shadowMap.size;
    const float halfSize = static_cast<float>(size) * 0.5f;
    const constexpr float texelDepthEpsilon = 1e-9f;

    for (const auto& triangle : triangles)
    {
        // 屏幕空间坐标 (x, y) 与沿光线方向的线性深度。
        std::array<glm::vec2, 3> screenPositions;
        std::array<float, 3> depths;
        bool hasPositiveW = true;

        for (int i = 0; i < 3; ++i)
        {
            const glm::vec4 worldPosition = triangle[i].getPosition();
            const glm::vec4 clipPosition = shadowMap.lightSpaceMatrix * worldPosition;
            const glm::vec3 ndc = glm::vec3(clipPosition);  //正交不需要透视除法

            // 视口变换：NDC [-1, 1] -> [0, size)。行方向与主光栅化器一致（+Y 朝上，行向下）。
            screenPositions[i] = glm::vec2(
                (ndc.x + 1.0f) * halfSize,
                (1.0f - ndc.y) * halfSize);
            // 正交投影下沿光线方向的深度与屏幕坐标都是世界位置的仿射函数，
            // 因此屏幕空间线性插值就是精确的深度。
            depths[i] = glm::dot(glm::vec3(worldPosition), shadowMap.lightDirection);
        }
        if (!hasPositiveW)
        {
            continue;
        }

        // 包围盒钳制到阴影贴图范围内。AABB 拟合保证所有顶点都在贴图内，
        // 这里只是对浮点误差做防御。
        const int minX = std::max(0, static_cast<int>(std::floor(std::min({ screenPositions[0].x, screenPositions[1].x, screenPositions[2].x }))));
        const int maxX = std::min(size - 1, static_cast<int>(std::ceil(std::max({ screenPositions[0].x, screenPositions[1].x, screenPositions[2].x }))));
        const int minY = std::max(0, static_cast<int>(std::floor(std::min({ screenPositions[0].y, screenPositions[1].y, screenPositions[2].y }))));
        const int maxY = std::min(size - 1, static_cast<int>(std::ceil(std::max({ screenPositions[0].y, screenPositions[1].y, screenPositions[2].y }))));
        if (minX > maxX || minY > maxY)
        {
            continue;
        }

        const float area = RasterizerUtils::EdgeFunction(screenPositions[0], screenPositions[1], screenPositions[2]);
        if (std::abs(area) < RasterizerUtils::EPSILON)
        {
            continue; // 退化（面积为零）的三角形。
        }
        const float invArea = 1.0f / area;

        for (int y = minY; y <= maxY; ++y)
        {
            for (int x = minX; x <= maxX; ++x)
            {
                // 在像素中心采样，而不是在像素角上。
                const glm::vec2 sample(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);

                const float w0 = RasterizerUtils::EdgeFunction(screenPositions[1], screenPositions[2], sample) * invArea;
                const float w1 = RasterizerUtils::EdgeFunction(screenPositions[2], screenPositions[0], sample) * invArea;
                const float w2 = RasterizerUtils::EdgeFunction(screenPositions[0], screenPositions[1], sample) * invArea;

                // 容差让恰好落在边上的像素归属于三角形。
                if (w0 < -RasterizerUtils::EPSILON || w1 < -RasterizerUtils::EPSILON || w2 < -RasterizerUtils::EPSILON)
                {
                    continue;
                }

                const float pixelDepth = w0 * depths[0] + w1 * depths[1] + w2 * depths[2];
                const std::size_t index =
                    static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x);
                // 平行光方向上的深度：越小越靠近光源。
                if (pixelDepth < shadowMap.depth[index] - texelDepthEpsilon)
                {
                    shadowMap.depth[index] = pixelDepth;
                }
            }
        }
    }
}

float ShaderPass::ComputeShadowFactor(const ShadowMap &shadowMap, const glm::vec3 &worldPosition, const glm::vec3 &worldNormal) const
{
    if (!shadowMap.valid || shadowMap.depth.empty())
    {
        return 1.0f;
    }

    // 世界位置 -> 光源裁剪空间 -> 阴影贴图 UV。
    const glm::vec4 clipPosition = shadowMap.lightSpaceMatrix * glm::vec4(worldPosition, 1.0f);
    if (clipPosition.w <= 1e-6f)
    {
        return 1.0f;
    }
    const glm::vec3 ndc = glm::vec3(clipPosition) / clipPosition.w;
    const glm::vec2 uv(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    // 场景 AABB 外的片元（理论上不存在）按受光处理。
    if (uv.x < 0.0f || uv.x >= 1.0f || uv.y < 0.0f || uv.y >= 1.0f)
    {
        return 1.0f;
    }

    // 深度偏移：正交投影下一颗纹素覆盖的世界尺寸 × 倾斜因子。
    // 表面越接近与光线平行（nDotL 越小），同一纹素内深度的跨度越大，需要更大的偏移。
    const glm::vec3 lightToSurface = -shadowMap.lightDirection;
    const float nDotL = std::max(glm::dot(worldNormal, lightToSurface), 0.0f);
    const float slope = std::sqrt(std::max(0.0f, 1.0f - nDotL * nDotL));
    const float slopeFactor = slope / std::max(nDotL, 0.2f);
    const float bias = std::min(shadowMap.texelWorldSize * (1.0f + SHADOW_BIAS_SLOPE_SCALE * slopeFactor),
                                SHADOW_BIAS_MAX_WORLD);

    // 片元沿光线方向的深度（偏移后）。阴影贴图里存的是遮挡物中离光源最近的那个深度，
    // 片元深度更小才说明它比遮挡物更靠近光源，即受光。
    const float fragmentDepth = glm::dot(worldPosition, shadowMap.lightDirection) - bias;

    // 3x3 PCF：在相邻纹素上重复比较，统计受光样本比例，柔和阴影边缘。
    const int size = shadowMap.size;
    const float invSize = 1.0f / static_cast<float>(size);
    int litSampleCount = 0;
    for (int offsetY = -1; offsetY <= 1; ++offsetY)
    {
        for (int offsetX = -1; offsetX <= 1; ++offsetX)
        {
            const float sampleU = uv.x + static_cast<float>(offsetX) * invSize;
            const float sampleV = uv.y + static_cast<float>(offsetY) * invSize;
            if (sampleU < 0.0f || sampleU >= 1.0f || sampleV < 0.0f || sampleV >= 1.0f)
            {
                ++litSampleCount; // 贴图边界外没有遮挡物，按受光处理。
                continue;
            }
            const int pixelX = std::min(size - 1, static_cast<int>(sampleU * static_cast<float>(size)));
            const int pixelY = std::min(size - 1, static_cast<int>(sampleV * static_cast<float>(size)));
            const float storedDepth =
                shadowMap.depth[static_cast<std::size_t>(pixelY) * static_cast<std::size_t>(size) +
                                static_cast<std::size_t>(pixelX)];
            if (fragmentDepth <= storedDepth)
            {
                ++litSampleCount;
            }
        }
    }
    return static_cast<float>(litSampleCount) / 9.0f;
}

