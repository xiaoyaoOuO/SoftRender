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

// PBR 光照模型参数。
struct WorldLightConfig
{
    float IblIntensity = RenderCommon::Light::IblIntensity;      // IBL 环境光强度（乘在环境贴图的结果上）
};
