#include "Shader/ShaderPass.h"
#include "Color/Srgb.h"
#include "Texture/Environment.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

#include "Material/Material.h"
#include "Texture/Texture.h"
#include "Utility/PthreadPool.h"
#include "Utility/RenderCommon.h"


namespace Shadow = RenderCommon::Shadow;

namespace
{
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kInvPi = std::numbers::inv_pi_v<float>;

// GGX / Trowbridge-Reitz 法线分布函数 D(N, H, alpha)，alpha = roughness^2。
float DistributionGgx(float nDotH, float alpha)
{
    const float alpha2 = alpha * alpha;
    const float denom = nDotH * nDotH * (alpha2 - 1.0f) + 1.0f;
    return alpha2 / (kPi * denom * denom);
}

// Smith Schlick-GGX 单向几何遮蔽项（直接光 k = (roughness + 1)^2 / 8）。
float GeometrySchlickGgx(float nDotX, float k)
{
    return nDotX / (nDotX * (1.0f - k) + k);
}

// Smith 联合几何遮蔽项 G(N, V, L) = G1(N·V) * G1(N·L)。
float GeometrySmith(float nDotV, float nDotL, float k)
{
    return GeometrySchlickGgx(nDotV, k) * GeometrySchlickGgx(nDotL, k);
}

// Schlick 菲涅耳近似 F(H, V, F0)。
glm::vec3 FresnelSchlick(float cosTheta, const glm::vec3& f0)
{
    return f0 + (glm::vec3(1.0f) - f0) * RenderCommon::Pow5(1.0f - cosTheta);
}
} // namespace

