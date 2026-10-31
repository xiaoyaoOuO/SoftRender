#pragma once
#include "glm/glm.hpp"
#include "Vertex/Vertex.h"
#include <vector>

class Rasterizer
{
public:
    Rasterizer();
    ~Rasterizer();

    void Rasterize(const std::vector<std::array<Vertex, 3>>& triangles);

private:
    std::vector<std::vector<glm::vec4>> framebuffer; // Framebuffer to store pixel colors
    std::vector<std::vector<float>> depthBuffer; // Depth buffer to store depth values

    int width;  // Width of the framebuffer
    int height; // Height of the framebuffer
};