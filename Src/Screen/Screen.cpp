#include "Screen/Screen.h"

#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#else
#error "SDL headers not found; configure the SDL include path"
#endif

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace
{

/// SDL 是进程级子系统，因此它的状态无法放进（固定的）Screen
/// 头文件中。本项目约定 Screen 是唯一的平台层拥有者，
/// 所以在这里跟踪该子系统已经足够；Shutdown 被重复调用时
/// 仍然保持幂等。
bool g_sdlVideoInitialized = false;

constexpr std::uint32_t kOpaqueBlack = 0xFF000000u;

// ---------------------------------------------------------------------------
// HUD 用的 5x7 位图字体（不依赖 SDL_ttf）。
// 每个字形 7 行，每行低 5 位表示 5 个像素（bit 4 是最左列，bit 0 是最右列）。
// 只收录帧率文本需要的字符；遇到表里没有的字符就留一个空格（等宽推进）。
// ---------------------------------------------------------------------------
struct HudGlyph
{
    char character;
    std::uint8_t rows[7];
};

constexpr int kHudGlyphWidth = 5;
constexpr int kHudGlyphHeight = 7;
// 字形之间的间距（像素）：5 像素宽 + 1 像素空隙。
constexpr int kHudGlyphAdvance = kHudGlyphWidth + 1;
// 文字四周的描边宽度（像素）：白字 + 1px 黑描边，保证亮/暗背景都能看清。
constexpr int kHudOutlineWidth = 1;
// 绘制时的放大倍数：5x7 字太小，放大 2x 后是 10x14 逻辑像素。
constexpr int kHudPixelScale = 2;
// HUD 距离窗口左上角的逻辑像素边距。
constexpr int kHudMargin = 8;

constexpr std::uint32_t kHudTextColor = 0xFFFFFFFFu;   // 白色文字。
constexpr std::uint32_t kHudOutlineColor = 0xFF000000u; // 黑色描边。
constexpr std::uint32_t kHudTransparent = 0x00000000u;  // 透明像素。

constexpr HudGlyph kHudFont[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x06, 0x06, 0x00}},
    {':', {0x00, 0x06, 0x06, 0x00, 0x06, 0x06, 0x00}},
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'m', {0x00, 0x00, 0x1A, 0x15, 0x15, 0x15, 0x15}},
    {'s', {0x00, 0x00, 0x0F, 0x10, 0x0E, 0x01, 0x1E}},
};

const HudGlyph* FindHudGlyph(char character)
{
    for (const HudGlyph& glyph : kHudFont)
    {
        if (glyph.character == character)
        {
            return &glyph;
        }
    }
    return nullptr; // 不支持的字符：留空但保留等宽推进。
}

void LogSdlError(const char* context)
{
    const char* error = SDL_GetError();
    std::cerr << "Screen: " << context << " failed: "
              << ((error != nullptr && error[0] != '\0') ? error : "unknown SDL error") << "\n";
}

/// 在 SDL_Init 之前选择 SDL 的视频驱动；SDL_Init 只在初始化时
/// 读取一次环境变量。
void SetVideoDriverEnvironment(bool headless)
{
#ifdef _WIN32
    _putenv_s("SDL_VIDEODRIVER", headless ? "dummy" : "");
#else
    if (headless)
    {
        setenv("SDL_VIDEODRIVER", "dummy", 1);
    }
    else
    {
        unsetenv("SDL_VIDEODRIVER");
    }
#endif
}
} // 命名空间

Screen::Screen() = default;

Screen::~Screen()
{
    Shutdown();
}

