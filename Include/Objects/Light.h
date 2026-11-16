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

private:
    LightType type;
    Color color;
    float intensity;
};