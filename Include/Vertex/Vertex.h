#pragma once
#include<glm/glm.hpp>

class Vertex{
private:
    glm::vec4 position;   //齐次坐标系
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec4 color;
public:
    Vertex(glm::vec4 position, glm::vec3 normal, glm::vec2 uv, glm::vec4 color);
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
    const inline glm::vec4& getColor() const {
        return color;
    }

    Vertex operator*(const glm::mat4& matrix) const;
    Vertex operator*=(const float scalar);
};