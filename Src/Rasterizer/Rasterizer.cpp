#include "Rasterizer.h"
constexpr float EPSILON = 1e-5f;
constexpr float MAX_DEPTH = std::numeric_limits<float>::max();

void Rasterizer::Rasterize(const std::vector<std::array<Vertex, 3>> &triangles)
{
    framebuffer.resize(height, std::vector<glm::vec4>(width, glm::vec4(0.0f)));
    depthBuffer.resize(height, std::vector<float>(width, MAX_DEPTH));

    std::vector<std::array<glm::vec3, 3>> clippedTriangles;
    for (const auto& triangle : triangles){
        std::array<glm::vec3, 3> positions = {
            glm::vec3(triangle[0].getPosition()),
            glm::vec3(triangle[1].getPosition()),
            glm::vec3(triangle[2].getPosition())
        };

        //对于有正方体外的三角形全部裁剪掉
        bool isOutside = false;
        for(const auto& pos : positions){
            if(pos.x < -1.0f || pos.x > 1.0f || pos.y < -1.0f || pos.y > 1.0f || pos.z < -1.0f || pos.z > 1.0f){
                isOutside = true;
                break;
            }
        }
        if(!isOutside){
            clippedTriangles.push_back(positions);
        }
    }

    for(auto & triangle : clippedTriangles){
        triangle[0].x = (triangle[0].x *0.5f + 0.5f) * width;
        triangle[0].y = (-triangle[0].y *0.5f + 0.5f) * height; // Flip Y axis for screen space

        triangle[1].x = (triangle[1].x *0.5f + 0.5f) * width;
        triangle[1].y = (-triangle[1].y *0.5f + 0.5f) * height;

        triangle[2].x = (triangle[2].x *0.5f + 0.5f) * width;
        triangle[2].y = (-triangle[2].y *0.5f + 0.5f) * height; 

       // Rasterization logic would go here, including depth testing and writing to the framebuffer
       int minX = std::min(triangle[0].x, triangle[1].x, triangle[2].x); 
    }
}