void ShaderPass::GenerateShadowMaps(const std::vector<Light> &lights,
                                    const std::vector<ShadowCasterTriangle> &casterTriangles,
                                    bool comparePrevious)
{
    // 两组贴图交替写入，上一帧的深度和光源坐标仍可用于查询。
    shadowMapChanged.clear();
    if (comparePrevious)
    {
        previousShadowMaps.swap(shadowMaps);
        shadowMapChanged.resize(lights.size(), 0);
    }
    // 阴影贴图每帧重建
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
    const auto recordChanges = [&] {
        for (std::size_t i = 0; i < std::min(shadowMapChanged.size(), previousShadowMaps.size()); ++i)
        {
            const ShadowMap& current = shadowMaps[i];
            const ShadowMap& previous = previousShadowMaps[i];
            shadowMapChanged[i] = (current.valid || previous.valid) && current != previous;
        }
    };

    // 采样核只由常量决定，整个生命周期只建一次。
    if (!shadowKernelReady)
    {
        for (int rotationIndex = 0; rotationIndex < PCF_ROTATION_COUNT; ++rotationIndex)
        {
            const float rotation = 2.0f * Shadow::kPi * static_cast<float>(rotationIndex) /
                                   static_cast<float>(PCF_ROTATION_COUNT);
            const float rotationCos = std::cos(rotation);
            const float rotationSin = std::sin(rotation);
            for (int tap = 0; tap < PCF_TAP_COUNT; ++tap)
            {
                // Vogel 盘：半径按 sqrt 均匀分布，角度按黄金角递增，少数几个点就能比较均匀地
                // 铺满圆盘（比规则网格更不容易产生轴向条带）。
                const float angle = static_cast<float>(tap) * Shadow::kGoldenAngle;
                const float radius = Shadow::SHADOW_PCF_RADIUS_TEXELS *
                                     std::sqrt((static_cast<float>(tap) + 0.5f) /
                                               static_cast<float>(PCF_TAP_COUNT));
                const float offsetX = radius * std::cos(angle);
                const float offsetY = radius * std::sin(angle);
                shadowKernel[rotationIndex * PCF_TAP_COUNT + tap] =
                    glm::vec2(offsetX * rotationCos - offsetY * rotationSin,
                              offsetX * rotationSin + offsetY * rotationCos);
            }
        }
        shadowKernelReady = true;
    }

    // 没有投射体就不需要阴影贴图（阴影贴图保持无效 = 所有片元全受光）。
    if (casterTriangles.empty())
    {
        recordChanges();
        return;
    }

    // 1) 投射体的世界空间 AABB（竖直半高）+ 水平顶点质心。
    //    质心在绕 Y 轴自转时会跟着几何体一起转动（水平位置的均值是旋转协变的），
    //    所以「顶点到质心竖直轴的最大水平距离」是严格旋转不变量 —— 拟合区域的大小恒定，
    //    只有中心的整数纹素平移（texel snapping）会变，这是消除阴影边缘「游动」的关键。
    glm::vec3 boundsMin(std::numeric_limits<float>::max());
    glm::vec3 boundsMax(std::numeric_limits<float>::lowest());
    glm::dvec2 horizontalSum(0.0, 0.0);
    std::size_t vertexCount = 0;
    for (const ShadowCasterTriangle& triangle : casterTriangles)
    {
        for (const Vertex& vertex : triangle.vertices)
        {
            const glm::vec3 position(vertex.getPosition());
            boundsMin = glm::min(boundsMin, position);
            boundsMax = glm::max(boundsMax, position);
            horizontalSum.x += static_cast<double>(position.x);
            horizontalSum.y += static_cast<double>(position.z);
            ++vertexCount;
        }
    }
    const float halfHeight = (boundsMax.y - boundsMin.y) * 0.5f;
    const float centerY = (boundsMax.y + boundsMin.y) * 0.5f;
    const float centroidX = static_cast<float>(horizontalSum.x / static_cast<double>(vertexCount));
    const float centroidZ = static_cast<float>(horizontalSum.y / static_cast<double>(vertexCount));

    // 2) 水平半径：所有顶点到「质心竖直轴」的最大水平距离（旋转不变量）。
    float horizontalRadiusSquared = 0.0f;
    for (const ShadowCasterTriangle& triangle : casterTriangles)
    {
        for (const Vertex& vertex : triangle.vertices)
        {
            const glm::vec3 position(vertex.getPosition());
            const float offsetX = position.x - centroidX;
            const float offsetZ = position.z - centroidZ;
            horizontalRadiusSquared =
                std::max(horizontalRadiusSquared, offsetX * offsetX + offsetZ * offsetZ);
        }
    }
    const float horizontalRadius = std::sqrt(horizontalRadiusSquared);
    if (horizontalRadius <= 1e-6f && halfHeight <= 1e-6f)
    {
        recordChanges();
        return; // 退化成单点，投不出有面积的阴影。
    }
    const glm::vec3 fitCenter(centroidX, centerY, centroidZ);

    for (std::size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex)
    {
        const Light& light = lights[lightIndex];
        // 点光源 / 聚光灯的阴影需要 cube shadow map（6 张深度图），这里暂不实现。
        if (!light.enabled || light.getType() != LightType::Directional)
        {
            continue;
        }

        const glm::vec3 lightDirection = light.getDirection();
        // getDirection() 会归一化；方向为零向量时归一化结果是 NaN，用长度比较把它挡掉
        // （NaN 与任何数比较都为 false）。
        if (!(glm::length(lightDirection) > 0.5f))
        {
            continue;
        }

        // 3) 光源空间的水平基：axisX 水平、axisY 与光线方向和 axisX 都垂直。
        //    上方向和光线平行时换一个参考轴，避免叉乘退化。
        const glm::vec3 worldUp =
            (std::abs(glm::dot(lightDirection, glm::vec3(0.0f, 1.0f, 0.0f))) > 0.99f)
                ? glm::vec3(0.0f, 0.0f, 1.0f)
                : glm::vec3(0.0f, 1.0f, 0.0f);
        const glm::vec3 axisX = glm::normalize(glm::cross(worldUp, lightDirection));
        const glm::vec3 axisY = glm::cross(lightDirection, axisX); // 两个单位向量的叉乘，仍是单位向量

        // 4) 投射体在光源空间两个轴上的投影半宽。
        //    投射体被「半径 horizontalRadius 的圆柱 ∩ 竖直半高 halfHeight」包住。
        //    圆柱（圆盘截面）沿任意单位方向 d 的投影半宽 = rh*sqrt(dx^2+dz^2) + hh*|dy|，
        //    比用方柱（|dx|+|dz|）紧、更比外接球紧；而且两个分量都是旋转不变量。
        const float extentX = horizontalRadius * std::sqrt(
                                  axisX.x * axisX.x + axisX.z * axisX.z) + halfHeight * std::abs(axisX.y);
        const float extentY = horizontalRadius * std::sqrt(
                                  axisY.x * axisY.x + axisY.z * axisY.z) + halfHeight * std::abs(axisY.y);
        const float halfExtent = std::max(extentX, extentY);
        if (!(halfExtent > 1e-6f))
        {
            continue;
        }

        // 5) 正交区域：正方形、纹素各向同性，并在外侧留出 padding 个纹素的余量。
        //    H = extent + padding * texel，而 texel = 2H / size，解出 H：
        constexpr float sizeAsFloat = static_cast<float>(SHADOW_MAP_SIZE);
        const float paddedHalfExtent = halfExtent /
            (1.0f - 2.0f * static_cast<float>(Shadow::SHADOW_FIT_PADDING_TEXELS) / sizeAsFloat);
        const float texelWorldSize = 2.0f * paddedHalfExtent / sizeAsFloat;
        const float centerX = glm::dot(axisX, fitCenter);
        const float centerY = glm::dot(axisY, fitCenter);

        // texel snapping：区域的最小角对齐到纹素整数倍。相机/物体微动时贴图映射不变，
        // 只有跨过整数纹素边界时整体平移一个纹素（远小于一个屏幕像素）。
        const float regionMinX = std::floor((centerX - paddedHalfExtent) / texelWorldSize) * texelWorldSize;
        const float regionMinY = std::floor((centerY - paddedHalfExtent) / texelWorldSize) * texelWorldSize;

        // 6) 深度范围：沿光线方向的世界距离。用投射体 AABB 的 8 个角点求，
        //    dot 是线性的，AABB 角点给出的范围一定包含所有投射体，不需要再遍历三角形。
        float depthMin = std::numeric_limits<float>::max();
        float depthMax = std::numeric_limits<float>::lowest();
        for (int corner = 0; corner < 8; ++corner)
        {
            const glm::vec3 cornerPosition((corner & 1) ? boundsMax.x : boundsMin.x,
                                           (corner & 2) ? boundsMax.y : boundsMin.y,
                                           (corner & 4) ? boundsMax.z : boundsMin.z);
            const float cornerDepth = glm::dot(lightDirection, cornerPosition);
            depthMin = std::min(depthMin, cornerDepth);
            depthMax = std::max(depthMax, cornerDepth);
        }
        // 留一点余量：保证所有投射体深度都落在 [0, 65534] 里面，0xFFFF 只属于空纹素。
        // 接收者落到范围外会被截断到 0 或 65535，这两个极端在「更近 = 受光、更远 = 可能被挡」
        // 的比较语义下仍然正确，所以不需要让范围覆盖接收者（旧实现按整个场景 AABB 拟合，
        // 结果纹素被地面拖到 12.7 mm）。
        const float depthMargin = std::max(0.005f, 0.01f * (depthMax - depthMin));
        depthMin -= depthMargin;
        depthMax += depthMargin;
        const float depthScale = Shadow::SHADOW_DEPTH_QUANT_MAX / std::max(depthMax - depthMin, 1e-4f);

        ShadowMap& shadowMap = shadowMaps[lightIndex];
        shadowMap.valid = true;
        shadowMap.size = SHADOW_MAP_SIZE;
        shadowMap.lightDirection = lightDirection;
        shadowMap.texelAxisX = axisX / texelWorldSize;
        shadowMap.texelAxisY = axisY / texelWorldSize;
        shadowMap.texelOffset = glm::vec2(-regionMinX / texelWorldSize, -regionMinY / texelWorldSize);
        shadowMap.texelWorldSize = texelWorldSize;
        shadowMap.depthQuantScale = depthScale;
        shadowMap.depthQuantOffset = -depthMin * depthScale;


        // 7) 清空深度贴图。片元侧的 PCF 采样核可能落在贴图任意位置（接收者遍布整个区域），
        //    所以「只清光栅化脏矩形」是错的；这里用 0xFFFF 哨兵 + memset，2 MiB 的清零
        //    实测远低于整个深度 pass 的预算，比按脏矩形/帧标记换来的复杂度划算得多。
        const std::size_t texelCount = static_cast<std::size_t>(SHADOW_MAP_SIZE) * SHADOW_MAP_SIZE;
        if (shadowMap.depth.size() != texelCount)
        {
            shadowMap.depth.assign(texelCount, Shadow::SHADOW_EMPTY_DEPTH);
        }
        else
        {
            std::memset(shadowMap.depth.data(), 0xFF, texelCount * sizeof(std::uint16_t));
        }

        RasterizeShadowMap(casterTriangles, shadowMap);
    }

    recordChanges();
}

