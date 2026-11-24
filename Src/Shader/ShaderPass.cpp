#include "Shader/ShaderPass.h"
#include "Material/Material.h"
#include <glm/ext/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>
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
        // 有材质时交给 Material::ComputeAlbedo 合成（无贴图 / 贴图无效时退化为顶点色），
        // 无材质（例如测试三角形）时直接用顶点色，与旧管线完全一致。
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
    if(this->width != width || this->height != height)
    {
        this->width = width;
        this->height = height;
        const std::size_t pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        aaSamples.assign(pixelCount, 0.0f);
        aaResult.assign(pixelCount, glm::u8vec4(0, 0, 0, 255));
        colorBuffer.assign(pixelCount, glm::u8vec4(0, 0, 0, 255));
    }
    this->dirtyMinX = dirtyMinX;
    this->dirtyMaxX = dirtyMaxX;
    this->dirtyMinY = dirtyMinY;
    this->dirtyMaxY = dirtyMaxY;
}

void ShaderPass::GenerateShadowMaps(const std::vector<Light> &lights, const std::vector<std::array<Vertex, 3>> &allTriangles)
{
    for(const Light& light : lights)
    {
        // 生成每个光源的深度贴图
        std::vector<float> depthMap = std::vector<float>(width * height, std::numeric_limits<float>::max());
        // 这里可以调用光栅化器或其他方法来生成深度贴图
        glm::mat4 lightViewMatrix = glm::lookAt(glm::vec3(light.GetPosition()), glm::vec3(light.GetPosition()) + light.getDirection(), glm::vec3(0.0f, 1.0f, 0.0f));
        glm::mat4 lightOrthographicMatrix = glm::ortho(-10.0f, 10.0f, -10.0f, 10.0f, 1.0f, 100.0f);
        glm::mat4 lightSpaceMatrix = lightOrthographicMatrix * lightViewMatrix;
        // 遍历所有三角形，计算每个顶点在光源空间的深度，并存储到 depthMap 中
        RasterizeShadowDepth(allTriangles, lightSpaceMatrix, depthMap);
        LightDepthBuffer.push_back(depthMap);
    }
}

void ShaderPass::HandleShadow(const std::vector<std::pair<std::size_t, Fragment>> &fragments, const std::vector<Light> &lights, const glm::vec3 &cameraPosition)
{
    
}

void ShaderPass::RasterizeShadowDepth(const std::vector<std::array<Vertex, 3>> &triangles, const glm::mat4 &lightSpaceMatrix,std::vector<float> &depthBuffer)
{
    const float halfWidth = static_cast<float>(width) * 0.5f;
    const float halfHeight = static_cast<float>(height) * 0.5f;

    for (const auto& triangle : triangles)
    {
        // 屏幕空间坐标 (x, y)、用于插值的 NDC 深度、顶点颜色以及世界空间法线。
        std::array<glm::vec4, 3> ndcPositions;
        std::array<glm::vec2, 3> screenPositions;
        std::array<float, 3> depths;

        for(int i = 0; i < 3; ++i)
        {
            ndcPositions[i] = lightSpaceMatrix * triangle[i].getPosition();
        }

        // 简单的裁剪替代方案：只要有一个顶点位于 NDC 立方体之外，整个三角形就被丢弃
        bool isOutside = IsOutsideScreen(ndcPositions);
        if (isOutside)
        {
            continue;
        }

        // 视口变换：NDC [-1, 1] -> 像素坐标 [0, width) x [0, height)。
        // NDC 的 +Y 向上，而帧缓冲的行向下，因此需要翻转 Y。
        for (int i = 0; i < 3; ++i)
        {
            const glm::vec4& ndc = ndcPositions[i];
            screenPositions[i] = glm::vec2(
                (ndc.x + 1.0f) * halfWidth,
                (1.0f - ndc.y) * halfHeight);
            depths[i] = ndc.z;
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
                }
            }
        }
    }
}

bool ShaderPass::IsOutsideScreen(const std::array<glm::vec4, 3> &triangle) const
{
    for (const auto& vertex : triangle)
    {
        if (vertex.x < -1.0f || vertex.x > 1.0f ||
            vertex.y < -1.0f || vertex.y > 1.0f ||
            vertex.z < -1.0f || vertex.z > 1.0f)
        {
            return true; // 顶点在 NDC 立方体之外
        }
    }
    return false;
}
