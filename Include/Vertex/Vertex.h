#pragma once
#include<glm/glm.hpp>
#include "Color/Color.h"
#include <cstdint>
#include <memory>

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

class Material; //前向声明：VertexOut 只保存非拥有指针，不延长材质/贴图的生命周期。

class VertexOut{
public:
    glm::vec4 clipSpacePosition; //裁剪空间坐标
    glm::vec4 worldPosition; //世界坐标
    glm::vec3 worldNormal; //世界法线
    glm::vec2 uv; //纹理坐标
    const Material* material = nullptr;
    float inv_w; //透视除法的倒数
    Color color; //颜色
    std::uint32_t surfaceId = 0; // 同一物体的三角形共享标记，0 表示背景。
};
