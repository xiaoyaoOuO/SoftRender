#pragma once
#include "Color/Color.h"

// Blinn-Phong 光照模型参数。
// 这个结构体原本定义在 World.h 里，但 Rasterizer 需要它，
// 而 World.h 又包含 Rasterizer.h —— 放在独立头文件里可以打断这个循环包含。
struct WorldLightConfig
{
    float K_Environment = 0.1f;                         // 环境光系数
    Color EnvironmentColor = Color(255, 255, 255, 255); // 环境光颜色
    float EnvironmentIntensity = 1.0f;                  // 环境光强度
    // 说明：颜色缓冲是 uint8，若这里再乘一个 0.1，白色的环境项只剩 2/255，
    // 模型暗部会和黑色背景分不开，所以环境光强度取 1.0，由 K_Environment 控制比例。
    float K_Diffuse = 0.8f;  // 漫反射系数
    float K_Specular = 0.5f; // 镜面反射系数
};
