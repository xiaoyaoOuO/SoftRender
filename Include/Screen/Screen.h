#pragma once

#include <cstdint>
#include <memory>
#include <string>

struct FrameInput;

struct ScreenConfig
{
    int width = 1280;
    int height = 720;
    std::string title = "SoftRender";
    bool headless = false;
    std::string snapshotPath; // 写出第一帧场景图后退出，不含 UI。
};

// 窗口、UI 与 Vulkan 对象的生命周期集中在平台侧，场景只提交本帧输入。
class Screen
{
public:
    Screen();
    ~Screen();
    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    bool Initialize(const ScreenConfig& config);
    bool PollEvents();
    std::uint64_t BeginEditorFrame();
    bool Present(const FrameInput& frame);
    void SetWindowTitle(const std::string& title);

    bool ShouldClose() const { return shouldClose; }
    bool SnapshotFailed() const { return snapshotFailed; }
    int GetWidth() const { return config.width; }
    int GetHeight() const { return config.height; }

private:
    struct Session;
    std::unique_ptr<Session> session;
    ScreenConfig config;
    bool shouldClose = false;
    bool snapshotFailed = false;
};
