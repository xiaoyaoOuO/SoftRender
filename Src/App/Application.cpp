#include "App/Application.h"
#include "Utility/RenderCommon.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace Config = RenderCommon::World;

bool Application::Initialize(const ScreenConfig& config, const WorldSettings& settings, float startTime)
{
    editor.reset();
    if (!screen.Initialize(config))
    {
        return false;
    }

    title = config.title;
    elapsedTime = std::fmod(startTime, Config::TIME_PERIOD_SECONDS);
    windowSeconds = 0;
    windowFrames = 0;
    world.Initialize(settings, static_cast<float>(screen.GetWidth()) / screen.GetHeight());
    if (!config.headless && config.snapshotPath.empty())
    {
        editor = std::make_unique<SceneEditor>();
    }
    return true;
}

int Application::Run()
{
    using Clock = std::chrono::steady_clock;
    auto previousTime = Clock::now();
    while (!screen.ShouldClose())
    {
        const auto now = Clock::now();
        const float seconds = std::chrono::duration<float>(now - previousTime).count();
        previousTime = now;

        // 标题使用真实帧时长，只有交互步长需要限制卡顿造成的跳变。
        UpdateFrameStatistics(seconds);
        Tick(std::clamp(seconds, 0.0f, Config::MAX_DELTA_TIME));
    }
    return screen.SnapshotFailed() ? 1 : 0;
}

void Application::Tick(float deltaTime)
{
    if (!screen.PollEvents())
    {
        return;
    }

    elapsedTime += deltaTime;
    const int width = screen.GetWidth();
    const int height = screen.GetHeight();
    if (editor)
    {
        editor->Draw(world, screen.BeginEditorFrame(), width, height, deltaTime);
    }

    // 编辑完成后才提取当前帧。交换链重建等原因跳过提交时保留历史失效标记。
    if (screen.Present(world.BuildFrameInput(width, height)))
    {
        world.FrameSubmitted();
    }
}

void Application::UpdateFrameStatistics(float frameSeconds)
{
    if (frameSeconds <= 0.0f)
    {
        return;
    }
    windowSeconds += frameSeconds;
    ++windowFrames;
    if (windowSeconds < Config::FPS_STATISTICS_WINDOW_SECONDS)
    {
        return;
    }

    char statistics[64];
    std::snprintf(statistics, sizeof(statistics), " | FPS %.1f  %.1f ms",
                  windowFrames / windowSeconds, windowSeconds * 1000.0 / windowFrames);
    screen.SetWindowTitle(title + statistics);
    windowSeconds = 0;
    windowFrames = 0;
}
