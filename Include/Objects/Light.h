#pragma once
#include "Object.h"

enum class LightType
{
    Directional, // 平行光
    Point,       // 点光源
    Spot         // 聚光灯
};

class Light: public Object{
public:
    Light();

    virtual std::vector<std::array<Vertex, 3>> getVertices() const override;

    LightType getType() const { return type; }
    void setType(LightType newType) { type = newType; }

    const Color& getColor() const { return color; }
    void setColor(const Color& newColor) { color = newColor; }

    float getIntensity() const { return intensity; }
    void setIntensity(float newIntensity) { intensity = newIntensity; }

    // 光源的“传播方向”（光线的行进方向，世界空间，内部会归一化）。
    // 例如平行光设为 (0.3, -1, 0.2) 表示光线从上往下、略往右下照射；
    void SetDirection(const glm::vec3& newDirection) { direction = newDirection; }
    glm::vec3 getDirection() const;

private:
    LightType type;
    glm::vec3 direction; // Spot 和 Directional 光源的方向，单位向量，世界空间`
    Color color;
    float intensity;
};