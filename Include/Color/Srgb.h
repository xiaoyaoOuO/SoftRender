#pragma once

#include <cstdint>

#include <glm/glm.hpp>

namespace Srgb
{
    float Decode(std::uint8_t channel);
    glm::vec3 Decode(const glm::vec3& color);
    glm::u8vec4 EncodePixel(const glm::vec3& linear);
}