void ShaderPass::RasterizeShadowMap(const std::vector<ShadowCasterTriangle> &triangles, ShadowMap &shadowMap) const
{
    const int size = shadowMap.size;
    if (size <= 0 || shadowMap.depth.empty())
    {
        return;
    }

    std::uint16_t* const depthBuffer = shadowMap.depth.data();
    const glm::vec3& axisX = shadowMap.texelAxisX;
    const glm::vec3& axisY = shadowMap.texelAxisY;
    const glm::vec2& texelOffset = shadowMap.texelOffset;
    const glm::vec3& lightDirection = shadowMap.lightDirection;
    const float depthScale = shadowMap.depthQuantScale;
    const float depthOffset = shadowMap.depthQuantOffset;
    const int maxQuantized = static_cast<int>(Shadow::SHADOW_EMPTY_DEPTH) - 1;

    for (const ShadowCasterTriangle& caster : triangles)
    {
        const auto& triangle = caster.vertices;
        // 顶点的贴图坐标（纹素单位）+ 沿光线方向的世界深度。正交投影下两者都是世界坐标的
        // 仿射函数，所以三角形内部可以直接线性插值。
        std::array<glm::vec2, 3> positions;
        float depths[3];
        for (int i = 0; i < 3; ++i)
        {
            const glm::vec3 worldPosition(triangle[i].getPosition());
            positions[i] = glm::vec2(glm::dot(axisX, worldPosition) + texelOffset.x,
                                     glm::dot(axisY, worldPosition) + texelOffset.y);
            depths[i] = glm::dot(lightDirection, worldPosition);
        }

        // 行范围钳制到贴图内（拟合区域已经包住投射体，这里只处理浮点误差和贴图边界）。
        const int minY = std::max(0, static_cast<int>(std::floor(std::min({positions[0].y, positions[1].y, positions[2].y}))));
        const int maxY = std::min(size - 1, static_cast<int>(std::ceil(std::max({positions[0].y, positions[1].y, positions[2].y}))));
        if (minY > maxY)
        {
            continue;
        }

        // 有符号面积：退化判定 + 深度梯度的分母。
        const float area = RasterizerUtils::EdgeFunction(positions[0], positions[1], positions[2]);
        if (std::abs(area) < RasterizerUtils::EPSILON)
        {
            continue; // 退化（面积为零）的三角形投不出阴影。
        }
        const float inverseArea = 1.0f / area;

        // 深度在贴图空间是仿射函数：depth(x,y) = d0 + gradX*(x-x0) + gradY*(y-y0)。
        // 解 2x2 线性方程得到梯度，之后行内每个像素只需要一次加法。
        const float edgeX1 = positions[1].x - positions[0].x;
        const float edgeY1 = positions[1].y - positions[0].y;
        const float edgeX2 = positions[2].x - positions[0].x;
        const float edgeY2 = positions[2].y - positions[0].y;
        const float depthDelta1 = depths[1] - depths[0];
        const float depthDelta2 = depths[2] - depths[0];
        const float depthGradX = (depthDelta1 * edgeY2 - depthDelta2 * edgeY1) * inverseArea;
        const float depthGradY = (edgeX1 * depthDelta2 - edgeX2 * depthDelta1) * inverseArea;

        const Material* mask = caster.maskMaterial;
        const Texture2D* alphaTexture = mask ? mask->GetAlphaTexture() : nullptr;
        std::array<RasterizerUtils::TopLeftEdge, 3> edges;
        glm::vec2 uvDx(0.0f), uvDy(0.0f);
        float alphaLod = 0.0f;
        if (mask)
        {
            if (mask->GetOpacity() < mask->GetAlphaCutoff())
            {
                continue;
            }
            edges = RasterizerUtils::TopLeftEdges(positions, area);
            if (alphaTexture)
            {
                // 正交光源投影下 UV 梯度在三角形内保持恒定，单位为每个阴影纹素。
                const glm::vec2 uvDelta1 = triangle[1].getUv() - triangle[0].getUv();
                const glm::vec2 uvDelta2 = triangle[2].getUv() - triangle[0].getUv();
                uvDx = (uvDelta1 * edgeY2 - uvDelta2 * edgeY1) * inverseArea;
                uvDy = (uvDelta2 * edgeX1 - uvDelta1 * edgeX2) * inverseArea;
                alphaLod = alphaTexture->ComputeLod(uvDx, uvDy);
            }
        }

        const auto covers = [&](int x, int y) {
            if (!mask)
            {
                return true;
            }
            for (const auto& edge : edges)
            {
                if (!edge.Contains(edge.Evaluate(x + 0.5, y + 0.5)))
                {
                    return false;
                }
            }
            if (!alphaTexture)
            {
                return true;
            }
            const glm::vec2 offset = glm::vec2(x + 0.5f, y + 0.5f) - positions[0];
            const glm::vec2 uv = triangle[0].getUv() + uvDx * offset.x + uvDy * offset.y;
            return mask->ComputeAlpha(uv, alphaLod) >= mask->GetAlphaCutoff();
        };

        // 顶点按贴图 y 轴排序：A 最上、C 最下。这样三角形在每一行上的截面（与扫描线的交集）
        // 恰好夹在两条「活跃边」之间：上段是 A->B 与 A->C，下段是 B->C 与 A->C。
        int sortedIndex[3] = {0, 1, 2};
        if (positions[sortedIndex[1]].y < positions[sortedIndex[0]].y)
        {
            std::swap(sortedIndex[0], sortedIndex[1]);
        }
        if (positions[sortedIndex[2]].y < positions[sortedIndex[1]].y)
        {
            std::swap(sortedIndex[1], sortedIndex[2]);
        }
        if (positions[sortedIndex[1]].y < positions[sortedIndex[0]].y)
        {
            std::swap(sortedIndex[0], sortedIndex[1]);
        }
        const glm::vec2& vertexA = positions[sortedIndex[0]];
        const glm::vec2& vertexB = positions[sortedIndex[1]];
        const glm::vec2& vertexC = positions[sortedIndex[2]];
        // 水平边没有斜率（不会被扫描线穿过），用 0 占位；它对应的段会因为没有行而跳过。
        const float slopeAB = (vertexB.y != vertexA.y) ? (vertexB.x - vertexA.x) / (vertexB.y - vertexA.y) : 0.0f;
        const float slopeAC = (vertexC.y != vertexA.y) ? (vertexC.x - vertexA.x) / (vertexC.y - vertexA.y) : 0.0f;
        const float slopeBC = (vertexC.y != vertexB.y) ? (vertexC.x - vertexB.x) / (vertexC.y - vertexB.y) : 0.0f;

        // 两段分别扫描：每行只需要算出两条活跃边的 x（一次加法），取 min/max 就是这一行的
        // 覆盖率区间。像素中心在区间内就一定在三角形内（三角形是凸的，扫描线截面是线段），
        // 所以这里不再需要逐像素的边函数测试 —— 这是 raster 从 6+ms 降下来的关键。
        const int rowStart = std::max(minY, static_cast<int>(std::ceil(vertexA.y - 0.5f)));
        const int rowMiddle = std::min(maxY, static_cast<int>(std::floor(vertexB.y - 0.5f)));
        const int rowEnd = std::min(maxY, static_cast<int>(std::floor(vertexC.y - 0.5f)));
        const int lowerStart = std::max(rowStart, rowMiddle + 1);

        // 段的公共处理：edge1 / edge2 是两条活跃边，第一行 rowFirst 的 x 由直线方程算出，
        // 之后逐行累加斜率；深度锚点（x = 0.5 处）同样逐行累加 gradY。
        const auto rasterizeSpan = [&](const glm::vec2& edge1From, float slope1, const glm::vec2& edge2From,
                                       float slope2, int rowFirst, int rowLast)
        {
            if (rowFirst > rowLast)
            {
                return;
            }
            const float firstScanlineY = static_cast<float>(rowFirst) + 0.5f;
            float x1 = edge1From.x + (firstScanlineY - edge1From.y) * slope1;
            float x2 = edge2From.x + (firstScanlineY - edge2From.y) * slope2;
            float depthAtHalfX = depths[0] + depthGradX * (0.5f - positions[0].x) +
                                 depthGradY * (firstScanlineY - positions[0].y);
            for (int y = rowFirst; y <= rowLast; ++y)
            {
                // 两端各放宽 1e-4 个纹素，抵消共享边两侧的浮点差异，避免出现 1 像素的漏光针孔；
                // 只放宽浮点误差量级，不会把阴影画胖。
                const int rowMinX = std::max(0, static_cast<int>(std::ceil(std::min(x1, x2) - 0.5f - 1e-4f)));
                const int rowMaxX = std::min(size - 1, static_cast<int>(std::floor(std::max(x1, x2) - 0.5f + 1e-4f)));
                if (rowMinX <= rowMaxX)
                {
                    std::uint16_t* const row = depthBuffer + static_cast<std::size_t>(y) * static_cast<std::size_t>(size);
                    float pixelDepth = depthAtHalfX + depthGradX * static_cast<float>(rowMinX);
                    for (int x = rowMinX; x <= rowMaxX; ++x)
                    {
                        int quantized = static_cast<int>(pixelDepth * depthScale + depthOffset + 0.5f);
                        quantized = std::clamp(quantized, 0, maxQuantized);
                        if (quantized < static_cast<int>(row[x]) && covers(x, y))
                        {
                            row[x] = static_cast<std::uint16_t>(quantized);
                        }
                        pixelDepth += depthGradX;
                    }
                }
                x1 += slope1;
                x2 += slope2;
                depthAtHalfX += depthGradY;
            }
        };

        // 上段：A->B 与 A->C；下段：B->C 与 A->C（A->C 是贯穿整个三角形的那条边）。
        rasterizeSpan(vertexA, slopeAB, vertexA, slopeAC, rowStart, rowMiddle);
        rasterizeSpan(vertexB, slopeBC, vertexA, slopeAC, lowerStart, rowEnd);
    }
}

