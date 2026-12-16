#pragma once

#include "Editor/SceneEditor.h"
#include "Screen/Screen.h"
#include "World.h"

// 按相反顺序销毁，先等编辑器的加载任务退出，再释放场景和窗口。
class Application
{
public:
    bool Initialize(const ScreenConfig& config, const WorldSettings& settings, float startTime);
    int Run();
    void Tick(float deltaTime);

private:
    void UpdateFrameStatistics(float frameSeconds);

    Screen screen;
    World world;
    std::unique_ptr<SceneEditor> editor;
    std::string title;
    float elapsedTime = 0;
    double windowSeconds = 0;
    int windowFrames = 0;
};