bool Screen::Initialize(const ScreenConfig& config)
{
    // 重复调用也是安全的：释放上一次调用创建的所有资源。
    Shutdown();

    if (config.width <= 0 || config.height <= 0)
    {
        std::cerr << "Screen: invalid framebuffer size " << config.width << "x" << config.height << "\n";
        return false;
    }

    this->config = config;
    width = config.width;
    height = config.height;
    shouldClose = false;
    initialized = false;
    pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), kOpaqueBlack);

    // HUD 状态也随初始化重置；hudTexture 在第一次真正绘制时才创建。
    hudText.clear();
    hudUploadedText.clear();
    hudBuffer.clear();

    SetVideoDriverEnvironment(config.headless);

    if (SDL_Init(SDL_INIT_VIDEO) != 0)
    {
        LogSdlError("SDL_Init(SDL_INIT_VIDEO)");
        width = 0;
        height = 0;
        pixels.clear();
        this->config = ScreenConfig{};
        return false;
    }
    g_sdlVideoInitialized = true;

    Uint32 windowFlags = SDL_WINDOW_RESIZABLE;
    if (config.headless)
    {
        windowFlags |= SDL_WINDOW_HIDDEN;
    }

    window = SDL_CreateWindow(config.title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              width, height, windowFlags);
    if (window == nullptr)
    {
        LogSdlError("SDL_CreateWindow");
        Shutdown();
        return false;
    }

    // 有窗口时首选路径：让 SDL 挑选最合适的渲染器（优先硬件，软件作为回退）。
    // 无窗口（--headless / dummy 驱动）时直接请求软件渲染器：硬件驱动在这里
    // 一定会失败，逐个探测反而会白等几百毫秒（快照模式常用于 CI）。
    if (config.headless)
    {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    }
    else
    {
        renderer = SDL_CreateRenderer(window, -1, 0);
        if (renderer == nullptr)
        {
            SDL_ClearError();
            renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
        }
    }
    if (renderer == nullptr)
    {
        LogSdlError("SDL_CreateRenderer");
        Shutdown();
        return false;
    }

    // 像素空间的后备缓冲，通过信箱模式（letterboxing）缩放适配窗口。
    if (SDL_RenderSetLogicalSize(renderer, width, height) != 0)
    {
        LogSdlError("SDL_RenderSetLogicalSize");
        Shutdown();
        return false;
    }

    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
    if (texture == nullptr)
    {
        LogSdlError("SDL_CreateTexture");
        Shutdown();
        return false;
    }

    if (SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE) != 0)
    {
        LogSdlError("SDL_SetTextureBlendMode");
        Shutdown();
        return false;
    }

    initialized = true;
    return true;
}

void Screen::Shutdown()
{
    if (hudTexture != nullptr)
    {
        SDL_DestroyTexture(hudTexture);
        hudTexture = nullptr;
    }
    hudTextureWidth = 0;
    hudTextureHeight = 0;
    hudText.clear();
    hudUploadedText.clear();
    hudBuffer.clear();

    if (texture != nullptr)
    {
        SDL_DestroyTexture(texture);
        texture = nullptr;
    }
    if (renderer != nullptr)
    {
        SDL_DestroyRenderer(renderer);
        renderer = nullptr;
    }
    if (window != nullptr)
    {
        SDL_DestroyWindow(window);
        window = nullptr;
    }

    pixels.clear();

    if (g_sdlVideoInitialized)
    {
        SDL_Quit();
        g_sdlVideoInitialized = false;
    }

    config = ScreenConfig{};
    width = 0;
    height = 0;
    initialized = false;
    shouldClose = false;
    snapshotWritten = false;
    snapshotFailed = false;
}

bool Screen::IsInitialized() const
{
    return initialized;
}

void Screen::PollEvents()
{
    if (!initialized)
    {
        return;
    }

    SDL_Event event{};
    while (SDL_PollEvent(&event) != 0)
    {
        switch (event.type)
        {
        case SDL_QUIT:
            shouldClose = true;
            break;
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_CLOSE)
            {
                shouldClose = true;
            }
            break;
        case SDL_KEYDOWN:
            if (event.key.keysym.scancode == SDL_SCANCODE_ESCAPE)
            {
                shouldClose = true;
            }
            break;
        default:
            break;
        }
    }
}

bool Screen::ShouldClose() const
{
    return shouldClose;
}

void Screen::RequestClose()
{
    shouldClose = true;
}

bool Screen::SnapshotFailed() const
{
    return snapshotFailed;
}

void Screen::Present(const std::vector<glm::u8vec4>& colorBuffer)
{
    if (!initialized || texture == nullptr || renderer == nullptr)
    {
        std::cerr << "Screen::Present: screen is not initialized\n";
        return;
    }

    const std::size_t expectedPixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (colorBuffer.size() != expectedPixels)
    {
        std::cerr << "Screen::Present: expected " << expectedPixels << " pixels, got " << colorBuffer.size()
                  << "\n";
        return;
    }

    if (pixels.size() != expectedPixels)
    {
        pixels.assign(expectedPixels, kOpaqueBlack);
    }

    // RGBA 浮点 -> 0xAARRGGBB（小端下的 SDL_PIXELFORMAT_ARGB8888）。
    for (std::size_t i = 0; i < expectedPixels; ++i)
    {
        const glm::u8vec4& color = colorBuffer[i];
        const std::uint32_t a = color.a;
        const std::uint32_t r = color.r;
        const std::uint32_t g = color.g;
        const std::uint32_t b = color.b;
        pixels[i] = (a << 24) | (r << 16) | (g << 8) | b;  //ARGB8888
    }

    if (SDL_UpdateTexture(texture, nullptr, pixels.data(), width * static_cast<int>(sizeof(std::uint32_t))) != 0)
    {
        LogSdlError("SDL_UpdateTexture");
        return;
    }
    if (SDL_RenderClear(renderer) != 0)
    {
        LogSdlError("SDL_RenderClear");
        return;
    }
    if (SDL_RenderCopy(renderer, texture, nullptr, nullptr) != 0)
    {
        LogSdlError("SDL_RenderCopy");
        return;
    }

    // HUD 只叠加在 SDL 渲染层（RenderCopy 之后、RenderPresent 之前），
    // 绝不写进 pixels，避免污染 --snapshot 的 PPM 输出。
    if (!hudText.empty() && hudText != hudUploadedText)
    {
        BuildHudTexture();
    }
    DrawHud();

    SDL_RenderPresent(renderer);

    // --snapshot：把第一帧写盘，然后请求关闭（见 SaveConfiguredSnapshot）。
    SaveConfiguredSnapshot();
}

