#pragma once
#include "Camera/Camera.h"
#include "Color/Color.h"
#include "Light/LightConfig.h"
#include "Objects/Object.h"
#include "Rasterizer/Rasterizer.h"
#include "Screen/Screen.h"

#include <memory>
#include <vector>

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

    /// 快照模式（--snapshot）写盘失败时为 true，调用方可用它返回非零退出码。
    bool SnapshotFailed() const;

private:
    // 创建场景：从 assets/mary/mary.obj 加载模型并摆到相机前方，
    // 再布置两盏点光源（加载失败时回退到测试用的彩色三角形）。
    void BuildScene();

    std::vector<std::shared_ptr<Object>> objects;

    std::vector<Light> lights;

    Camera camera;

    Rasterizer rasterizer;

    Screen screen;

    WorldLightConfig lightConfig;

    float elapsedTime = 0.0f; // 自第一帧起累计的秒数，用于驱动动画。
};
