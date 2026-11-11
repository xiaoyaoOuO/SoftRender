#pragma once
#include<glm/glm.hpp>
#include "Color/Color.h"

class Vertex{
private:
    glm::vec4 position;   //齐次坐标系
    glm::vec3 normal;
    glm::vec2 uv;
    Color color;
public:
    Vertex(glm::vec4 position, glm::vec3 normal, glm::vec2 uv, Color color);
    Vertex();
    ~Vertex();
    const inline glm::vec4& getPosition() const {
        return position;
    }
    const inline glm::vec3& getNormal() const {
        return normal;
    }
    const inline glm::vec2& getUv() const {
        return uv;
    }
    const inline Color& getColor() const {
        return color;
    }

    // 将位置变换到矩阵所描述的空间中，并同时旋转法线
    // （语义为 matrix * position，与 OpenGL 一致）。
    Vertex operator*(const glm::mat4& matrix) const;
    // 返回一个位置按标量缩放后的副本。
    Vertex operator*(float scalar) const;
    // 就地缩放位置，用于透视除法（乘以 1/w）。
    Vertex& operator*=(float scalar);
};