bool Screen::SaveSnapshot(const std::string& path) const
{
    const std::size_t expectedPixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (width <= 0 || height <= 0 || pixels.size() != expectedPixels)
    {
        std::cerr << "Screen::SaveSnapshot: no presented frame is available\n";
        return false;
    }

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.is_open())
    {
        std::cerr << "Screen::SaveSnapshot: failed to open '" << path << "' for writing\n";
        return false;
    }

    char header[64];
    const int headerLength = std::snprintf(header, sizeof(header), "P6\n%d %d\n255\n", width, height);
    if (headerLength <= 0 || static_cast<std::size_t>(headerLength) >= sizeof(header))
    {
        std::cerr << "Screen::SaveSnapshot: failed to format the PPM header\n";
        return false;
    }
    file.write(header, headerLength);
    if (!file)
    {
        std::cerr << "Screen::SaveSnapshot: failed to write the PPM header to '" << path << "'\n";
        return false;
    }

    // 二进制 PPM 以 RGB 三元组存储，第一行位于文件最前面。
    std::vector<unsigned char> rgb(expectedPixels * 3u);
    for (std::size_t i = 0; i < expectedPixels; ++i)
    {
        const std::uint32_t argb = pixels[i];
        rgb[i * 3u + 0u] = static_cast<unsigned char>((argb >> 16) & 0xFFu);
        rgb[i * 3u + 1u] = static_cast<unsigned char>((argb >> 8) & 0xFFu);
        rgb[i * 3u + 2u] = static_cast<unsigned char>(argb & 0xFFu);
    }
    file.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    if (!file)
    {
        std::cerr << "Screen::SaveSnapshot: failed to write pixel data to '" << path << "'\n";
        return false;
    }

    file.close();
    if (!file)
    {
        std::cerr << "Screen::SaveSnapshot: failed to flush '" << path << "'\n";
        return false;
    }
    return true;
}

void Screen::SetHudText(const std::string& text)
{
    hudText = text;
}

