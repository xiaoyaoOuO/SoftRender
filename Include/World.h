#pragma once
#include "Camera/Camera.h"
#include "Objects/Object.h"
#include "Rasterizer/Rasterizer.h"
#include "Screen/Screen.h"
#include "Color/Color.h"

#include <memory>
#include <vector>

struct WorldLightConfig
{
    //Blinn-Phong 光照模型参数
    float K_Environment = 0.1f; // 环境光强度
    Color EnvironmentColor = Color(255, 255, 255, 255); // 环境光颜色
    float EnvironmentIntensity = 0.1f; // 环境光强度
    float K_Diffuse = 0.8f; // 漫反射
    float K_Specular = 0.5f; // 镜面反射
};

// 负责持有场景、相机与光栅化器，并驱动帧循环。
// Screen 负责把渲染得到的颜色缓冲显示到 SDL 窗口中。
class World
{
public:
    World();
    ~World();

    bool Initialize(const ScreenConfig& config);
    void Run();
    bool ShouldClose() const;
    void Tick(float deltaTime);

private:
    // 创建场景（相机前方一个绕 Y 轴旋转的 RGB 三角形）。
    void BuildScene();

    std::vector<std::shared_ptr<Object>> objects;

    std::vector<Light> lights;

    Camera camera;

    Rasterizer rasterizer;

    Screen screen;

    WorldLightConfig lightConfig;

    float elapsedTime = 0.0f; // 自第一帧起累计的秒数，用于驱动动画。
};
