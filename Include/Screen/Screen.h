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


/// 这是唯一接触平台层（SDL2）的类。渲染器的其余部分
/// 只负责把 RGBA 浮点颜色缓冲交给它。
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

    /// 设置窗口左上角 HUD 文本（空字符串表示不显示）。
    /// HUD 只在 SDL 渲染层绘制，不会写进 CPU 侧 pixels 缓冲，
    /// 因此不影响 SaveSnapshot / --snapshot 的 PPM 输出。
    void SetHudText(const std::string& text);

    int GetWidth() const;
    int GetHeight() const;

private:
    ScreenConfig config;
    int width = 0;
    int height = 0;
    bool initialized = false;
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

    /// 当前 HUD 文本；空字符串表示不显示。
    std::string hudText;
    /// 已经光栅化并上传到 hudTexture 的文本：文本不变时直接复用纹理。
    std::string hudUploadedText;
    /// HUD 的 CPU 侧像素缓冲（ARGB8888，含 1 像素黑描边，缩放前的原始尺寸）。
    std::vector<std::uint32_t> hudBuffer;
    /// HUD 纹理：按文本尺寸创建并复用，文本宽度变化时才重建。
    SDL_Texture* hudTexture = nullptr;
    int hudTextureWidth = 0;
    int hudTextureHeight = 0;

    /// 把 hudText 光栅化成 5x7 位图（白字 + 1px 黑描边）并上传到 hudTexture。
    void BuildHudTexture();
    /// 在 Present 里把 hudTexture 放大 2x 画到窗口左上角（纯 SDL 层绘制）。
    void DrawHud();

    void SaveConfiguredSnapshot();
};
