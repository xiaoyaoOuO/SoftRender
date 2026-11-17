#include "Rasterizer/Rasterizer.h"
#include "Material/Material.h"
#include "Texture/Texture.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

Rasterizer::Rasterizer() : Rasterizer(1, 1)
{
}

Rasterizer::Rasterizer(int width, int height)
{
    Resize(width, height);
}

Rasterizer::~Rasterizer()
{
}

void Rasterizer::Resize(int newWidth, int newHeight)
{
    // 尺寸为零的帧缓冲无法渲染。
    width = std::max(newWidth, 1);
    height = std::max(newHeight, 1);

    const std::size_t pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    colorBuffer.assign(pixelCount, glm::u8vec4(0, 0, 0, 255));
    depthBuffer.assign(pixelCount, RasterizerUtils::MAX_DEPTH);
    // 尺寸变化后旧的片段坐标已失效，一并丢弃。
    fragments.clear();
    // 一帧通常只有约 10% 像素有片元：预分配容量避免每帧 9 万次扩容。
    fragments.reserve(pixelCount / 6 + 1024);
    fragmentSlot.assign(pixelCount, RasterizerUtils::NO_FRAGMENT);
    // 后处理缓冲随帧缓冲尺寸重新分配（之后每帧复用，不再堆分配）。
    aaSamples.assign(pixelCount, 0.0f);
    aaResult.assign(pixelCount, glm::u8vec4(0, 0, 0, 255));
    ResetDirtyBounds();
}

void Rasterizer::ResetDirtyBounds()
{
    dirtyMinX = width;
    dirtyMaxX = -1;
    dirtyMinY = height;
    dirtyMaxY = -1;
}

void Rasterizer::Clear(const Color& color)
{
    const std::size_t pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (colorBuffer.size() != pixelCount || depthBuffer.size() != pixelCount)
    {
        Resize(width, height);
    }

    std::fill(colorBuffer.begin(), colorBuffer.end(), color.getPixelColor(ColorFormat::RGBA8888));
    std::fill(depthBuffer.begin(), depthBuffer.end(), RasterizerUtils::MAX_DEPTH);

    fragments.clear();
    std::fill(fragmentSlot.begin(), fragmentSlot.end(), RasterizerUtils::NO_FRAGMENT);
    ResetDirtyBounds();
}

