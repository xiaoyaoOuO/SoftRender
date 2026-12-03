#pragma once
#include "Color/Color.h"

enum class IblMode
{
    Full,
    Diffuse,
    Specular,
    Off,
};

// Blinn-Phong 光照模型参数。
struct WorldLightConfig
{
    float K_Diffuse = 0.8f;  // 漫反射系数
    float K_Specular = 0.5f; // 镜面反射系数
    float IblIntensity = 1.0f; // IBL 环境光强度（乘在环境贴图的结果上）
};