float ShaderPass::ComputeShadowFactor(const ShadowMap &shadowMap, const glm::vec3 &worldPosition,
                                      const glm::vec3 &worldNormal, float nDotL) const
{
    if (!shadowMap.valid || shadowMap.depth.empty())
    {
        return 1.0f;
    }

    constexpr float kernelRadius = Shadow::SHADOW_PCF_RADIUS_TEXELS;
    const float sizeAsFloat = static_cast<float>(shadowMap.size);
    const float outerLimit = sizeAsFloat - kernelRadius;

    // 1) 粗筛：先用「未偏移」的世界位置算纹素坐标。法线偏移最多把采样点移动
    //    Shadow::SHADOW_NORMAL_OFFSET_MAX_TEXELS 个纹素，把这个量算进边界里粗筛仍然保守。
    //    紧拟合之后地面上大部分片元落在这条路径上：两次 dot + 四个比较就返回，
    //    完全避开 sqrt / 除法 / 贴图采样 —— 这是查询固定开销的大头。
    constexpr float coarseMargin = Shadow::SHADOW_NORMAL_OFFSET_MAX_TEXELS + Shadow::SHADOW_PCF_RADIUS_TEXELS;
    const float coarseX = glm::dot(shadowMap.texelAxisX, worldPosition) + shadowMap.texelOffset.x;
    const float coarseY = glm::dot(shadowMap.texelAxisY, worldPosition) + shadowMap.texelOffset.y;
    if (coarseX < -coarseMargin || coarseY < -coarseMargin ||
        coarseX >= sizeAsFloat + coarseMargin || coarseY >= sizeAsFloat + coarseMargin)
    {
        return 1.0f;
    }

    // 2) 法线偏移（normal offset）：把采样点沿表面法线推出一小段。
    //    同一个纹素覆盖的表面在光线方向上有一段深度跨度，掠射角下这段跨度会变成
    //    self-shadow acne；沿法线推出去正好补偿这段跨度，而且不像纯深度 bias 那样在
    //    接触处（鞋底/脚踝）留下明显的 peter-panning。
    const float slope = std::sqrt(std::max(0.0f, 1.0f - nDotL * nDotL));
    const float slopeFactor = slope * (1.0f / std::max(nDotL, 0.05f)); // = tan(入射角)
    const float normalOffset = std::min(
        (Shadow::SHADOW_NORMAL_OFFSET_TEXELS + Shadow::SHADOW_NORMAL_OFFSET_SLOPE_TEXELS * slopeFactor) *
            shadowMap.texelWorldSize,
        Shadow::SHADOW_NORMAL_OFFSET_MAX_TEXELS * shadowMap.texelWorldSize);
    const glm::vec3 samplePosition = worldPosition + worldNormal * normalOffset;

    // 3) 偏移后的贴图纹素坐标（再两次 dot）。
    const float texelX = glm::dot(shadowMap.texelAxisX, samplePosition) + shadowMap.texelOffset.x;
    const float texelY = glm::dot(shadowMap.texelAxisY, samplePosition) + shadowMap.texelOffset.y;

    // 4) 精确的贴图内判定：拟合区域只包住投射体，投影体之外的点不可能被挡住。
    //    边界再留一个采样核半径 —— 拟合时留的 padding 保证这一圈必然是空纹素，
    //    于是这里提前返回不会漏光，同时让下面的每个 tap 都省掉边界判断。
    if (texelX < kernelRadius || texelY < kernelRadius || texelX >= outerLimit || texelY >= outerLimit)
    {
        return 1.0f;
    }

    // 4) 片元深度（偏移后）量化成和贴图同一尺度：先转成整数，后续每个 tap 只做整数比较。
    const float fragmentDepth =
        glm::dot(shadowMap.lightDirection, samplePosition) - Shadow::SHADOW_DEPTH_BIAS_TEXELS * shadowMap.texelWorldSize;
    int fragmentQuantized =
        static_cast<int>(fragmentDepth * shadowMap.depthQuantScale + shadowMap.depthQuantOffset + 0.5f);
    fragmentQuantized = std::clamp(fragmentQuantized, 0, static_cast<int>(Shadow::SHADOW_EMPTY_DEPTH));

    // 5) 自阴影快速路径：先读中心纹素。若中心里存的遮挡物深度与片元自身深度只差几个
    //    纹素，说明这个片元就在投射体自己的表面上（自阴影），此时遮挡距离只有几毫米、
    //    半影不到一个屏幕像素，用一个 tap 的硬比较和 PCF 看不出差别，但能省掉 7 个 tap
    //    和随之而来的 cache miss —— 屏幕里角色自身片元占满可能被查询片元的多数。
    //    地面等「外阴影」的深度差是几十到几百个纹素，不会被误判进这条路径。
    const int size = shadowMap.size;
    const int centerX = static_cast<int>(texelX);
    const int centerY = static_cast<int>(texelY);
    const std::uint16_t* const depthBuffer = shadowMap.depth.data();
    const int centerStoredDepth =
        static_cast<int>(depthBuffer[static_cast<std::size_t>(centerY) * static_cast<std::size_t>(size) +
                                    static_cast<std::size_t>(centerX)]);
    const int selfShadowThreshold = static_cast<int>(
        Shadow::SHADOW_SELF_SHADOW_TEXELS * shadowMap.texelWorldSize * shadowMap.depthQuantScale + 0.5f);
    if (centerStoredDepth != static_cast<int>(Shadow::SHADOW_EMPTY_DEPTH) &&
        std::abs(fragmentQuantized - centerStoredDepth) <= selfShadowThreshold)
    {
        return (fragmentQuantized <= centerStoredDepth) ? 1.0f : 0.0f;
    }

    // 6) PCF：按像素挑一个预旋转核（用纹素坐标哈希，图案跟着贴图走，相机移动时不爬），
    //    对采样点做「片元深度 <= 遮挡物深度 = 受光」的硬比较并求平均。
    //    中心已经钳在内圈，所以采样点一定落在 [0, size) 内，不需要逐 tap 判边界。
    const std::uint32_t rotationIndex =
        ((static_cast<std::uint32_t>(centerX) * 73856093u) ^
         (static_cast<std::uint32_t>(centerY) * 19349663u)) &
        (static_cast<std::uint32_t>(PCF_ROTATION_COUNT) - 1u);
    const glm::vec2* const kernel = shadowKernel.data() + rotationIndex * PCF_TAP_COUNT;

    int litSampleCount = 0;
    for (int tap = 0; tap < PCF_TAP_COUNT; ++tap)
    {
        const int sampleX = static_cast<int>(texelX + kernel[tap].x);
        const int sampleY = static_cast<int>(texelY + kernel[tap].y);
        const int storedDepth =
            static_cast<int>(depthBuffer[static_cast<std::size_t>(sampleY) * static_cast<std::size_t>(size) + sampleX]);
        litSampleCount += (fragmentQuantized <= storedDepth) ? 1 : 0;
    }
    return static_cast<float>(litSampleCount) * (1.0f / static_cast<float>(PCF_TAP_COUNT));
}