void Rasterizer::Rasterize(const std::vector<std::array<VertexOut, 3>> &triangles)
{
    const float halfWidth = static_cast<float>(width) * 0.5f;
    const float halfHeight = static_cast<float>(height) * 0.5f;

    for (const auto& triangle : triangles)
    {
        // 屏幕空间坐标 (x, y)、用于插值的 NDC 深度、顶点颜色以及世界空间法线。
        std::array<glm::vec2, 3> screenPositions;
        std::array<float, 3> depths;
        std::array<Color, 3> colors;

        // 简单的裁剪替代方案：只要有一个顶点位于 NDC 立方体之外，整个三角形就被丢弃
        bool isOutside = IsOutsideScreen(triangle);
        if (isOutside)
        {
            continue;
        }

        // 视口变换：NDC [-1, 1] -> 像素坐标 [0, width) x [0, height)。
        // NDC 的 +Y 向上，而帧缓冲的行向下，因此需要翻转 Y。
        for (int i = 0; i < 3; ++i)
        {
            const glm::vec4& ndc = triangle[i].clipSpacePosition;
            screenPositions[i] = glm::vec2(
                (ndc.x + 1.0f) * halfWidth,
                (1.0f - ndc.y) * halfHeight);
            depths[i] = ndc.z;
            colors[i] = triangle[i].color;
        }

        // 计算屏幕空间包围盒并钳制到帧缓冲范围内
        const int minX = RasterizerUtils::ClampMin(std::min({ screenPositions[0].x, screenPositions[1].x, screenPositions[2].x }));
        const int maxX = RasterizerUtils::ClampMax(std::max({ screenPositions[0].x, screenPositions[1].x, screenPositions[2].x }), width);
        const int minY = RasterizerUtils::ClampMin(std::min({ screenPositions[0].y, screenPositions[1].y, screenPositions[2].y }));
        const int maxY = RasterizerUtils::ClampMax(std::max({ screenPositions[0].y, screenPositions[1].y, screenPositions[2].y }), height);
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

        // ---- 纹理 LOD 需要的逐三角形常量 -------------------------------------
        // 透视校正属性 attr = N / A，其中 A = Σ b_i * inv_w_i、N = Σ b_i * attr_i * inv_w_i，
        // b_i 是屏幕空间重心坐标。
        const float iw0 = triangle[0].inv_w;
        const float iw1 = triangle[1].inv_w;
        const float iw2 = triangle[2].inv_w;
        const glm::vec2 uv0 = triangle[0].uv;
        const glm::vec2 uv1 = triangle[1].uv;
        const glm::vec2 uv2 = triangle[2].uv;

        const float db0dx = -(screenPositions[2].y - screenPositions[1].y) * invArea;
        const float db0dy = (screenPositions[2].x - screenPositions[1].x) * invArea;
        const float db1dx = -(screenPositions[0].y - screenPositions[2].y) * invArea;
        const float db1dy = (screenPositions[0].x - screenPositions[2].x) * invArea;
        const float db2dx = -(screenPositions[1].y - screenPositions[0].y) * invArea;
        const float db2dy = (screenPositions[1].x - screenPositions[0].x) * invArea;

        const float dAdx = db0dx * iw0 + db1dx * iw1 + db2dx * iw2;
        const float dAdy = db0dy * iw0 + db1dy * iw1 + db2dy * iw2;
        const float dNudx = db0dx * uv0.x * iw0 + db1dx * uv1.x * iw1 + db2dx * uv2.x * iw2;
        const float dNudy = db0dy * uv0.x * iw0 + db1dy * uv1.x * iw1 + db2dy * uv2.x * iw2;
        const float dNvdx = db0dx * uv0.y * iw0 + db1dx * uv1.y * iw1 + db2dx * uv2.y * iw2;
        const float dNvdy = db0dy * uv0.y * iw0 + db1dy * uv1.y * iw1 + db2dy * uv2.y * iw2;

        // 只有带贴图的三角形才需要算 LOD；没有贴图时 lod 恒为 0（不采样）。
        const Texture2D* diffuseTexture = (triangle[0].material != nullptr)
                                              ? triangle[0].material->GetDiffuseTexture()
                                              : nullptr;
        const float textureWidth =
            (diffuseTexture != nullptr) ? static_cast<float>(diffuseTexture->GetWidth()) : 1.0f;
        const float textureHeight =
            (diffuseTexture != nullptr) ? static_cast<float>(diffuseTexture->GetHeight()) : 1.0f;

        for (int y = minY; y <= maxY; ++y)
        {
            for (int x = minX; x <= maxX; ++x)
            {
                // 在像素中心采样，而不是在像素角上。
                const glm::vec2 sample(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);

                // 与三角形顶点 0、1、2 对应的重心坐标权重。
                const float w0 = RasterizerUtils::EdgeFunction(screenPositions[1], screenPositions[2], sample) * invArea;
                const float w1 = RasterizerUtils::EdgeFunction(screenPositions[2], screenPositions[0], sample) * invArea;
                const float w2 = RasterizerUtils::EdgeFunction(screenPositions[0], screenPositions[1], sample) * invArea;

                // 容差让恰好落在边上的像素归属于三角形，
                // 而不是因为浮点舍入误差被丢弃。
                if (w0 < -RasterizerUtils::EPSILON || w1 < -RasterizerUtils::EPSILON || w2 < -RasterizerUtils::EPSILON)
                {
                    continue;
                }

                // 对 NDC 深度和颜色做线性插值（未做透视校正：
                // 这是一个使用平面三角形、面向学习的渲染器）。
                const float pixelDepth = w0 * depths[0] + w1 * depths[1] + w2 * depths[2];
                const std::size_t index = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);

                // 深度测试：在 NDC 中 z 越小表示越近。
                if (pixelDepth < depthBuffer[index])
                {
                    depthBuffer[index] = pixelDepth;
                    // 记录已写片元的包围盒（后处理只在这个范围内工作）。
                    dirtyMinX = std::min(dirtyMinX, x);
                    dirtyMaxX = std::max(dirtyMaxX, x);
                    dirtyMinY = std::min(dirtyMinY, y);
                    dirtyMaxY = std::max(dirtyMaxY, y);
                    // 逐通道线性插值：三个顶点的颜色分别乘以自己的重心坐标
                    Color color1 = colors[0] * w0;
                    Color color2 = colors[1] * w1;
                    Color color3 = colors[2] * w2;
                    Color pixel = color1 + color2 + color3;
                    
                    glm::vec4 worldPosition = GetVertexWorldPosition(triangle, {w0, w1, w2});

                    // 透视校正插值世界空间法线
                    glm::vec3 worldNormal = GetVertexWorldNormal(triangle, {w0, w1, w2});

                    // 透视校正插值纹理坐标；材质是面级属性，三个顶点相同，直接取第 0 个。
                    const glm::vec2 uv = GetVertexUv(triangle, {w0, w1, w2});

                    // 三线性 mip LOD：把一个像素在 uv 空间移动一格对应的纹素数取最大值，
                    // lod = log2(texel/像素)。放大（比值 < 1）时为 0，即采样原图；
                    // 退化 UV（导数为 0）也自然落到 0，不会出现除零或巨大 lod。
                    float uvLod = 0.0f;
                    if (diffuseTexture != nullptr)
                    {
                        const float a = w0 * iw0 + w1 * iw1 + w2 * iw2;
                        if (std::abs(a) > RasterizerUtils::EPSILON)
                        {
                            const float dudx = (dNudx - uv.x * dAdx) / a;
                            const float dudy = (dNudy - uv.x * dAdy) / a;
                            const float dvdx = (dNvdx - uv.y * dAdx) / a;
                            const float dvdy = (dNvdy - uv.y * dAdy) / a;
                            const float texelsPerPixelX =
                                std::sqrt((dudx * textureWidth) * (dudx * textureWidth) +
                                          (dvdx * textureHeight) * (dvdx * textureHeight));
                            const float texelsPerPixelY =
                                std::sqrt((dudy * textureWidth) * (dudy * textureWidth) +
                                          (dvdy * textureHeight) * (dvdy * textureHeight));
                            const float texelsPerPixel = std::max(texelsPerPixelX, texelsPerPixelY);
                            if (texelsPerPixel > 1.0f)
                            {
                                uvLod = std::log2(texelsPerPixel);
                            }
                        }
                    }

                    const Fragment fragment(worldPosition, worldNormal, uv, uvLod, triangle[0].material, pixel);
                    const std::uint32_t slot = fragmentSlot[index];
                    if (slot == RasterizerUtils::NO_FRAGMENT)
                    {
                        // 新片元：追加到紧凑数组，并记录像素 -> 槽位。
                        fragmentSlot[index] = static_cast<std::uint32_t>(fragments.size());
                        fragments.emplace_back(index, fragment);
                    }
                    else
                    {
                        // 同一像素被更近的三角形覆盖：原地替换（槽位不变）。
                        fragments[slot].second = fragment;
                    }
                }
            }
        }
    }
}

