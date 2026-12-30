#pragma once
#include "Object.h"

enum class LightType
{
    Directional, // 平行光
    Point,       // 点光源
    Spot,         // 聚光灯
    RectArea
};

class Light : public Object
{
public:
    Light();

    float width = 4.f, height = 2.f;
    bool twoSided = false, enabled = true;

    bool shadows = true;
    float range = 10.f, shadowNear = 0.05f;
    float innerDegrees = 20.f, outerDegrees = 30.f;
    unsigned shadowSize = 512;

    // 平行光的正交阴影盒。深度为相对中心沿光线传播方向的有符号距离。
    glm::vec3 shadowCenter{0.f};
    float shadowHalfSize = 8.f, shadowMinZ = -8.f, shadowMaxZ = 8.f;
    glm::mat3 ShadowBasis() const;

    bool IsValid() const;
    bool IsLocal() const { return type == LightType::Point || type == LightType::Spot; }
    bool SupportsRsm() const { return type == LightType::Directional || type == LightType::Spot; }
    LightType getType() const { return type; }
    void setType(LightType newType);

    const Color& getColor() const { return color; }
    void setColor(const Color& newColor) { color = newColor; }

    float getIntensity() const { return intensity; }
    void setIntensity(float newIntensity) { intensity = newIntensity; }

    // 光源的“传播方向”
    void SetDirection(const glm::vec3& newDirection) { direction = newDirection; }
    glm::vec3 getDirection() const;

private:
    LightType type;
    glm::vec3 direction; // Spot 和 Directional 光源的方向，单位向量，世界空间
    Color color;
    float intensity;
};