void ShaderPass::Shade(const Rasterizer& rasterizer, const std::vector<Light>& lights,
    const glm::vec3& cameraPosition, const WorldLightConfig& lightConfig, PthreadPool& workers,
    const Environment* environment)
{
    rectangles.clear();
    if (std::ranges::any_of(lights, [](const Light& l) { return l.getType() == LightType::RectArea && l.enabled; }))
    {
        rectangles.reserve(lights.size());
        for (const Light& light : lights) rectangles.push_back(Ltc::Prepare(light));
    }
    const bool hasBlend = rasterizer.HasBlendTriangles();
    blendCoverage.assign(hasBlend ? colorBuffer.size() : 0, 0);
    blendBandBounds.assign(hasBlend ? rasterizer.GetFragmentBandCount() : 0,
                           glm::ivec4(rasterizer.GetWidth(), -1, rasterizer.GetHeight(), -1));
    if (hasBlend)
    {
        blendScratch.resize(std::max(std::size_t(1), workers.GetWorkerCount()));
    }
    // 调用方只在至少一个 IBL 分量可用时传入环境。
    if (environment)
    {
        workers.Run(rasterizer.GetFragmentBandCount(), [&](std::size_t band) {
            ShadeBand<true>(rasterizer, band, lights, cameraPosition, lightConfig, environment, workers);
        });
    }
    else
    {
        workers.Run(rasterizer.GetFragmentBandCount(), [&](std::size_t band) {
            ShadeBand<false>(rasterizer, band, lights, cameraPosition, lightConfig, environment, workers);
        });
    }
}

