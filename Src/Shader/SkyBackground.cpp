#include "Shader/SkyBackground.h"

#include "Texture/Environment.h"
#include "Utility/PthreadPool.h"

const std::vector<glm::u8vec4>& SkyBackground::Update(
    const Environment& source, const glm::mat3& viewToWorld, const glm::mat4& projection,
    int width, int height, PthreadPool& workers)
{
    if (environment == &source && cachedWidth == width && cachedHeight == height &&
        cachedRotation == viewToWorld && cachedProjection == projection)
    {
        return pixels;
    }

    pixels.resize(static_cast<std::size_t>(width) * height);
    const glm::mat4 inverseProjection = glm::inverse(projection);
    // A perspective ray only needs the XYZ of the unprojected homogeneous point.
    const glm::vec3 center = viewToWorld * glm::vec3(inverseProjection[3] - inverseProjection[2]);
    const glm::vec3 right = viewToWorld * glm::vec3(inverseProjection[0]);
    const glm::vec3 up = viewToWorld * glm::vec3(inverseProjection[1]);
    const float stepX = 2.0f / width;
    const float stepY = 2.0f / height;
    workers.RunRanges(height, 16, [&](std::size_t begin, std::size_t end)
    {
        for (std::size_t y = begin; y < end; ++y)
        {
            const glm::vec3 row = center + (1.0f - (static_cast<float>(y) + 0.5f) * stepY) * up;
            for (int x = 0; x < width; ++x)
            {
                const float ndcX = (x + 0.5f) * stepX - 1.0f;
                pixels[y * width + x] = source.SampleSky(row + ndcX * right);
            }
        }
    });
    environment = &source;
    cachedWidth = width;
    cachedHeight = height;
    cachedRotation = viewToWorld;
    cachedProjection = projection;
    return pixels;
}