void Rasterizer::HandleLight(std::vector<Light> &lights, const glm::vec3 &cameraPosition, const WorldLightConfig &lightConfig)
{
    // 环境光与具体光源无关：颜色转成 [0, 1] 的浮点系数，整帧只需准备一次。
    const glm::vec3& environmentColor = lightConfig.EnvironmentColor.getLinearColor();
    const glm::vec3 environmentTerm = environmentColor * (lightConfig.K_Environment * lightConfig.EnvironmentIntensity);

    for (std::pair<std::size_t, Fragment>& fragmentPair : fragments)
    {
        const std::size_t index = fragmentPair.first;
        const Fragment& fragment = fragmentPair.second;


        // 材质基色 albedo = 顶点色（Kd tint）× 贴图采样：
        // 有材质时交给 Material::ComputeAlbedo 合成（无贴图 / 贴图无效时退化为顶点色），
        // 无材质（测试三角形、--no-texture）时直接用顶点色，与旧管线完全一致。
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
        for (const Light& light : lights)
        {
            const glm::vec3 toLight = glm::vec3(light.GetPosition()) - position;
            const float distance = std::max(glm::length(toLight), 1e-4f);
            const glm::vec3 lightDir = toLight / distance;
            const float attenuation = light.getIntensity() / distance;

            const glm::vec3& lightColor = light.getColor().getLinearColor();

            // 漫反射（乘性叠加到基色上，避免加法饱和成纯白）。
            const float nDotL = std::max(glm::dot(normal, lightDir), 0.0f);
            diffuseTerm += albedo * lightColor * (nDotL * attenuation * lightConfig.K_Diffuse);

            // Blinn-Phong 镜面反射（保持纯光源颜色，不乘 albedo，与旧管线及方案一致）。
            glm::vec3 halfVector = glm::normalize(lightDir + viewDir);
            
            const float specularFactor = std::pow(std::max(glm::dot(normal, halfVector), 0.0f), 64.0f);
            specularTerm += lightColor * (specularFactor * attenuation * lightConfig.K_Specular);
        }

        const glm::vec3 ambientTerm = albedo * environmentTerm;
        const glm::vec3 result = glm::clamp(ambientTerm + diffuseTerm + specularTerm, 0.0f, 1.0f);
        // 颜色缓冲存的是 u8vec4，最后统一转回 Color（alpha = 255）。
        const Color finalColor(result, 1.f);
        colorBuffer[index] = finalColor.getPixelColor(ColorFormat::RGBA8888);
    }

    ApplyAntiAliasing();
}