template<bool UseIbl>
void ShaderPass::ShadeBand(const Rasterizer& rasterizer, std::size_t band,
    const std::vector<Light>& lights, const glm::vec3& cameraPosition,
    const WorldLightConfig& lightConfig, const Environment* environment, const PthreadPool& workers)
{
    const glm::vec3 environmentTerm = environment ?
        environment->EnvironmentColor.getLinearColor() * environment->EnvironmentIntensity : glm::vec3(0.0f);
    const bool trackShadowChanges = !shadowChanges.empty();
    const auto shadeOpaque = [&](const auto& fragment) {
        return ShadeFragment<UseIbl>(fragment.second, lights, cameraPosition, lightConfig, environment,
            environmentTerm, trackShadowChanges ? &shadowChanges[fragment.first] : nullptr);
    };
    const auto& opaqueFragments = rasterizer.GetFragments(band);
    auto opaque = opaqueFragments.begin();
    if (rasterizer.BandHasBlendTriangles(band))
    {
        // 同一个带独占其像素，下一带可以复用当前线程的收集空间。
        auto& [heads, hits, sorted] = blendScratch[workers.GetCurrentWorkerIndex()];
        rasterizer.CollectBlendHits(band, heads, hits);
        const int width = rasterizer.GetWidth();
        const std::size_t firstPixel = band * RenderCommon::Rasterizer::RowsPerBand * width;
        glm::ivec4& bounds = blendBandBounds[band];
        const std::size_t pixelCount = hits.empty() ? 0 : heads.size();
        for (std::size_t pixel = 0; pixel < pixelCount; ++pixel)
        {
            if (heads[pixel] == Rasterizer::NO_BLEND_HIT)
            {
                continue;
            }
            const std::size_t index = firstPixel + pixel;
            const int x = static_cast<int>(pixel % width);
            const int y = static_cast<int>(index / width);
            // 先确保所有不透明片元都已经合成到 colorBuffer 里，避免后续 blend 时覆盖它们。
            while (opaque != opaqueFragments.end() && opaque->first < index)
            {
                colorBuffer[opaque->first] = Srgb::EncodePixel(shadeOpaque(*opaque));
                ++opaque;
            }
            glm::vec3 color;
            if (opaque != opaqueFragments.end() && opaque->first == index)
            {
                color = shadeOpaque(*opaque);
                ++opaque;
            }
            else
            {
                const glm::u8vec4 background = colorBuffer[index];
                color = {Srgb::Decode(background.r), Srgb::Decode(background.g), Srgb::Decode(background.b)};
            }

            sorted.clear();
            for (std::uint32_t hit = heads[pixel]; hit != Rasterizer::NO_BLEND_HIT; hit = hits[hit].next)
            {
                sorted.push_back(hit);
            }
            std::sort(sorted.begin(), sorted.end(), [&](std::uint32_t left, std::uint32_t right) {
                const auto& a = hits[left];
                const auto& b = hits[right];
                // 远层先合成；等深时先提交的三角形最后合成，位于最前方。
                return a.depth == b.depth ? a.triangle > b.triangle : a.depth > b.depth;
            });
            for (const std::uint32_t hitIndex : sorted)
            {
                const auto& hit = hits[hitIndex];
                const Fragment fragment = rasterizer.GetBlendFragment(hit.triangle, x, y);
                const glm::vec3 source = ShadeFragment<UseIbl>(fragment, lights, cameraPosition, lightConfig,
                    environment, environmentTerm, nullptr);
                color = source * hit.alpha + color * (1.0f - hit.alpha);
            }
            colorBuffer[index] = Srgb::EncodePixel(color);
            blendCoverage[index] = 1;
            bounds.x = std::min(bounds.x, x);
            bounds.y = std::max(bounds.y, x);
            bounds.z = std::min(bounds.z, y);
            bounds.w = std::max(bounds.w, y);
        }
    }
    for (; opaque != opaqueFragments.end(); ++opaque)
    {
        colorBuffer[opaque->first] = Srgb::EncodePixel(shadeOpaque(*opaque));
    }
}

template<bool UseIbl>
glm::vec3 ShaderPass::ShadeFragment(const Fragment& fragment, const std::vector<Light>& lights,
    const glm::vec3& cameraPosition, const WorldLightConfig& lightConfig,
    const Environment* environment, const glm::vec3& environmentTerm, std::uint8_t* shadowChange) const
{
    const Material* material = fragment.getMaterial();
    const glm::vec3 position = glm::vec3(fragment.getWorldPosition());

    const auto [albedo, ambientColor, emissive] = material
        ? material->ComputeColors(fragment.getUv(), fragment.getUvLod())
        : MaterialColors{fragment.getColor().getLinearColor(), glm::vec3(0.0f), glm::vec3(0.0f)};
    const glm::vec3 baseColor = glm::clamp(albedo, 0.0f, 1.0f);
    const glm::vec3 normal    = glm::normalize(fragment.getWorldNormal());
    const glm::vec3 viewDir   = glm::normalize(cameraPosition - position);
    const float metallic      = std::clamp(material ? material->GetMetallic() : Material::DefaultMetallic, 0.0f, 1.0f);
    const float roughness     = std::clamp(material ? material->GetRoughness() : Material::DefaultRoughness, 0.0f, 1.0f);

    // 直接光 Cook-Torrance PBR 预计算项（GGX 法线分布 + Smith Schlick-GGX 几何项 + Schlick 菲涅耳）。
    const float nDotV = std::max(glm::dot(normal, viewDir), 1e-4f);
    const float directRoughness = std::max(roughness, RenderCommon::Material::MinRoughness);
    const float alpha = directRoughness * directRoughness;
    const float kDirect = (directRoughness + 1.0f) * (directRoughness + 1.0f) * 0.125f;
    const glm::vec3 f0 = glm::mix(glm::vec3(RenderCommon::Environment::DielectricReflectance), baseColor, metallic);

    // 直接光：遍历所有非区域光源，计算漫反射 + 镜面高光。
    glm::vec3 directLight(0.0f);
    float directLightWeight = 0.0f;
    float changedLightWeight = 0.0f;
    for (std::size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex)
    {
        const Light& light = lights[lightIndex];
        if (!light.enabled || light.getType() == LightType::RectArea) continue;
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
            // 点光源 / 聚光灯：按位置差计算方向，并做物理平方反比 1/d^2 衰减
            // （聚光灯的锥形限制尚未实现，暂时按点光源处理）。
            const glm::vec3 toLight = glm::vec3(light.GetPosition()) - position;
            const float distanceSquared = glm::dot(toLight, toLight);
            const float distance = std::sqrt(std::max(distanceSquared, 1e-8f));
            lightDir = toLight / distance;
            attenuation = light.getIntensity() / std::max(distanceSquared, 1e-4f);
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
            // nDotL 已经算过，直接传进去省一次 dot。
            visibility = ComputeShadowFactor(shadowMaps[lightIndex], position, normal, nDotL);
        }
        if (shadowChange)
        {
            // 多盏灯按其未遮挡的入射光加权，避免一盏弱光的阴影主导历史判断。
            const float lightWeight = nDotL * attenuation * RenderCommon::Luminance(lightColor);
            directLightWeight += lightWeight;
            if (shadowMapChanged[lightIndex])
            {
                const ShadowMap& previous = previousShadowMaps[lightIndex];
                const float previousNDotL = glm::dot(normal, -previous.lightDirection);
                // 在同一接收点比较两张贴图，投影抖动不会改变两次查询的位置。
                const float previousVisibility = previousNDotL > 0.0f
                    ? ComputeShadowFactor(previous, position, normal, previousNDotL) : 1.0f;
                changedLightWeight += lightWeight * std::abs(visibility - previousVisibility);
            }
        }

        // Cook-Torrance 微表面 BRDF：漫反射 (1 - F)(1 - metallic) * albedo / pi + 镜面 D * G * F / (4 (N·V)(N·L))。
        const glm::vec3 halfSum = lightDir + viewDir;
        const float halfLenSq = glm::dot(halfSum, halfSum);
        const glm::vec3 halfVector = halfLenSq > 1e-8f ? halfSum * (1.0f / std::sqrt(halfLenSq)) : normal;
        const float nDotH = std::max(glm::dot(normal, halfVector), 0.0f);
        const float hDotV = std::clamp(glm::dot(halfVector, viewDir), 0.0f, 1.0f);

        const float ndf = DistributionGgx(nDotH, alpha);
        const float geometry = GeometrySmith(nDotV, nDotL, kDirect);
        const glm::vec3 fresnel = FresnelSchlick(hDotV, f0);

        const glm::vec3 specular = (ndf * geometry * fresnel) / std::max(4.0f * nDotV * nDotL, 1e-6f);
        const glm::vec3 kD = (glm::vec3(1.0f) - fresnel) * (1.0f - metallic);
        const glm::vec3 diffuse = kD * baseColor * kInvPi;

        const glm::vec3 radiance = lightColor * (attenuation * visibility);
        directLight += (diffuse + specular) * radiance * nDotL;
    }
    if (shadowChange && directLightWeight > 0.0f)
    {
        const float change = std::clamp(changedLightWeight / directLightWeight, 0.0f, 1.0f);
        *shadowChange = static_cast<std::uint8_t>(change * 255.0f + 0.5f);
    }

    glm::vec3 ambientTerm(0.0f);
    if constexpr (UseIbl)
    {
        ambientTerm = environment->Shade(normal, viewDir, roughness, ambientColor, metallic) * lightConfig.IblIntensity;
    }
    else
    {
        ambientTerm = ambientColor * environmentTerm;
    }
    glm::vec3 result = ambientTerm + directLight + emissive;
    if (!rectangles.empty())
    {
        result += Ltc::Evaluate(rectangles, position, normal, viewDir, baseColor, roughness, metallic);
    }
    return result;
}