void Screen::BuildHudTexture()
{
    if (renderer == nullptr || hudText.empty())
    {
        return;
    }

    const int glyphCount = static_cast<int>(hudText.size());
    // 文本内容区宽度：最后一个字形后面不留字间距。
    const int contentWidth = glyphCount * kHudGlyphAdvance - 1;
    const int hudWidth = contentWidth + 2 * kHudOutlineWidth;
    const int hudHeight = kHudGlyphHeight + 2 * kHudOutlineWidth;

    hudBuffer.assign(static_cast<std::size_t>(hudWidth) * static_cast<std::size_t>(hudHeight), kHudTransparent);

    // 第一步：逐字形把位图写进缓冲，值是不透明的白色。
    for (int glyphIndex = 0; glyphIndex < glyphCount; ++glyphIndex)
    {
        const HudGlyph* glyph = FindHudGlyph(hudText[static_cast<std::size_t>(glyphIndex)]);
        if (glyph == nullptr)
        {
            continue; // 不支持的字符：留空，但等宽推进。
        }

        const int glyphOriginX = kHudOutlineWidth + glyphIndex * kHudGlyphAdvance;
        for (int row = 0; row < kHudGlyphHeight; ++row)
        {
            const std::uint8_t rowBits = glyph->rows[row];
            for (int column = 0; column < kHudGlyphWidth; ++column)
            {
                // bit4 是最左列，所以第 column 列对应 (4 - column)。
                if ((rowBits & (1u << (kHudGlyphWidth - 1 - column))) == 0)
                {
                    continue;
                }
                const std::size_t offset =
                    static_cast<std::size_t>(row + kHudOutlineWidth) * static_cast<std::size_t>(hudWidth) +
                    static_cast<std::size_t>(glyphOriginX + column);
                hudBuffer[offset] = kHudTextColor;
            }
        }
    }

    // 第二步：描黑边——紧邻白字的透明像素涂成不透明黑色，保证亮背景上也清晰。
    // 只把透明像素改成黑色（不会覆盖白字），因此单趟扫描即可。
    for (int row = 0; row < hudHeight; ++row)
    {
        for (int column = 0; column < hudWidth; ++column)
        {
            const std::size_t offset = static_cast<std::size_t>(row) * static_cast<std::size_t>(hudWidth) +
                                       static_cast<std::size_t>(column);
            if (hudBuffer[offset] != kHudTransparent)
            {
                continue;
            }

            bool nearText = false;
            for (int neighborRow = std::max(0, row - 1);
                 neighborRow <= std::min(hudHeight - 1, row + 1) && !nearText; ++neighborRow)
            {
                for (int neighborColumn = std::max(0, column - 1); neighborColumn <= std::min(hudWidth - 1, column + 1);
                     ++neighborColumn)
                {
                    const std::size_t neighborOffset =
                        static_cast<std::size_t>(neighborRow) * static_cast<std::size_t>(hudWidth) +
                        static_cast<std::size_t>(neighborColumn);
                    if (hudBuffer[neighborOffset] == kHudTextColor)
                    {
                        nearText = true;
                        break;
                    }
                }
            }
            if (nearText)
            {
                hudBuffer[offset] = kHudOutlineColor;
            }
        }
    }

    // 纹理按文本尺寸复用：只有宽度（文本长度变化）或高度变化时才重建，
    // 其余情况只重传像素，避免每帧创建/销毁纹理。
    if (hudTexture == nullptr || hudTextureWidth != hudWidth || hudTextureHeight != hudHeight)
    {
        if (hudTexture != nullptr)
        {
            SDL_DestroyTexture(hudTexture);
            hudTexture = nullptr;
        }
        hudTexture =
            SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, hudWidth, hudHeight);
        if (hudTexture == nullptr)
        {
            LogSdlError("SDL_CreateTexture (HUD)");
            hudTextureWidth = 0;
            hudTextureHeight = 0;
            return;
        }
        hudTextureWidth = hudWidth;
        hudTextureHeight = hudHeight;
        // alpha = 0 的像素必须透明；放大 2x 时用最近邻保持像素字体边缘清晰。
        if (SDL_SetTextureBlendMode(hudTexture, SDL_BLENDMODE_BLEND) != 0)
        {
            LogSdlError("SDL_SetTextureBlendMode (HUD)");
        }
        if (SDL_SetTextureScaleMode(hudTexture, SDL_ScaleModeNearest) != 0)
        {
            LogSdlError("SDL_SetTextureScaleMode (HUD)");
        }
    }

    if (SDL_UpdateTexture(hudTexture, nullptr, hudBuffer.data(),
                          hudWidth * static_cast<int>(sizeof(std::uint32_t))) != 0)
    {
        LogSdlError("SDL_UpdateTexture (HUD)");
        return;
    }
    hudUploadedText = hudText;
}

void Screen::DrawHud()
{
    if (renderer == nullptr || hudTexture == nullptr || hudText.empty() || hudTextureWidth <= 0 || hudTextureHeight <= 0)
    {
        return;
    }

    // SDL_RenderSetLogicalSize 生效时此处坐标就是逻辑坐标：窗口缩放不影响
    // HUD 的相对位置与大小；纹理按 2x 放大绘制。
    SDL_Rect destination{};
    destination.x = kHudMargin;
    destination.y = kHudMargin;
    destination.w = hudTextureWidth * kHudPixelScale;
    destination.h = hudTextureHeight * kHudPixelScale;
    if (SDL_RenderCopy(renderer, hudTexture, nullptr, &destination) != 0)
    {
        LogSdlError("SDL_RenderCopy (HUD)");
    }
}

int Screen::GetWidth() const
{
    return width;
}

int Screen::GetHeight() const
{
    return height;
}

void Screen::SaveConfiguredSnapshot()
{
    if (config.snapshotPath.empty() || snapshotWritten)
    {
        return;
    }
    // 只尝试一次：失败也要退出，否则无窗口（headless）模式下会一直渲染下去。
    snapshotWritten = true;

    if (SaveSnapshot(config.snapshotPath))
    {
        std::cout << "Saved snapshot to " << config.snapshotPath << "\n";
    }
    else
    {
        snapshotFailed = true;
        std::cerr << "Screen: failed to save snapshot to '" << config.snapshotPath << "'\n";
    }
    std::cout.flush();
    // 快照模式下渲染完第一帧就退出。
    RequestClose();
}
