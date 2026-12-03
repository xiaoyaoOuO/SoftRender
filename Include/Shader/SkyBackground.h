#pragma once

#include <vector>

#include <glm/glm.hpp>

class Environment;
class PthreadPool;

class SkyBackground
{
public:
    const std::vector<glm::u8vec4>& Update(const Environment& source, const glm::mat3& viewToWorld,
                                          const glm::mat4& projection, int width, int height,
                                          PthreadPool& workers);

private:
    const Environment* environment = nullptr;
    glm::mat3 cachedRotation{1.0f};
    glm::mat4 cachedProjection{1.0f};
    int cachedWidth = 0;
    int cachedHeight = 0;
    std::vector<glm::u8vec4> pixels;
};