void Rasterizer::ApplyAntiAliasing()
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

int Rasterizer::GetWidth() const
{
    return width;
}

int Rasterizer::GetHeight() const
{
    return height;
}

const std::vector<glm::u8vec4>& Rasterizer::GetColorBuffer() const
{
    return colorBuffer;
}

bool Rasterizer::IsOutsideScreen(const std::array<VertexOut, 3> &triangle) const
{
    // 简单的裁剪替代方案：只要有一个顶点位于 NDC 立方体之外，整个三角形就被丢弃
    for (int i = 0; i < 3; ++i)
    {
        const glm::vec4& ndc = triangle[i].clipSpacePosition;
        if (ndc.x < -1.0f || ndc.x > 1.0f || ndc.y < -1.0f || ndc.y > 1.0f || ndc.z < -1.0f || ndc.z > 1.0f)
        {
            return true; // 顶点在屏幕外
        }
    }
    return false; // 所有顶点都在屏幕内
}

glm::vec4 Rasterizer::GetVertexWorldPosition(const std::array<VertexOut, 3> &triangle, const std::array<float, 3> &ScreenSpaceweights) const
{
    float w0 = ScreenSpaceweights[0] * triangle[0].inv_w;
    float w1 = ScreenSpaceweights[1] * triangle[1].inv_w;
    float w2 = ScreenSpaceweights[2] * triangle[2].inv_w;
    float inv_sum = 1.f / (w0 + w1 + w2);
    return (triangle[0].worldPosition * w0 + triangle[1].worldPosition * w1 + triangle[2].worldPosition * w2) * inv_sum;
}

glm::vec3 Rasterizer::GetVertexWorldNormal(const std::array<VertexOut, 3> &triangle, const std::array<float, 3> &ScreenSpaceweights) const
{
    float w0 = ScreenSpaceweights[0] * triangle[0].inv_w;
    float w1 = ScreenSpaceweights[1] * triangle[1].inv_w;
    float w2 = ScreenSpaceweights[2] * triangle[2].inv_w;
    float inv_sum = 1.f / (w0 + w1 + w2);
    return glm::normalize((triangle[0].worldNormal * w0 + triangle[1].worldNormal * w1 + triangle[2].worldNormal * w2) * inv_sum);
}

glm::vec2 Rasterizer::GetVertexUv(const std::array<VertexOut, 3> &triangle, const std::array<float, 3> &ScreenSpaceweights) const
{
    // 与 GetVertexWorldPosition 完全一致的透视校正：屏幕空间重心坐标先乘各顶点的 inv_w，
    // 再除以权重和。照抄现有写法而不是重构公共辅助函数，以降低改坏素模路径的风险。
    float w0 = ScreenSpaceweights[0] * triangle[0].inv_w;
    float w1 = ScreenSpaceweights[1] * triangle[1].inv_w;
    float w2 = ScreenSpaceweights[2] * triangle[2].inv_w;
    float inv_sum = 1.f / (w0 + w1 + w2);
    return (triangle[0].uv * w0 + triangle[1].uv * w1 + triangle[2].uv * w2) * inv_sum;
}