namespace
{
struct FxaaEndpoint
{
    int distance = 0;
    float lumaDelta = 0.0f;
};

FxaaEndpoint FindFxaaEndpoint(const float* center, const float* across,
    std::ptrdiff_t step, int limit, float edgeLuma, float threshold)
{
    for (int distance = 1; distance <= limit; ++distance)
    {
        const std::ptrdiff_t offset = step * distance;
        // 搜索位置在边缘两侧像素的正中，亮度由这两个像素等权插值得到。
        const float delta = 0.5f * (center[offset] + across[offset]) - edgeLuma;
        if (std::abs(delta) >= threshold)
        {
            return {distance, delta};
        }
    }
    return {};
}
} // namespace

void ShaderPass::ApplyFxaa(const Rasterizer& rasterizer, PthreadPool& workers)
{
    namespace Fxaa = RenderCommon::Fxaa;
    const int width = rasterizer.GetWidth();
    const int height = rasterizer.GetHeight();
    int minX = rasterizer.dirtyMinX;
    int maxX = rasterizer.dirtyMaxX;
    int minY = rasterizer.dirtyMinY;
    int maxY = rasterizer.dirtyMaxY;
    for (const glm::ivec4& bounds : blendBandBounds)
    {
        minX = std::min(minX, bounds.x);
        maxX = std::max(maxX, bounds.y);
        minY = std::min(minY, bounds.z);
        maxY = std::max(maxY, bounds.w);
    }
    if (maxX < minX || maxY < minY)
    {
        return;
    }

    const int scanMinX = std::max(0, minX - 1);
    const int scanMaxX = std::min(width - 1, maxX + 1);
    const int scanMinY = std::max(0, minY - 1);
    const int scanMaxY = std::min(height - 1, maxY + 1);
    if (scanMinX > scanMaxX || scanMinY > scanMaxY)
    {
        return;
    }

    // 写入区域只扩一像素。搜索沿一个轴走最多八格，并跨另一个轴读相邻像素。
    constexpr int readPadding = Fxaa::SearchRadius;
    const int lumaMinX = std::max(0, scanMinX - readPadding);
    const int lumaMaxX = std::min(width - 1, scanMaxX + readPadding);
    const int lumaMinY = std::max(0, scanMinY - readPadding);
    const int lumaMaxY = std::min(height - 1, scanMaxY + readPadding);
    const std::size_t rowStride = static_cast<std::size_t>(width);
    aaSamples.resize(colorBuffer.size());
    aaResult.resize(colorBuffer.size());

    workers.RunRanges(lumaMaxY - lumaMinY + 1, Fxaa::RowsPerTask, [&](std::size_t begin, std::size_t end) {
        for (int y = lumaMinY + static_cast<int>(begin); y < lumaMinY + static_cast<int>(end); ++y)
        {
            const std::size_t rowStart = y * rowStride;
            for (int x = lumaMinX; x <= lumaMaxX; ++x)
            {
                const glm::u8vec4& color = colorBuffer[rowStart + x];
                aaSamples[rowStart + x] = 0.299f * color.r + 0.587f * color.g + 0.114f * color.b;
            }
        }
    });

    workers.RunRanges(scanMaxY - scanMinY + 1, Fxaa::RowsPerTask, [&](std::size_t begin, std::size_t end) {
        for (int y = scanMinY + static_cast<int>(begin); y < scanMinY + static_cast<int>(end); ++y)
        {
            const std::size_t row = y * rowStride;
            const std::size_t north = std::max(y - 1, 0) * rowStride;
            const std::size_t south = std::min(y + 1, height - 1) * rowStride;
            std::copy_n(colorBuffer.data() + row + scanMinX,
                        scanMaxX - scanMinX + 1, aaResult.data() + row + scanMinX);

            for (int x = scanMinX; x <= scanMaxX; ++x)
            {
                const int west = std::max(x - 1, 0);
                const int east = std::min(x + 1, width - 1);
                const std::size_t index = row + x;
                const float lumaM = aaSamples[index];
                const float lumaN = aaSamples[north + x];
                const float lumaS = aaSamples[south + x];
                const float lumaW = aaSamples[row + west];
                const float lumaE = aaSamples[row + east];

                const float lumaMin = std::min({lumaM, lumaN, lumaS, lumaW, lumaE});
                const float lumaMax = std::max({lumaM, lumaN, lumaS, lumaW, lumaE});
                const float range = lumaMax - lumaMin;
                if (range < std::max(Fxaa::MinimumContrast, lumaMax * Fxaa::RelativeContrast))
                {
                    continue;
                }

                const float lumaNW = aaSamples[north + west];
                const float lumaNE = aaSamples[north + east];
                const float lumaSW = aaSamples[south + west];
                const float lumaSE = aaSamples[south + east];

                // 中间的二阶差分权重加倍，覆盖穿过当前像素中心的单像素线。
                const float edgeH = 2.0f * std::abs(lumaN + lumaS - 2.0f * lumaM)
                    + std::abs(lumaNW + lumaSW - 2.0f * lumaW)
                    + std::abs(lumaNE + lumaSE - 2.0f * lumaE);
                const float edgeV = 2.0f * std::abs(lumaW + lumaE - 2.0f * lumaM)
                    + std::abs(lumaNW + lumaNE - 2.0f * lumaN)
                    + std::abs(lumaSW + lumaSE - 2.0f * lumaS);

                // 平分时选择水平。水平边缘沿 x 搜索、沿 y 取样，垂直边缘则交换两根轴。
                const bool horizontal = edgeH >= edgeV;

                // 水平边缘的法向是上、下，垂直边缘的法向是左、右。
                // delta 是邻居亮度减中心亮度，因此保留了两侧各自的亮暗方向。
                const float negativeDelta = (horizontal ? lumaN : lumaW) - lumaM;
                const float positiveDelta = (horizontal ? lumaS : lumaE) - lumaM;
                // 绝对值只用于比较梯度大小。带符号的 delta 还要用于判断细线。
                const float negativeGradient = std::abs(negativeDelta);
                const float positiveGradient = std::abs(positiveDelta);
                const std::size_t negative = horizontal ? north + x : row + west;
                const std::size_t positive = horizontal ? south + x : row + east;
                const float gradient = std::max(negativeGradient, positiveGradient);
                // across 选梯度更强的一侧。两侧一样强时，固定取负向邻居作为配对。
                const std::size_t across = negativeGradient >= positiveGradient ? negative : positive;
                float edgeOffset = 0.0f;
                // 细线两侧都有同号强梯度，单侧偏移会把线推向其中一侧。
                const bool thinFeature = (negativeDelta < 0.0f) == (positiveDelta < 0.0f)
                    && std::min(negativeGradient, positiveGradient) >= gradient * Fxaa::ThinFeatureGradientRatio;
                if (gradient > 0.0f && !thinFeature)
                {
                    // 中心和强梯度邻居的亮度均值是基准 edgeLuma。
                    // 搜索中相对于该基准的变化达到强梯度的四分之一时，才算端点。
                    const float edgeLuma = 0.5f * (lumaM + aaSamples[across]);
                    const float threshold = gradient * Fxaa::EndpointGradient;
                    const std::ptrdiff_t step = horizontal ? 1 : width;
                    const int position = horizontal ? x : y;
                    const int extent = horizontal ? width : height;
                    const auto* luma = aaSamples.data();
                    const auto first = FindFxaaEndpoint(luma + index, luma + across, -step,
                        std::min(Fxaa::SearchRadius, position), edgeLuma, threshold);
                    // 缺少任一端点时无法估计边缘长度，保留亚像素混合。
                    if (first.distance != 0)
                    {
                        const auto last = FindFxaaEndpoint(luma + index, luma + across, step,
                            std::min(Fxaa::SearchRadius, extent - 1 - position), edgeLuma, threshold);
                        if (last.distance != 0 && first.distance != last.distance)
                        {
                            const auto& nearest = first.distance < last.distance ? first : last;
                            if ((nearest.lumaDelta < 0.0f) != (lumaM < edgeLuma))
                            {
                                edgeOffset = 0.5f - static_cast<float>(nearest.distance)
                                    / (first.distance + last.distance);
                            }
                        }
                    }
                }

                const float neighborhood = (2.0f * (lumaN + lumaS + lumaW + lumaE)
                    + lumaNW + lumaNE + lumaSW + lumaSE) / 12.0f;
                // 用邻域均值偏离中心的程度估计高频变化，再除以 range 并限制到 1。
                const float subpixel = std::min(1.0f, std::abs(neighborhood - lumaM) / range);
                const float smooth = subpixel * subpixel * (3.0f - 2.0f * subpixel);
                const float subpixelBlend = Fxaa::MaxSubpixelBlend * smooth * smooth;
                if (edgeOffset == 0.0f && subpixelBlend == 0.0f)
                {
                    continue;
                }

                // 仅沿边缘法向偏移，双线性采样在切向上的小数部分为零。
                const glm::u8vec4& center = colorBuffer[index];
                const glm::vec3 centerRgb(center);
                const glm::vec3 edgeRgb = centerRgb + (glm::vec3(colorBuffer[across]) - centerRgb) * edgeOffset;
                const glm::vec3 subpixelRgb =
                    (glm::vec3(colorBuffer[negative]) + glm::vec3(colorBuffer[positive])) * 0.5f;
                const glm::vec3 result = edgeRgb + (subpixelRgb - edgeRgb) * subpixelBlend;
                aaResult[index] = glm::u8vec4(glm::u8vec3(result + 0.5f), center.a);
            }
        }
    });

    workers.RunRanges(scanMaxY - scanMinY + 1, Fxaa::RowsPerTask, [&](std::size_t begin, std::size_t end) {
        for (int y = scanMinY + static_cast<int>(begin); y < scanMinY + static_cast<int>(end); ++y)
        {
            const std::size_t start = y * rowStride + scanMinX;
            std::copy_n(aaResult.data() + start, scanMaxX - scanMinX + 1, colorBuffer.data() + start);
        }
    });
}

void ShaderPass::BeginFrame(int width, int height, std::span<const glm::u8vec4> background)
{
    const std::size_t pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    const bool hasShadowChanges = std::ranges::any_of(shadowMapChanged,
        [](std::uint8_t changed) { return changed != 0; });
    shadowChanges.assign(hasShadowChanges ? pixelCount : 0, 0);
    if (background.size() == pixelCount)
    {
        colorBuffer.assign(background.begin(), background.end());
    }
    else
    {
        colorBuffer.assign(pixelCount, glm::u8vec4(0, 0, 0, 255));
    }
}
