#pragma once
#include "Color/Color.h"
#include "Utility/RenderCommon.h"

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
    float K_Diffuse = RenderCommon::Light::DiffuseCoefficient;   // 漫反射系数
    float K_Specular = RenderCommon::Light::SpecularCoefficient; // 镜面反射系数
    float IblIntensity = RenderCommon::Light::IblIntensity;      // IBL 环境光强度（乘在环境贴图的结果上）
};
