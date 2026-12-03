#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

struct SDL_Window;
struct SDL_Renderer;
struct SDL_Texture;

/// 窗口 / 呈现配置。
struct ScreenConfig
{
    int width = 1280;          ///< 帧缓冲宽度（像素）。
    int height = 720;          ///< 帧缓冲高度（像素）。
    std::string title = "SoftRender";
    bool headless = false;     ///< 使用 SDL 的 "dummy" 视频驱动：没有可见窗口，但仍会渲染。
    std::string snapshotPath;  ///< 非空时：把第一个呈现的帧保存为 PPM 文件，然后关闭。
};


/// 管理 SDL2 窗口、显示纹理和编辑器的 UI 后端。
class Screen
{
public:
    Screen();
    ~Screen();

    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    /// 创建窗口、渲染器和流式纹理。
    bool Initialize(const ScreenConfig& config);

    /// 释放所有 SDL 资源。可安全地重复调用。
    void Shutdown();

    bool IsInitialized() const;

    /// 轮询操作系统事件队列。窗口关闭和 ESC 键都会置位关闭标志。
    void PollEvents();

    /// 为可见编辑器开始一帧，返回视口将要显示的渲染纹理。
    /// 无窗口和命令行快照模式返回 nullptr。
    SDL_Texture* BeginEditorFrame();

    bool ShouldClose() const;
    void RequestClose();

    /// 是否已经请求过快照、但写盘失败（--snapshot 路径不可写时用于返回非零退出码）。
    bool SnapshotFailed() const;

    /// 上传并显示一帧 RGBA 图像。
    /// @param colorBuffer 行主序，第一行为顶部，像素数恰好为 width * height，
    ///        各分量范围为 [0, 1]。超出范围的值会被钳制。
    ///
    /// 当设置了 ScreenConfig::snapshotPath 时，第一个呈现的帧会被写入
    /// 该路径（二进制 PPM，P6），随后会请求关闭。
    void Present(const std::vector<glm::u8vec4>& colorBuffer);

    /// 把最近呈现的帧写入二进制 PPM（P6）文件。
    bool SaveSnapshot(const std::string& path) const;

    /// 设置窗口标题栏文本（例如运行统计每完成一个窗口就把帧率追加在程序名右侧）。
    /// 文本与当前标题相同时不会调用 SDL，因此可以放心地频繁调用。
    void SetWindowTitle(const std::string& title);

    int GetWidth() const;
    int GetHeight() const;

private:
    ScreenConfig config;
    int width = 0;
    int height = 0;
    bool initialized = false;
    bool editorInitialized = false;
    bool shouldClose = false;
    /// 是否已经把快照写盘（--snapshot 只写第一帧）。
    bool snapshotWritten = false;
    /// 快照写盘是否失败过（影响进程退出码）。
    bool snapshotFailed = false;

    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* texture = nullptr;

    /// 最近呈现的帧，ARGB8888 格式，用于生成快照。
    std::vector<std::uint32_t> pixels;

    /// 当前窗口标题；用于避免重复设置同一个标题。
    std::string windowTitle;

    void SaveConfiguredSnapshot();
};
